/*
 * Copyright 2026 Kurt Fuchs
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "ecam452.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#ifdef USE_API
#include "esphome/components/api/api_server.h" // HA connection state for the TFT cloud icon
#endif
#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h" // live RSSI for the TFT WiFi bars
#endif

namespace esphome {
namespace ecam452 {

    static const char* const TAG = "ecam452";

    // Grounds-bin "full" reference points, observed on an ECAM452 when the machine
    // demanded the bin be emptied:
    //   0x0028 grinder-activation count reads ~105 at full (~7-8 per brew).
    //   0x0064 word 1 (secondary counter) reads ~452 at full (~45-50 per brew).
    static constexpr float GROUNDS_COUNT_FULL = 105.0f;
    static constexpr float GROUNDS_BIN_COUNTER_FULL = 452.0f;

    // Timing / pacing
    static constexpr uint32_t BREW_PREP_FALLBACK_MS = 12000; // standby wake -> recipe gap
    static constexpr uint32_t TX_PACE_MS = 100; // min gap between queued reads
    static constexpr uint32_t WLAN_OFF_HOLD_MS = 3000; // hold a brief EN-Pin pulse
    static constexpr size_t TX_QUEUE_MAX = 64;

    // Big-endian field extraction (frame fields and telemetry words)
    static uint16_t ecam_be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
    static uint32_t ecam_be32(const uint8_t* p)
    {
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    }

    // CRC16-AUG-CCITT (poly 0x1021, init 0x1D0F)
    static uint16_t ecam_crc16(const uint8_t* d, size_t n)
    {
        uint16_t crc = 0x1D0F;
        for (size_t i = 0; i < n; i++) {
            crc ^= (uint16_t)d[i] << 8;
            for (int j = 0; j < 8; j++)
                crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
        return crc;
    }

    // Hex string -> bytes (for the brew recipe table)
    static std::vector<uint8_t> ecam_hex_to_bytes(const char* h)
    {
        std::vector<uint8_t> out;
        auto nib = [](char c) -> int {
            if (c >= '0' && c <= '9')
                return c - '0';
            if (c >= 'a' && c <= 'f')
                return c - 'a' + 10;
            if (c >= 'A' && c <= 'F')
                return c - 'A' + 10;
            return 0;
        };
        for (size_t i = 0; h[i] && h[i + 1]; i += 2)
            out.push_back((uint8_t)((nib(h[i]) << 4) | nib(h[i + 1])));
        return out;
    }

    static std::vector<uint8_t> build_frame(uint8_t ph, uint8_t pl, const std::vector<uint8_t>& data)
    {
        uint8_t len = (uint8_t)(1 + 2 + data.size() + 2);
        std::vector<uint8_t> f = { 0x0d, len, ph, pl };
        f.insert(f.end(), data.begin(), data.end());
        uint16_t crc = ecam_crc16(f.data(), f.size());
        f.push_back(crc >> 8);
        f.push_back(crc & 0xff);
        return f;
    }

    // Pre-built 83f0 recipe frames, one per drink, each with its CRC already baked in.
    // Keep in sync with the DRINKS table in button.py.
    struct BrewCmd {
        const char* name;
        uint8_t id;
        const char* hex;
    };
    static const BrewCmd BREW_CMDS[] = {
        // Coffee / espresso (accessory: any)
        { "espresso", 0x01, "0d1383f0010308000100281b0102042701062763" },
        { "coffee", 0x02, "0d1183f002031b010100b402032701065dde" },
        { "long_coffee", 0x03, "0d1183f003030100a01b010203270106b01c" },
        { "2x_espresso", 0x04, "0d1383f0040308010100501b010204270106d738" },
        { "doppio_pl", 0x05, "0d0f83f005030100781b012701067578" },
        { "espresso_bs", 0xc8, "0d0f83f0c8030100281b012701061bf9" },
        // Dispenser drinks (accessory 0x01)
        { "americano", 0x06, "0d1483f006030100280f006e1b010203270106f69b" },
        { "hot_water", 0x10, "0d1183f010031c010f00e11b03270106713c" },
        { "tea", 0x16, "0d1383f016031c010f00961b010d01270106b65b" },
        // Coffee pot (accessory: any)
        { "coffee_pot", 0x17, "0d1183f0170301007d1b000203270106afb9" },
        // Hot milk drinks (accessory 0x02, latte_hot)
        { "cortado", 0x18, "0d1a83f018030b010c011c020100281b0102030900462701069e96" },
        { "cappuccino", 0x07, "0d1883f007030b021c020100411b0102030900cf27010613c3" },
        { "latte_macch", 0x08, "0d1883f008030b011c020100481b02020509017d27010611e1" },
        { "caffelatte", 0x09, "0d1883f009030b001c0201003c1b0102030901b32701061090" },
        { "flat_white", 0x0a, "0d1a83f00a030b010c011c0201003c1b010203090118270106d2dc" },
        { "espr_macch", 0x0b, "0d1883f00b030b021c0201001e1b01020309003b2701060485" },
        { "hot_milk", 0x0c, "0d1383f00c030b021c020901ba1b01270106e5c9" },
        { "capp_doppio_pl", 0x0d, "0d1683f00d030b021c020100641b010900b82701060569" },
        { "capp_reverse", 0x0f, "0d1a83f00f030b020c011c020100411b0102030900cf270106a38e" },
        // Brew over ice (accessory: any)
        { "brew_over_ice", 0x1b, "0d1183f01b030100641b01020127010675b0" },
        // Iced milk drinks (accessory 0x06, latte_cool)
        { "i_americano", 0x32, "0d1483f032030100280f005a1b0102012701061a6e" },
        { "i_cappuccino", 0x33, "0d1883f033030b021c060100411b01020109005e2701062656" },
        { "i_latte_macch", 0x34, "0d1883f034030b011c060100411b0109008f0201270106265d" },
        { "i_capp_mix", 0x35, "0d1a83f035030b020c011c060100411b010900610201270106a0ec" },
        { "i_flatwhite", 0x36, "0d1a83f036030b010c011c0601003c1b0109006802012701061655" },
        { "i_coldmilk", 0x37, "0d1383f037030b021c060900bb1b01270106b917" },
        { "i_caffelatte", 0x38, "0d1a83f038030b001c060c010100411b010900ab02012701065db4" },
        { "ice_espr", 0x39, "0d1183f0390301003c1b010201270106c844" },
        // MyLatte hot (accessory 0x02)
        { "m_americano", 0x50, "0d1483f050031bff01005f0f010402012701065ce1" },
        { "m_cappuccino", 0x51, "0d1883f051030b021bff1c0201005a09013502012701068be4" },
        { "m_latte_macch", 0x52, "0d1883f052030b011bff1c0201004c09017f0201270106f4cd" },
        { "m_caffelatte", 0x53, "0d1883f053030b001bff1c020100440901d402012701068983" },
        { "m_capp_mix", 0x54, "0d1a83f054030b021bff1c020c0101005a09011502012701065242" },
        { "m_flat_white", 0x55, "0d1a83f055030b011bff1c020c0101005a09018602012701068782" },
        { "m_hot_milk", 0x56, "0d1383f056030b021bff1c020901bf270106ca33" },
        // MyLatte iced (accessory 0x06)
        { "mi_over_ice", 0x64, "0d1183f064031bff0100c802012701062109" },
        { "mi_americano", 0x65, "0d1483f065031bff0100370f00960201270106966e" },
        { "mi_capp", 0x66, "0d1883f066030b021bff1c06010041090061020127010675d9" },
        { "mi_latte_macch", 0x67, "0d1883f067030b011bff1c06010031090067020127010665b1" },
        { "mi_cafflatt", 0x68, "0d1a83f068030b001bff1c060c010100310900790201270106641b" },
        { "mi_capp_mix", 0x69, "0d1a83f069030b021bff1c060c010100410900600201270106b813" },
        { "mi_flat_white", 0x6a, "0d1a83f06a030b011bff1c060c0101003c09006402012701062513" },
        { "mi_cold_milk", 0x6b, "0d1383f06b030b021bff1c0609009727010625be" },
        // Bean-to-cup (accessory: any)
        { "cb_coffee", 0x78, "0d1183f078030100781b010201270106efcc" },
        { "cb_coffee_ess", 0x79, "0d1183f0790301003c1b0102012701061504" },
        { "cb_coffee_pot", 0x7a, "0d1183f07a030100781b000201270106ac86" },
        { "cb_latte", 0x7b, "0d1883f07b030b011c0601003c1b0109009f0201270106c79e" },
        { "cb_cappuccino", 0x7c, "0d1a83f07c030b020c011c0601003c1b0109005802012701065666" },
        { "cb_mug", 0x8c, "0d1183f08c031bff0100b402012701066d9f" },
        { "cb_latte_mug", 0x8d, "0d1883f08d030b011bff1c0601002809006a0201270106b5f6" },
        { "cb_capp_mug", 0x8e, "0d1a83f08e030b021bff1c060c0101003c0900600201270106645a" },
    };

    static const BrewCmd* find_brew(uint8_t id)
    {
        for (const auto& c : BREW_CMDS)
            if (c.id == id)
                return &c;
        return nullptr;
    }

    // Cancel a brew: byte[5] 0x03 -> 0x02, then recompute CRC.
    static std::vector<uint8_t> make_cancel(const std::vector<uint8_t>& brew)
    {
        std::vector<uint8_t> c = brew;
        if (c.size() < 8)
            return c;
        c[5] = 0x02;
        uint16_t crc = ecam_crc16(c.data(), c.size() - 2);
        c[c.size() - 2] = crc >> 8;
        c[c.size() - 1] = crc & 0xff;
        return c;
    }

    // Accessory a drink needs on the dispensing port (monitor d[0]). 0x00 = any.
    //   0x01 dispenser   - americano, hot water, tea
    //   0x02 latte_hot   - hot milk drinks + MyLatte hot
    //   0x06 latte_cool  - iced milk drinks + MyLatte iced + carafe milk drinks
    // Everything else (espresso, coffee, coffee pot, plain bean-to-cup, brew over
    // ice) works with any accessory.
    static uint8_t required_accessory(uint8_t id)
    {
        if ((id >= 0x07 && id <= 0x0d) || id == 0x0f || id == 0x18 || (id >= 0x50 && id <= 0x56))
            return 0x02;
        if ((id >= 0x32 && id <= 0x39) || (id >= 0x64 && id <= 0x6b) || id == 0x7b || id == 0x7c || id == 0x8d || id == 0x8e)
            return 0x06;
        if (id == 0x06 || id == 0x10 || id == 0x16)
            return 0x01;
        return 0x00;
    }

    // BeanAdapt calibration algorithm
    struct BeanAdaptResult {
        uint8_t b0, b1, b2;
        int dial_rec;
    };
    static BeanAdaptResult beanadapt_calc(const std::string& roast, int grinder, const std::string& fb)
    {
        uint8_t b0, b1_base, b2_base;
        int dial;
        if (roast == "dark") {
            b0 = 0x08;
            b1_base = 0x01;
            b2_base = 0x03;
            dial = (grinder - 1 < 1) ? 1 : grinder - 1;
        } else {
            b0 = 0x0a;
            b1_base = 0x02;
            b2_base = 0x04;
            dial = grinder;
        }
        uint8_t b1, b2;
        if (fb == "too_watery") {
            b1 = b1_base;
            b2 = b2_base + 1;
        } else if (fb == "too_strong") {
            if (roast == "dark") {
                b1 = (uint8_t)((b1_base + 1 > 0x02) ? 0x02 : b1_base + 1);
                b2 = b2_base + 1;
            } else {
                b1 = b1_base;
                b2 = b2_base - 1;
            }
        } else {
            b1 = b1_base;
            b2 = b2_base;
        }
        if (b2 < 1)
            b2 = 1;
        if (b2 > 7)
            b2 = 7;
        return { b0, b1, b2, dial };
    }

    static MonitorPacket parse_monitor(const uint8_t* f, size_t len)
    {
        MonitorPacket p { };
        if (len < 19)
            return p;
        const uint8_t* d = f + 4;
        p.accessory = d[0];
        p.grounds_alert = (d[1] & 0x08) != 0;
        p.tank_missing = (d[1] & 0x10) != 0;
        p.water_warning = (d[1] & 0x40) != 0;
        p.water_above_mark = (d[1] & 0x80) != 0;
        p.latte_mode = d[2];
        p.water_empty = (d[3] & 0x01) != 0;
        p.grounds_full = (d[3] & 0x02) != 0;
        p.milk_clean_required = (d[4] & 0x40) != 0;
        p.op_type = d[5];
        p.sub_state = d[6];
        p.progress = d[7];
        p.water_below_mark = d[8] == 0x01;
        return p;
    }

    // Decode a UTF-16BE name field (as the machine stores profile names) to UTF-8,
    // so names with umlauts/accents survive. BMP only; a stray surrogate half
    // (nothing a name should contain) becomes '?'.
    static std::string utf16be_name(const uint8_t* p, size_t bytes)
    {
        std::string s;
        for (size_t j = 0; j + 1 < bytes; j += 2) {
            uint16_t cp = ecam_be16(p + j);
            if (cp == 0)
                break;
            if (cp < 0x80) {
                s += (char)cp;
            } else if (cp < 0x800) {
                s += (char)(0xc0 | (cp >> 6));
                s += (char)(0x80 | (cp & 0x3f));
            } else if (cp >= 0xd800 && cp <= 0xdfff) {
                s += '?';
            } else {
                s += (char)(0xe0 | (cp >> 12));
                s += (char)(0x80 | ((cp >> 6) & 0x3f));
                s += (char)(0x80 | (cp & 0x3f));
            }
        }
        return s;
    }

    // Encode a UTF-8 string as a zero-padded UTF-16BE name field. BMP only:
    // 4-byte sequences (and malformed bytes) become '?'.
    static void append_utf16be(std::vector<uint8_t>& d, const std::string& s, size_t bytelen)
    {
        size_t n = 0, i = 0;
        while (i < s.size() && n + 2 <= bytelen) {
            uint8_t c = (uint8_t)s[i];
            uint16_t cp = '?';
            if (c < 0x80) {
                cp = c;
                i += 1;
            } else if ((c & 0xe0) == 0xc0 && i + 1 < s.size()) {
                cp = (uint16_t)(((c & 0x1f) << 6) | ((uint8_t)s[i + 1] & 0x3f));
                i += 2;
            } else if ((c & 0xf0) == 0xe0 && i + 2 < s.size()) {
                cp = (uint16_t)(((c & 0x0f) << 12) | (((uint8_t)s[i + 1] & 0x3f) << 6) | ((uint8_t)s[i + 2] & 0x3f));
                i += 3;
            } else { // non-BMP or malformed: skip the whole sequence
                i += 1;
                while (i < s.size() && ((uint8_t)s[i] & 0xc0) == 0x80)
                    i += 1;
            }
            d.push_back((uint8_t)(cp >> 8));
            d.push_back((uint8_t)(cp & 0xff));
            n += 2;
        }
        while (n < bytelen) {
            d.push_back(0x00);
            n++;
        }
    }

    // True when the Home Assistant API client is connected (drives the TFT cloud
    // icon). If the API isn't compiled in, assume connected so we never show a
    // false "disconnected".
    static bool ha_connected()
    {
#ifdef USE_API
        return esphome::api::global_api_server != nullptr && esphome::api::global_api_server->is_connected();
#else
        return true;
#endif
    }

    // Machine state for the "Machine State" text sensor. "standby" only for
    // genuine cold/auto-off standby; a warm machine sitting at op07/sub00/prog0
    // is "idle", not standby.
    static const char* state_name(const MonitorPacket& p)
    {
        if (p.is_cold_standby())
            return "standby";
        if (p.is_heating())
            return "heating";
        if (p.is_rinsing())
            return "rinsing";
        if (p.is_cleaning())
            return "cleaning";
        if (p.is_brewing())
            return "brewing";
        if (p.is_milk_brewing())
            return "milk";
        if (p.is_water_disp())
            return "dispensing";
        if (p.is_warm_idle())
            return "idle";
        return "unknown";
    }

    // Accessory byte (monitor d[0]) for the "Attached Accessory" text sensor.
    static const char* accessory_name(uint8_t a)
    {
        switch (a) {
        case 0x01:
            return "Water Spout";
        case 0x02:
            return "Hot Milk Carafe";
        case 0x04:
            return "Hot Milk Carafe (Cleaning)";
        case 0x06:
            return "Cold Milk Carafe";
        case 0x07:
            return "Cold Milk Carafe (Cleaning)";
        default:
            return "None";
        }
    }

    // Per-tag value length inside an a6 f0 recipe body.
    // -1 = unknown tag (stop parsing to stay aligned).
    static int recipe_tag_len(uint8_t tag)
    {
        switch (tag) {
        case 0x01:
        case 0x09:
        case 0x0f:
        case 0x27:
            return 2; // 0x01 = volume (ml)
        case 0x02:
        case 0x08:
        case 0x0b:
        case 0x0c:
        case 0x0d:
        case 0x19:
        case 0x1b:
        case 0x1c:
            return 1; // 0x02 = intensity
        default:
            return -1;
        }
    }

    // Drink ids behind the "Recipe: Drink" dropdown (same order as its options).
    static const uint8_t RECIPE_IDS[9] = { 0x01, 0x02, 0x03, 0x04, 0x06, 0x07, 0x08, 0x10, 0x16 };

    void ECAM452::setup()
    {
        if (wlan_pin_ != nullptr)
            wlan_pin_->setup();

        // Restore the TFT user-profile names saved from a previous a4 f0 broadcast,
        // and set them as the dropdown options before the API lists the entity.
        user_names_pref_ = global_preferences->make_preference<UserNames>(0xECA45201);
        UserNames un { };
        if (user_names_pref_.load(&un))
            for (int i = 0; i < USER_SLOTS; i++)
                user_names_[i] = un.n[i];
        apply_user_options_();
        apply_bean_options_();
        if (wifi_state_text_sensor_ != nullptr)
            wifi_state_text_sensor_->publish_state(wlan_disabled_ ? "Disabled" : "Enabled");

        // Non-standard wake byte sequence (no CRC) followed by "cloud connected".
        send_raw({ 0x05, 0xee, 0x1f, 0x01, 0x60 });
        send_keepalive();
        read_setting(0x003f); // pull user_conf so energy_saving/beep toggles are coherent
        read_tel(0x00cd, 5); // machine serial

        this->set_interval("keepalive", 5000, [this] { this->send_keepalive(); });
        this->set_interval("monitor", 2130, [this] { this->send_monitor_poll(); });
        this->set_interval("settings", 15000, [this] { this->poll_settings_if_idle(); });
        this->set_interval("telemetry", 30000, [this] { this->poll_telemetry(); });
        this->set_interval("profiles", 15 * 60 * 1000, [this] { this->poll_profiles_if_idle(); });
    }

    void ECAM452::dump_config()
    {
        ESP_LOGCONFIG(TAG, "ECAM452:");
        if (wlan_pin_ != nullptr)
            LOG_PIN("  WLAN-disable pin: ", wlan_pin_);
        this->check_uart_settings(115200);
    }

    void ECAM452::loop()
    {
        uint8_t b;
        while (this->available()) {
            if (!this->read_byte(&b))
                break;
            if (rx_len_ == 0) {
                if (b == 0xd0)
                    rx_buf_[rx_len_++] = b; // sync on STM32 start byte
            } else {
                if (rx_len_ < sizeof(rx_buf_))
                    rx_buf_[rx_len_++] = b;
                // Frame total length == start byte + len byte value. len counts itself,
                // the 2 prop bytes, the data and the 2 CRC bytes, so total == rx_buf_[1] + 1.
                // >= (not ==): a corrupt len byte of 0 would otherwise never match and
                // jam the parser until reboot; this way it CRC-fails and resyncs.
                if (rx_len_ >= 2 && rx_len_ >= (size_t)(rx_buf_[1] + 1)) {
                    uint16_t calc = ecam_crc16(rx_buf_, rx_len_ - 2);
                    uint16_t got = ecam_be16(rx_buf_ + rx_len_ - 2);
                    if (calc == got)
                        dispatch(rx_buf_, rx_len_);
                    else
                        ESP_LOGW(TAG, "CRC mismatch on %02x%02x", rx_buf_[2], rx_buf_[3]);
                    rx_len_ = 0;
                }
            }
        }
        // TFT WLAN-disable request (EN-Pin). A brief reset pulse is held for
        // WLAN_OFF_HOLD_MS so it's visible/actionable, but the rising edge acts
        // immediately (a short pin-7 pulse from the STM32 is a WiFi reset).
        if (wlan_pin_ != nullptr) {
            uint32_t now = millis();
            if (wlan_pin_->digital_read()) {
                wlan_last_high_ms_ = now;
                if (!wlan_disabled_) {
                    ESP_LOGW(TAG, "EN-Pin (WLAN-disable request) went HIGH");
                    set_wlan_disabled(true);
                }
            } else if (wlan_disabled_ && (now - wlan_last_high_ms_) >= WLAN_OFF_HOLD_MS) {
                ESP_LOGW(TAG, "EN-Pin (WLAN-disable request) went LOW");
                set_wlan_disabled(false);
            }
        }
        // Deferred brew recipe: from standby the STM32 needs ~12s to prepare after the
        // 84 0f trigger. Send the recipe once it signals readiness (spontaneous 83 f0)
        // or, as a fallback, after the observed preparation gap.
        if (pending_brew_id_ && (millis() - pending_since_ms_) >= BREW_PREP_FALLBACK_MS) {
            send_brew_recipe(pending_brew_id_);
            pending_brew_id_ = 0;
        }
        // Drain one queued read at a time, paced so the STM32 can answer each before
        // the next is sent (it drops back-to-back requests).
        if (!tx_queue_.empty() && (millis() - last_tx_ms_) >= TX_PACE_MS) {
            send_raw(tx_queue_.front());
            tx_queue_.pop_front();
            last_tx_ms_ = millis();
        }
    }

    void ECAM452::build_and_send(uint8_t ph, uint8_t pl, const std::vector<uint8_t>& data)
    {
        send_raw(build_frame(ph, pl, data));
    }

    void ECAM452::enqueue(uint8_t ph, uint8_t pl, const std::vector<uint8_t>& data)
    {
        if (tx_queue_.size() >= TX_QUEUE_MAX) {
            ESP_LOGW(TAG, "tx queue full -- dropping read %02x %02x", ph, pl);
            return;
        }
        tx_queue_.push_back(build_frame(ph, pl, data));
    }

    void ECAM452::write_setting(uint16_t a, uint32_t v)
    {
        build_and_send(0x90, 0x0f, { (uint8_t)(a >> 8), (uint8_t)(a & 0xff), (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)(v & 0xff) });
    }

    // Keep-alive ed f0 = two TFT icons. Upper nibble = WiFi/network (3 = connected
    // -> white, 0 = enabled but not connected -> grey). Lower nibble = cloud/API
    // (white when connected, grey when not). The ESP is always on the network, so
    // we stay upper-nibble 3 and only vary the cloud nibble for the HA-API link:
    //   0x31 = WiFi + cloud connected (HA up), 0x32 = WiFi connected, cloud grey
    //   (HA down). When the TFT requests WLAN off (EN-Pin high) we must drop to an
    //   upper-nibble-0 value (0x06) to acknowledge it, or the STM32 hangs.
    // ed f0 byte -> TFT icon (decoded): 0x31 full bars, 0x33 three bars, 0x34 one
    // bar, 0x35 grey/not-connected, 0x32 cloud disconnected, 0x36 red bar (no
    // upstream), 0x30 icon hidden, 0x06 WLAN-off ack. We show 0x35 while the ESP
    // has no WiFi link, WiFi bars from the ESP RSSI once connected, 0x32 (cloud
    // grey) when the HA API is down, and 0x06 to acknowledge a TFT WLAN-off.
    void ECAM452::send_keepalive()
    {
        bool wifi_up = true;
        int rssi = -60;
#ifdef USE_WIFI
        if (wifi::global_wifi_component != nullptr) {
            wifi_up = wifi::global_wifi_component->is_connected();
            rssi = wifi::global_wifi_component->wifi_rssi();
        }
#endif
        uint8_t v;
        if (wlan_disabled_)
            v = 0x06;
        else if (!wifi_up)
            v = 0x35; // no WiFi link -> grey WiFi icon
        else if (!ha_connected())
            v = 0x32; // connected to WiFi, not to HA -> cloud grey
        else if (rssi >= -60)
            v = 0x31; // full bars
        else if (rssi >= -75)
            v = 0x33; // three bars
        else
            v = 0x34; // one bar
        build_and_send(0xed, 0xf0, { v });
    }

    void ECAM452::set_wlan_disabled(bool disabled)
    {
        wlan_disabled_ = disabled;
        if (wifi_state_text_sensor_ != nullptr)
            wifi_state_text_sensor_->publish_state(disabled ? "Disabled" : "Enabled");
    }

    void ECAM452::brew(uint8_t drink_id)
    {
        if (!find_brew(drink_id)) {
            ESP_LOGW(TAG, "unknown drink id 0x%02x", drink_id);
            return;
        }
        // Machine-wide blockers: the STM32 won't brew in these states, so refuse up
        // front instead of sending a command it will reject.
        if (last_monitor_.tank_missing) {
            ESP_LOGW(TAG, "brew 0x%02x blocked: water tank missing", drink_id);
            return;
        }
        if (last_monitor_.water_empty) {
            ESP_LOGW(TAG, "brew 0x%02x blocked: water empty", drink_id);
            return;
        }
        if (last_monitor_.grounds_full) {
            ESP_LOGW(TAG, "brew 0x%02x blocked: grounds container full", drink_id);
            return;
        }
        // Refuse milk/iced/dispenser drinks unless the matching carafe/dispenser
        // is on the port, so a button press without the accessory does nothing
        // instead of sending a command the machine can't honour.
        uint8_t req = required_accessory(drink_id);
        if (req != 0x00 && last_monitor_.accessory != req) {
            ESP_LOGW(TAG, "drink 0x%02x needs accessory 0x%02x but 0x%02x attached -- ignored",
                drink_id, req, last_monitor_.accessory);
            return;
        }
        if (req == 0x02 && last_monitor_.milk_clean_required) {
            ESP_LOGW(TAG, "milk drink 0x%02x blocked: carafe clean required", drink_id);
            return;
        }
        active_brew_id_ = drink_id;
        brew_was_active_ = false;
        pending_brew_id_ = 0;
        if (last_monitor_.is_ready_to_brew()) {
            // Warm & ready: send ONLY the recipe. The 84 0f trigger makes the machine
            // start its default drink (coffee) and the recipe can't override it, so we
            // omit the trigger entirely here.
            ESP_LOGI(TAG, "brew 0x%02x: ready -> recipe only", drink_id);
            send_brew_recipe(drink_id);
        } else {
            // Standby / cold / off: wake with the trigger, then send the recipe once
            // the machine signals readiness (spontaneous 83 f0) or after the prep gap.
            ESP_LOGI(TAG, "brew 0x%02x: not ready (op=%02x sub=%02x prog=%u) -> trigger + deferred recipe",
                drink_id, last_monitor_.op_type, last_monitor_.sub_state, last_monitor_.progress);
            build_and_send(0x84, 0x0f, { 0x03, 0x02 });
            pending_brew_id_ = drink_id;
            pending_since_ms_ = millis();
        }
    }

    void ECAM452::cancel()
    {
        pending_brew_id_ = 0;
        if (const BrewCmd* c = find_brew(active_brew_id_)) {
            send_raw(make_cancel(ecam_hex_to_bytes(c->hex)));
            active_brew_id_ = 0;
            brew_was_active_ = false;
        } else {
            // The cancel frame is the brew recipe with the action byte flipped, so a
            // brew started on the TFT (recipe unknown to us) can't be cancelled here.
            ESP_LOGW(TAG, "cancel: no brew started from here to cancel");
        }
    }

    void ECAM452::power_toggle()
    {
        if (last_monitor_.is_cold_standby())
            power_on();
        else
            power_off();
    }

    void ECAM452::send_brew_recipe(uint8_t id)
    {
        if (const BrewCmd* c = find_brew(id))
            send_raw(ecam_hex_to_bytes(c->hex));
    }

    void ECAM452::set_energy_saving(bool on)
    {
        if (on)
            last_user_conf_ |= 0x10;
        else
            last_user_conf_ &= ~0x10u;
        write_setting(0x003f, last_user_conf_);
    }

    void ECAM452::set_beep(bool on)
    {
        if (on)
            last_user_conf_ |= 0x04;
        else
            last_user_conf_ &= ~0x04u;
        write_setting(0x003f, last_user_conf_);
    }

    void ECAM452::set_pin(uint32_t pin)
    {
        last_pin_ = pin;
        write_setting(0x00d2, pin);
        read_setting(0x00d2);
    }

    void ECAM452::write_recipe(uint8_t drink_id, uint16_t volume_ml, uint8_t intensity)
    {
        build_and_send(0x83, 0xf0, { drink_id, 0x00, 0x01, (uint8_t)(volume_ml >> 8), (uint8_t)(volume_ml & 0xff), 0x1b, 0x01, 0x02, intensity, 0x27, 0x00, 0x05 });
    }

    void ECAM452::reset_recipe(uint8_t drink_id)
    {
        build_and_send(0x83, 0xf0, { drink_id, 0x00, 0x27, 0x00, 0x01, 0x00, 0x28, 0x1b, 0x01, 0x02, 0x03, 0x04 });
    }

    // Map the "Recipe: Drink" dropdown position to its drink id, or -1 if nothing
    // valid is selected.
    int ECAM452::selected_recipe_id_()
    {
        if (recipe_drink_select_ == nullptr)
            return -1;
        auto idx = recipe_drink_select_->active_index();
        if (!idx.has_value() || *idx >= sizeof(RECIPE_IDS))
            return -1;
        return RECIPE_IDS[*idx];
    }

    void ECAM452::refresh_selected_recipe()
    {
        int id = selected_recipe_id_();
        if (id >= 0)
            read_recipe(active_user_slot_, (uint8_t)id);
    }

    void ECAM452::write_selected_recipe(uint16_t volume_ml, uint8_t intensity)
    {
        int id = selected_recipe_id_();
        if (id >= 0)
            write_recipe((uint8_t)id, volume_ml, intensity);
    }

    void ECAM452::reset_selected_recipe()
    {
        int id = selected_recipe_id_();
        if (id >= 0)
            reset_recipe((uint8_t)id);
    }

    void ECAM452::write_recipe_from_inputs()
    {
        if (recipe_intensity_select_ == nullptr || recipe_volume_number_ == nullptr)
            return;
        auto ii = recipe_intensity_select_->active_index();
        if (!ii.has_value() || !recipe_volume_number_->has_state())
            return;
        write_selected_recipe((uint16_t)recipe_volume_number_->state, (uint8_t)(*ii + 1));
    }

    // a5 f0 CREATE/RENAME = [slot][count][name 20B UTF-16BE][00][ff].  There is NO
    // icon/colour field on the wire (the app carries those out-of-band), so a rename
    // from HA changes only the name.  Putting any non-zero byte in the [00] position
    // corrupts the record and the STM32 reverts the profile to its factory default.
    void ECAM452::create_profile(uint8_t slot, const std::string& name, uint8_t total)
    {
        std::vector<uint8_t> d = { slot, total };
        append_utf16be(d, name, 20);
        d.push_back(0x00);
        d.push_back(0xff);
        build_and_send(0xa5, 0xf0, d);
    }

    void ECAM452::delete_profile(uint8_t slot, uint8_t total)
    {
        std::vector<uint8_t> d = { slot, total };
        d.insert(d.end(), 20, 0x00);
        d.push_back(0xff);
        d.push_back(0x00);
        build_and_send(0xa5, 0xf0, d);
    }

    void ECAM452::set_user_profile_name(uint8_t slot, const std::string& name)
    {
        if (slot < 1 || slot > USER_SLOTS)
            return;
        uint8_t cnt = user_count_ ? user_count_ : slot;
        create_profile(slot, name, cnt);
    }

    // Add (create) a TFT user profile in the first free slot. A free slot is one with
    // no custom icon (icon 0xff placeholder, e.g. "Explorer N"). The machine pushes
    // a4 f0 after the create, so the dropdown picks the new name up automatically.
    void ECAM452::create_user_profile(const std::string& name)
    {
        if (name.empty())
            return;
        for (uint8_t slot = 1; slot <= USER_SLOTS; slot++) {
            if (user_icon_[slot] != 0xff && !user_names_[slot - 1].empty())
                continue; // taken
            uint8_t cnt = (uint8_t)(user_count_ ? user_count_ + 1 : slot);
            ESP_LOGI(TAG, "create user profile '%s' in slot %u (count %u)", name.c_str(), slot, cnt);
            create_profile(slot, name, cnt);
            read_user_profiles();
            return;
        }
        ESP_LOGW(TAG, "create user profile: no free slot (all %u used)", (unsigned)USER_SLOTS);
    }

    void ECAM452::select_user_position(size_t pos)
    {
        if (pos >= user_slot_map_.size())
            return;
        switch_profile(user_slot_map_[pos]);
    }

    // ac f0 write: [profile][drink ids], the id field zero-padded to the same
    // 12-byte width the machine's own ac f0 frames carry (at most FAV_MAX = 11
    // ids are ever set; 0 = empty slot). Unknown drink ids are refused so a typo
    // can't store an id the machine may choke on. Read back to confirm.
    void ECAM452::write_favorites(uint8_t profile, const std::vector<uint8_t>& drinks)
    {
        if (profile < 1 || profile > USER_SLOTS || drinks.size() > FAV_MAX)
            return;
        std::vector<uint8_t> d = { profile };
        for (uint8_t id : drinks) {
            if (!find_brew(id)) {
                ESP_LOGW(TAG, "write_favorites: unknown drink id 0x%02x -- ignored", id);
                return;
            }
            d.push_back(id);
        }
        d.resize(1 + FAV_MAX + 1, 0x00);
        build_and_send(0xac, 0xf0, d);
        read_favorites(profile);
    }

    // Request the full TFT user list. The factory module polls a4 f0 with
    // [start_slot][count] and the machine returns records for slots start..count.
    // We ask from slot 1 for the known count (4 until we learn it) so the names
    // populate on connection (the machine otherwise only re-sends a4 f0 after a
    // create/delete/switch).
    void ECAM452::read_user_profiles()
    {
        uint8_t n = user_count_ ? user_count_ : USER_SLOTS;
        enqueue(0xa4, 0xf0, { 0x01, n });
    }

    void ECAM452::read_all_beanadapt_()
    {
        for (uint8_t i = 0; i < BEAN_SLOTS; i++)
            read_beanadapt(i);
    }

    void ECAM452::read_all_favorites_()
    {
        for (uint8_t p = 1; p <= USER_SLOTS; p++)
            read_favorites(p);
    }

    // Build the "User Profile" dropdown from the configured users only. Placeholder
    // slots ("Explorer N", icon 0xff) are stored as an empty name and hidden, so the
    // dropdown lists only real, created profiles. user_slot_map_ maps dropdown
    // position -> user slot (1-4) for switch / active reflection.
    void ECAM452::apply_user_options_()
    {
        if (profile_select_ == nullptr)
            return;
        std::vector<uint8_t> slots;
        std::vector<std::string> opts;
        std::string joined;
        for (uint8_t s = 1; s <= USER_SLOTS; s++) {
            if (user_names_[s - 1].empty())
                continue; // placeholder -> hide
            slots.push_back(s);
            opts.push_back(user_names_[s - 1]);
            joined += opts.back();
            joined += '\n';
        }
        if (opts.empty()) {
            opts.push_back("Profile 1");
            slots.push_back(1);
            joined = "Profile 1\n";
        }
        if (joined == user_opts_applied_)
            return;
        user_opts_applied_ = joined;
        user_slot_map_ = slots;
        set_select_options_(profile_select_, user_opt_store_, std::move(opts));
    }

    // Reflect the active user slot (1-4) in the dropdown by its filtered position.
    void ECAM452::publish_user_active_(uint8_t slot)
    {
        for (size_t pos = 0; pos < user_slot_map_.size(); pos++)
            if (user_slot_map_[pos] == slot) {
                publish_select_index_(profile_select_, (int)pos);
                return;
            }
    }

    // The name is one 40-byte UTF-16BE field (the machine splits it across two
    // 20-byte slots), so names up to 20 chars are written/read whole.
    void ECAM452::write_beanadapt(uint8_t idx, const std::string& name,
        uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b4)
    {
        std::vector<uint8_t> d = { idx };
        append_utf16be(d, name, 40);
        d.insert(d.end(), { b0, b1, b2, 0x00, b4 }); // B3=0, B4: 1=configured, 0=deleted
        build_and_send(0xbb, 0xf0, d);
    }

    // Delete (un-configure) a BeanAdapt profile. The app does this with a bb f0
    // write that keeps the name + roast/temp/grind flags but clears B4 (configured)
    // to 0x00; the STM32 then restores the factory name on its own. We must read
    // the current name/flags first, so this defers the write to on_beanadapt().
    void ECAM452::delete_beanadapt(uint8_t idx)
    {
        if (idx >= BEAN_SLOTS)
            return;
        pending_b4_ = 0x00;
        pending_rename_idx_ = idx;
        pending_rename_name_.clear(); // empty => keep the machine's current name
        read_beanadapt(idx);
    }

    void ECAM452::calibrate_beanadapt(uint8_t idx, const std::string& name,
        const std::string& roast, int grinder, const std::string& feedback)
    {
        BeanAdaptResult r = beanadapt_calc(roast, grinder, feedback);
        ESP_LOGI(TAG, "BeanAdapt %u: B0=%02x B1=%02x B2=%02x dial=%d",
            idx, r.b0, r.b1, r.b2, r.dial_rec);
        if (bean_dial_sensor_ != nullptr)
            bean_dial_sensor_->publish_state((float)r.dial_rec);
        write_beanadapt(idx, name, r.b0, r.b1, r.b2);
    }

    // Rename a BeanAdapt profile (0-6), preserving its roast/temp/grind flags that
    // were read back from the machine, then re-read it to confirm.
    void ECAM452::set_beanadapt_name(uint8_t idx, const std::string& name)
    {
        if (idx >= BEAN_SLOTS)
            return;
        // Read the profile's current flags FIRST; the rename is written in
        // on_beanadapt() with the freshly-read roast/temp/grind so they are never
        // zeroed (which previously reset the profile to a factory default).
        pending_rename_idx_ = idx;
        pending_rename_name_ = name;
        pending_b4_ = 0x01; // keep the profile configured
        read_beanadapt(idx);
    }

    // Rename / delete the profile CURRENTLY SHOWN in the BeanAdapt dropdown. We read
    // the select's own active index so the action always targets
    // exactly what the user picked, regardless of what the machine reports as active.
    int ECAM452::selected_bean_idx_()
    {
        if (beanadapt_select_ == nullptr)
            return -1;
        auto i = beanadapt_select_->active_index();
        if (!i.has_value() || *i >= bean_slot_map_.size())
            return -1;
        return (int)bean_slot_map_[*i]; // map dropdown position -> real slot
    }

    void ECAM452::select_bean_position(size_t pos)
    {
        if (pos >= bean_slot_map_.size())
            return;
        set_bean_profile(bean_slot_map_[pos]);
    }

    void ECAM452::rename_selected_beanadapt(const std::string& name)
    {
        int idx = selected_bean_idx_();
        if (idx >= 0 && !name.empty())
            set_beanadapt_name((uint8_t)idx, name);
    }

    void ECAM452::delete_selected_beanadapt()
    {
        int idx = selected_bean_idx_();
        if (idx >= 0)
            delete_beanadapt((uint8_t)idx);
    }

    // Create (configure) a new BeanAdapt profile in the first free slot (1-6, slot 0
    // = Standard is never touched). The roast/grind/taste run through the BeanAdapt
    // wizard to derive the B0/B1/B2 flags, then B4 = configured. Re-reads so the
    // dropdown picks up the new name.
    void ECAM452::create_beanadapt(const std::string& name, const std::string& roast,
        int grinder, const std::string& feedback)
    {
        if (name.empty())
            return;
        for (uint8_t idx = 1; idx < BEAN_SLOTS; idx++) {
            if (bean_configured_[idx])
                continue;
            BeanAdaptResult r = beanadapt_calc(roast, grinder, feedback);
            ESP_LOGI(TAG, "BeanAdapt create '%s' slot %u: roast=%s grind=%d fb=%s -> "
                          "B0=%02x B1=%02x B2=%02x dial=%d",
                name.c_str(), idx, roast.c_str(),
                grinder, feedback.c_str(), r.b0, r.b1, r.b2, r.dial_rec);
            write_beanadapt(idx, name, r.b0, r.b1, r.b2, 0x01);
            if (bean_dial_sensor_ != nullptr)
                bean_dial_sensor_->publish_state((float)r.dial_rec);
            read_beanadapt(idx);
            return;
        }
        ESP_LOGW(TAG, "BeanAdapt create: no free slot (all 6 configured)");
    }

    void ECAM452::create_beanadapt_from_inputs(const std::string& name)
    {
        std::string roast = "light";
        if (bean_roast_select_ != nullptr && bean_roast_select_->current_option() == "Dark")
            roast = "dark";
        std::string taste = "balanced";
        if (bean_taste_select_ != nullptr) {
            if (bean_taste_select_->current_option() == "Too Watery")
                taste = "too_watery";
            else if (bean_taste_select_->current_option() == "Too Strong")
                taste = "too_strong";
        }
        int grinder = 4;
        if (bean_grind_number_ != nullptr && bean_grind_number_->has_state())
            grinder = (int)bean_grind_number_->state;
        create_beanadapt(name, roast, grinder, taste);
    }

    // ba f0 readback: d0 34 ba f0 [idx] [name1 20][name2 20][B0..B5] [crc].
    // Names are read live (they change when the user renames a profile), so we set
    // them as the dropdown options. We only call set_options when the list actually
    // changes - calling it on every ba f0 read spammed "No option set" and reset the
    // user's selection. The dropdown IS the list; there is no separate text sensor.
    void ECAM452::apply_bean_options_()
    {
        if (beanadapt_select_ == nullptr)
            return;
        // Only show Standard (slot 0) + slots that are actually configured (B4=1).
        // The "Kaffeebohnen N" / "Profile N" placeholders (B4=0) are hidden. Option
        // positions therefore no longer equal the slot index, so bean_slot_map_ maps
        // dropdown position -> real slot for switch / rename / delete / reflection.
        std::vector<uint8_t> slots = { 0 };
        for (uint8_t i = 1; i < BEAN_SLOTS; i++)
            if (bean_configured_[i])
                slots.push_back(i);
        std::vector<std::string> opts;
        std::string joined;
        for (uint8_t s : slots) {
            std::string nm = bean_names_[s].empty() ? (s == 0 ? "Standard" : "Profile " + std::to_string(s))
                                                    : bean_names_[s];
            opts.push_back(std::to_string(s) + ": " + nm);
            joined += opts.back();
            joined += '\n';
        }
        if (joined == bean_opts_applied_)
            return; // nothing changed -> don't touch the select
        bean_opts_applied_ = joined;
        bean_slot_map_ = slots;
        set_select_options_(beanadapt_select_, bean_opt_store_, std::move(opts));
    }

    // Reflect the machine's active BeanAdapt slot in the dropdown by its filtered
    // position (placeholders are hidden, so slot != position). Skipped when the
    // dropdown already shows it, so periodic syncs don't republish.
    void ECAM452::publish_bean_active_(uint8_t idx)
    {
        if (beanadapt_select_ == nullptr || idx >= BEAN_SLOTS)
            return;
        apply_bean_options_();
        for (size_t pos = 0; pos < bean_slot_map_.size(); pos++)
            if (bean_slot_map_[pos] == idx) {
                auto cur = beanadapt_select_->active_index();
                if (!cur.has_value() || *cur != pos)
                    publish_select_index_(beanadapt_select_, (int)pos);
                break;
            }
    }

    void ECAM452::poll_telemetry()
    {
        read_tel(0x002a, 2);
        read_tel(0x006c, 2);
        read_tel(0x0069, 2);
        read_tel(0x0064, 2);
        read_tel(0x0bb8, 10);
        read_tel(0x0bc2, 7);
        read_tel(0x0bca, 2);
        read_tel(0x0bd1, 1);
        read_tel(0xa802, 3);
        read_tel(0x59da, 8); // per-beverage water (w2/w3/w4)
        read_tel(0x0028, 1); // grounds-bin grinder-activation count
        read_tel(0x0074, 1); // drinks since last descale (d558_bev_cnt_desc_on)
        read_tel(0x00cd, 5); // serial
    }

    // Re-read the frequently-changed machine settings so changes made on the TFT
    // show up in HA. Skipped while a drink is in progress (or a brew is pending)
    // so it never disturbs the trigger/recipe traffic.
    void ECAM452::poll_settings_if_idle()
    {
        if (idle_for_poll_())
            read_settings_();
    }

    // Re-read the rarely-changed items (serial + BeanAdapt profiles + favourites).
    // Same idle guard; meant to run infrequently.
    void ECAM452::poll_profiles_if_idle()
    {
        if (idle_for_poll_())
            read_profiles_();
    }

    // True when the STM32 is up and no drink is brewing/dispensing/pending, so a
    // settings poll won't interfere with brew traffic.
    bool ECAM452::idle_for_poll_()
    {
        if (!settings_synced_ || pending_brew_id_)
            return false;
        const MonitorPacket& p = last_monitor_;
        return !(p.progress > 0 || p.is_brewing() || p.is_milk_brewing() || p.is_water_disp());
    }

    // Ask the machine for its current settings + profiles so the HA controls
    // show the real values instead of "unknown" until first touched.
    void ECAM452::request_settings()
    {
        read_settings_();
        read_profiles_();
    }

    // The frequently-changed settings (also re-read on a short interval).
    void ECAM452::read_settings_()
    {
        read_setting(0x003d); // coffee temperature
        read_setting(0x003e); // auto-off
        read_setting(0x0032); // water hardness
        read_setting(0x003f); // user_conf (energy saving + beep)
        read_active_user(); // active TFT user profile (95 f0 0x03ee)
        // BeanAdapt profiles: a switch made on the TFT only shows up in the
        // ba f0 B5 active flag (there is no push), so sweep them here too.
        read_all_beanadapt_();
    }

    // The rarely-changed items (also re-read on a long interval).
    void ECAM452::read_profiles_()
    {
        read_setting(0x00d2); // PIN, so we can echo it on the WLAN re-enable query
        read_tel(0x00cd, 5); // machine serial
        read_all_favorites_();
        read_user_profiles(); // TFT user-profile names for the dropdown
        refresh_selected_recipe(); // real volume/intensity for the selected drink
    }

    void ECAM452::dispatch(const uint8_t* f, size_t len)
    {
        if (len < 4)
            return;
        switch (ecam_be16(f + 2)) {
        case 0x750f:
            on_monitor(f, len);
            break;
        case 0xa10f:
            on_telemetry(f, len);
            break;
        case 0x900f:
            on_stm32_query(f, len);
            break;
        case 0x950f:
            on_settings(f, len);
            break;
        case 0x95f0:
            on_profile_addr(f, len);
            break;
        case 0x83f0:
            on_brew_notify(f, len);
            break;
        case 0xbaf0:
            on_beanadapt(f, len);
            break;
        case 0xb9f0:
            on_bean_active(f, len);
            break;
        case 0xa6f0:
            on_recipe(f, len);
            break;
        case 0xa4f0:
            on_user_profiles(f, len);
            break;
        case 0xa9f0:
            on_active_slot(f, len);
            break;
        case 0xacf0:
            on_favorites(f, len);
            break;
        case 0xe10f:
            on_profile_changed();
            break;
        default:
            log_unknown_(f, len);
            break;
        }
    }

    // e1 0f: bare "profile / config changed" notify the STM32 sends on a profile
    // switch. The list isn't pushed, so request it (and the active profile/names).
    void ECAM452::on_profile_changed()
    {
        ESP_LOGI(TAG, "e1 0f profile-changed notify -> requesting profile data");
        read_user_profiles();
        read_active_user();
        read_all_beanadapt_();
        read_all_favorites_();
    }

    // Discovery log: any STM32->ESP frame whose prop we neither handle nor already
    // know about gets logged once (full hex) so undecoded commands surface.
    void ECAM452::log_unknown_(const uint8_t* f, size_t len)
    {
        uint16_t prop = ecam_be16(f + 2);
        switch (prop) { // known props we intentionally don't act on -> not "unknown"
        case 0xa8f0:
        case 0xaaf0:
        case 0xe8f0:
        case 0xe9f0:
        case 0xedf0:
        case 0x84f0:
        case 0xbbf0:
        case 0xa5f0:
            return;
        default:
            break;
        }
        for (uint8_t i = 0; i < logged_unknown_count_; i++)
            if (logged_unknown_[i] == prop)
                return;
        if (logged_unknown_count_ < sizeof(logged_unknown_) / sizeof(logged_unknown_[0]))
            logged_unknown_[logged_unknown_count_++] = prop;
        static const char* H = "0123456789abcdef";
        std::string hex;
        for (size_t i = 0; i < len; i++) {
            hex += H[f[i] >> 4];
            hex += H[f[i] & 0x0f];
        }
        ESP_LOGW(TAG, "UNKNOWN prop %04x (%u bytes): %s", prop, (unsigned)len, hex.c_str());
    }

    // Replace a select's option list. SelectTraits keeps the const char* pointers,
    // so the strings are moved into a member store that outlives the call.
    void ECAM452::set_select_options_(select::Select* s, std::vector<std::string>& store,
        std::vector<std::string>&& opts)
    {
        store = std::move(opts);
        FixedVector<const char*> fv;
        fv.init(store.size());
        for (auto& o : store)
            fv.push_back(o.c_str());
        s->traits.set_options(fv);
    }

    // Publish a select's state by index, using its own (YAML-defined) options so
    // custom names are matched exactly. publish_state() never calls control(), so
    // a machine readback can't echo straight back as a UART write.
    void ECAM452::publish_select_index_(select::Select* s, int idx)
    {
        if (s == nullptr || idx < 0)
            return;
        const auto& opts = s->traits.get_options();
        if ((size_t)idx >= opts.size())
            return;
        s->publish_state(opts[idx]);
    }

    // a9 f0 push: d0 07 a9 f0 [slot] [0x00] [crc] - current active TFT user (1-4).
    void ECAM452::on_active_slot(const uint8_t* f, size_t len)
    {
        if (len < 6)
            return;
        uint8_t slot = f[4];
        if (slot >= 1 && slot <= USER_SLOTS) {
            active_user_slot_ = slot;
            publish_user_active_(slot);
        }
    }

    // Spontaneous 83 f0 from STM32 = "ready for recipe" after a standby wake. Also the
    // post-recipe ACK, but by then pending_brew_id_ is already cleared.
    void ECAM452::on_brew_notify(const uint8_t*, size_t)
    {
        if (pending_brew_id_) {
            send_brew_recipe(pending_brew_id_);
            pending_brew_id_ = 0;
        }
    }

    void ECAM452::on_monitor(const uint8_t* f, size_t len)
    {
        MonitorPacket p = parse_monitor(f, len);
        last_monitor_ = p;
        // Once we've seen a real monitor packet the STM32 is up and listening,
        // so pull the current settings to populate the HA controls.
        if (!settings_synced_) {
            settings_synced_ = true;
            request_settings();
        }
        // Log monitor state on change (visible over the HA/API logger).
        uint32_t sig = ((uint32_t)p.accessory << 24) | ((uint32_t)p.op_type << 16) | ((uint32_t)p.sub_state << 8) | p.progress;
        if (sig != last_mon_sig_) {
            last_mon_sig_ = sig;
            ESP_LOGD(TAG, "monitor acc=%02x op=%02x sub=%02x prog=%u ready=%d cold_sb=%d",
                p.accessory, p.op_type, p.sub_state, p.progress,
                p.is_ready_to_brew(), p.is_cold_standby());
        }
        // Progress is only meaningful while a drink is actually dispensing; in
        // standby/idle the raw d[7] can read 100, which is misleading -> report 0.
        bool active = p.is_brewing() || p.is_milk_brewing() || p.is_water_disp();
        // Forget the cancel target once its brew has been seen dispensing and then
        // finishing, so a much later "Cancel Brew" doesn't send a stale stop frame.
        if (active_brew_id_ && !pending_brew_id_) {
            if (active)
                brew_was_active_ = true;
            else if (brew_was_active_) {
                brew_was_active_ = false;
                active_brew_id_ = 0;
            }
        }
        if (machine_state_text_sensor_ != nullptr)
            machine_state_text_sensor_->publish_state(state_name(p));
        if (accessory_text_sensor_ != nullptr)
            accessory_text_sensor_->publish_state(accessory_name(p.accessory));
        if (brew_progress_sensor_ != nullptr)
            brew_progress_sensor_->publish_state(active ? p.progress : 0);
        if (tank_missing_binary_sensor_ != nullptr)
            tank_missing_binary_sensor_->publish_state(p.tank_missing);
        if (water_empty_binary_sensor_ != nullptr)
            water_empty_binary_sensor_->publish_state(p.water_empty);
        if (water_above_mark_binary_sensor_ != nullptr)
            water_above_mark_binary_sensor_->publish_state(p.water_above_mark);
        // Single combined "what's wrong" summary instead of many problem sensors.
        if (warnings_text_sensor_ != nullptr) {
            std::string warn;
            auto add = [&](const char* s) { if (!warn.empty()) warn += ", "; warn += s; };
            if (p.tank_missing)
                add("Water tank missing");
            if (p.water_empty)
                add("Water empty");
            if (p.grounds_full)
                add("Grounds container full");
            if (p.milk_clean_required)
                add("Clean milk carafe");
            warnings_text_sensor_->publish_state(warn.empty() ? "OK" : warn);
        }
        if (water_level_text_sensor_ != nullptr) {
            const char* wl = p.tank_missing ? "Tank missing"
                : p.water_empty             ? "Empty"
                : p.water_above_mark        ? "Above level 1"
                                            : "Below level 1";
            water_level_text_sensor_->publish_state(wl);
        }
        if (grounds_alert_binary_sensor_ != nullptr)
            grounds_alert_binary_sensor_->publish_state(p.grounds_alert);
        if (grounds_full_binary_sensor_ != nullptr)
            grounds_full_binary_sensor_->publish_state(p.grounds_full);
        if (milk_clean_binary_sensor_ != nullptr)
            milk_clean_binary_sensor_->publish_state(p.milk_clean_required);
        if (brewing_binary_sensor_ != nullptr)
            brewing_binary_sensor_->publish_state(active);
        if (ready_binary_sensor_ != nullptr)
            ready_binary_sensor_->publish_state(p.is_ready_to_brew());
    }

    void ECAM452::on_telemetry(const uint8_t* f, size_t len)
    {
        if (len < 8)
            return;
        uint16_t addr = ecam_be16(f + 4);
        const uint8_t* d = f + 6;
        size_t dl = len - 8;
        ESP_LOGD(TAG, "telemetry addr=0x%04x dl=%u", addr, (unsigned)dl);
        auto w = [&](int i) -> uint32_t {
            if ((size_t)(i * 4 + 3) >= dl)
                return 0;
            return ecam_be32(d + i * 4);
        };
        switch (addr) {
        // word[1] here is NOT the dH reading (it disagrees with 0x006f and made
        // the sensor oscillate), so only the descale % is taken from 0x002a.
        case 0x002a:
            if (descale_level_sensor_ != nullptr)
                descale_level_sensor_->publish_state(w(0));
            break;
        // Grounds bin: 0x0028 = grinder-activation count (~7-8/brew), resets to 0 when
        // the bin is emptied, full at ~105.
        case 0x0028:
            if (grounds_level_sensor_ != nullptr) {
                float g = (float)w(0) * 100.0f / GROUNDS_COUNT_FULL;
                grounds_level_sensor_->publish_state(g > 100.0f ? 100.0f : g);
            }
            break;
        case 0x006c:
            if (filter_replacements_sensor_ != nullptr)
                filter_replacements_sensor_->publish_state(w(0));
            // word[1] is millilitres through the current filter; the ~100 L
            // cartridge makes litres the fill %: 17357 ml -> 17%.
            if (filter_level_sensor_ != nullptr) {
                float fp = (float)w(1) / 1000.0f;
                if (fp > 100.0f)
                    fp = 100.0f;
                filter_level_sensor_->publish_state(fp);
            }
            break;
        case 0x0069:
            if (descale_cycles_sensor_ != nullptr)
                descale_cycles_sensor_->publish_state(w(0));
            // word[1] counts in half-mL (reads 2x the machine's litre
            // total), so /2000 gives litres.
            if (total_water_sensor_ != nullptr)
                total_water_sensor_->publish_state(w(1) / 2000.0f);
            break;
        case 0x0064:
            // word[0] = on-time in seconds -> hours for readability.
            if (on_time_sensor_ != nullptr)
                on_time_sensor_->publish_state(w(0) / 3600.0f);
            // word[1] = a secondary grounds-bin counter (~45-50/brew, resets
            // when the bin is emptied; rinse water doesn't count), exposed as
            // a fill % against the observed full point of ~452 (the reading
            // when the bin had to be emptied).
            if (grounds_bin_level_sensor_ != nullptr) {
                float g = (float)w(1) * 100.0f / GROUNDS_BIN_COUNTER_FULL;
                grounds_bin_level_sensor_->publish_state(g > 100.0f ? 100.0f : g);
            }
            break;
        case 0x0074:
            if (drinks_since_descale_sensor_ != nullptr)
                drinks_since_descale_sensor_->publish_state(w(0));
            break;
        // 0x59da word[0] = grounds-bin fill %:
        // climbs as you brew, resets when the bin is emptied + reinserted.
        // w2/w3/w4 = d740_water_qty_bev (b_water / bean-to-cup coffee water / milk time).
        case 0x59da:
            if (beverage_water_sensor_ != nullptr)
                beverage_water_sensor_->publish_state(w(2));
            if (b2c_coffee_water_sensor_ != nullptr)
                b2c_coffee_water_sensor_->publish_state(w(3));
            if (milk_frothing_time_sensor_ != nullptr)
                milk_frothing_time_sensor_->publish_state(w(4));
            break;
        case 0x0bb8:
            if (total_espresso_sensor_ != nullptr)
                total_espresso_sensor_->publish_state(w(4));
            if (total_coffee_sensor_ != nullptr)
                total_coffee_sensor_->publish_state(w(6));
            break;
        case 0x0bc2:
            if (total_cappuccino_sensor_ != nullptr)
                total_cappuccino_sensor_->publish_state(w(0));
            if (total_latte_sensor_ != nullptr)
                total_latte_sensor_->publish_state(w(1));
            break;
        case 0x0bca:
            if (total_hot_water_sensor_ != nullptr)
                total_hot_water_sensor_->publish_state(w(1));
            break;
        case 0x0bd1:
            if (total_tea_sensor_ != nullptr)
                total_tea_sensor_->publish_state(w(0));
            break;
        case 0xa802:
            if (pump_operations_sensor_ != nullptr)
                pump_operations_sensor_->publish_state(w(0));
            break;
        case 0x00cd:
            if (serial_text_sensor_ != nullptr && dl >= 19) {
                std::string s((const char*)d, 19);
                while (!s.empty() && (s.back() == '\0' || s.back() == ' '))
                    s.pop_back();
                serial_text_sensor_->publish_state(s);
            }
            break;
        }
    }

    void ECAM452::on_settings(const uint8_t* f, size_t len)
    {
        if (len < 12)
            return;
        uint16_t addr = ecam_be16(f + 4);
        uint32_t val = ecam_be32(f + 6);
        switch (addr) {
        // Index straight into each select's own options, so the option labels live
        // in one place only.
        case 0x003d:
            publish_select_index_(temperature_select_, (int)val);
            break;
        case 0x003e:
            publish_select_index_(auto_off_select_, (int)val);
            break;
        case 0x0032:
            publish_select_index_(water_hardness_select_, (int)val);
            break;
        case 0x003f:
            last_user_conf_ = val;
            if (energy_saving_switch_ != nullptr)
                energy_saving_switch_->publish_state((val & 0x10) != 0);
            if (beep_switch_ != nullptr)
                beep_switch_->publish_state((val & 0x04) != 0);
            break;
        case 0x00d2:
            last_pin_ = val;
            break; // remember the PIN so we can echo it
        }
        ESP_LOGD(TAG, "setting 0x%04x=%u", addr, (unsigned)val);
    }

    // STM32 -> ESP 90 0f query. On WLAN re-enable the STM32 asks for the PIN
    // (addr 0x00d2) and waits for it to be echoed back, otherwise it hangs.
    // Rate-limited so it can never loop with our own PIN writes.
    void ECAM452::on_stm32_query(const uint8_t* f, size_t len)
    {
        if (len < 8)
            return;
        uint16_t addr = ecam_be16(f + 4);
        if (addr == 0x00d2 && (millis() - last_pin_resp_ms_) > 1000) {
            last_pin_resp_ms_ = millis();
            ESP_LOGI(TAG, "STM32 PIN query -> echoing %u", (unsigned)last_pin_);
            write_setting(0x00d2, last_pin_);
        }
    }

    // ba f0 readback. Besides the name/flags, the B5 active flag is the only place
    // a TFT-side profile switch shows up (there is no push). Some machines leave B5
    // set on several profiles, so publishing every B5=1 read made the dropdown
    // cycle and snap back to "Standard". Instead the dropdown follows a B5 0->1
    // transition (the newly activated profile) or, once all 7 slots have been read,
    // an unambiguous single set flag.
    void ECAM452::on_beanadapt(const uint8_t* f, size_t len)
    {
        if (len < 4 + 1 + 40 + 6 + 2)
            return;
        uint8_t idx = f[4];
        if (idx >= BEAN_SLOTS)
            return;
        bean_names_[idx] = utf16be_name(f + 5, 40); // name spans both 20-byte slots
        bean_b0_[idx] = f[45];
        bean_b1_[idx] = f[46];
        bean_b2_[idx] = f[47];
        bean_configured_[idx] = (f[49] == 0x01); // B4 = configured flag (for "create")
        uint8_t b5 = f[50];
        bool turned_on = bean_b5_known_[idx] && !bean_b5_[idx] && b5;
        bean_b5_known_[idx] = true;
        bean_b5_[idx] = b5;
        // Deferred rename/delete: now that we have the current flags, write the new
        // name preserving roast/temp/grind.
        if (pending_rename_idx_ == idx) {
            pending_rename_idx_ = 0xff;
            // Empty pending name => delete (keep the machine's current name, clear B4).
            const std::string& nm = pending_rename_name_.empty() ? bean_names_[idx]
                                                                 : pending_rename_name_;
            write_beanadapt(idx, nm, bean_b0_[idx], bean_b1_[idx], bean_b2_[idx], pending_b4_);
            read_beanadapt(idx); // confirm the change once the write settles
        }
        apply_bean_options_();
        if (turned_on) {
            ESP_LOGI(TAG, "BeanAdapt B5 0->1 on slot %u -> active", idx);
            publish_bean_active_(idx);
        } else {
            int active = -1, nset = 0;
            bool all_known = true;
            for (uint8_t i = 0; i < BEAN_SLOTS; i++) {
                if (!bean_b5_known_[i])
                    all_known = false;
                else if (bean_b5_[i]) {
                    active = i;
                    nset++;
                }
            }
            if (all_known && nset == 1)
                publish_bean_active_((uint8_t)active);
        }
    }

    // b9 f0 (STM32->ESP): d0 07 b9 f0 [idx] [00]. The machine echoes the active
    // BeanAdapt profile here on connect and whenever WE switch it; a TFT-side
    // switch is covered by the B5 tracking in on_beanadapt().
    void ECAM452::on_bean_active(const uint8_t* f, size_t len)
    {
        if (len < 6)
            return;
        uint8_t idx = f[4];
        if (idx >= BEAN_SLOTS)
            return;
        publish_bean_active_(idx);
    }

    // a6 f0: d0 [len] a6 f0 [profile] [drink] [TLV recipe body] [crc]. Parse the
    // stored volume (tag 0x01) + intensity (tag 0x02) and, if this is the drink
    // currently selected in HA, publish them to the recipe controls.
    void ECAM452::on_recipe(const uint8_t* f, size_t len)
    {
        if (len < 8)
            return;
        uint8_t drink = f[5];
        const uint8_t* p = f + 6;
        const uint8_t* end = f + len - 2; // stop before CRC
        int vol = -1, inten = -1;
        while (p < end) {
            uint8_t tag = *p++;
            int tl = recipe_tag_len(tag);
            if (tl < 0 || p + tl > end)
                break;
            if (tag == 0x01)
                vol = (p[0] << 8) | p[1];
            else if (tag == 0x02)
                inten = p[0];
            p += tl;
        }
        if (recipe_drink_select_ == nullptr)
            return;
        auto idx = recipe_drink_select_->active_index();
        if (!idx.has_value() || *idx >= sizeof(RECIPE_IDS) || RECIPE_IDS[*idx] != drink)
            return;
        if (vol >= 0 && recipe_volume_number_ != nullptr)
            recipe_volume_number_->publish_state((float)vol);
        if (inten >= 1 && inten <= 5)
            publish_select_index_(recipe_intensity_select_, inten - 1);
    }

    // 95 f0 readback for 0x03ee = active TFT *user* profile index (0-based, so
    // user slot = val + 1). This is NOT the BeanAdapt index - that comes only from
    // the ba f0 B5 active flag (see on_beanadapt). Mapping 0x03ee to the BeanAdapt
    // dropdown was wrong and kept resetting it to "standard".
    void ECAM452::on_profile_addr(const uint8_t* f, size_t len)
    {
        if (len < 10)
            return;
        uint16_t addr = ecam_be16(f + 4);
        uint32_t val = ecam_be32(f + 6);
        if (addr == 0x03ee && val < USER_SLOTS) {
            active_user_slot_ = (uint8_t)val + 1;
            publish_user_active_(active_user_slot_);
        }
    }

    // ac f0: d0 12 ac f0 [profile] [up to 11 drink ids, 0 = empty] [crc].
    void ECAM452::on_favorites(const uint8_t* f, size_t len)
    {
        if (len < 6)
            return;
        uint8_t profile = f[4];
        std::string s;
        for (size_t i = 5; i + 2 < len; i++) { // skip profile byte, stop before CRC
            uint8_t id = f[i];
            if (id == 0)
                continue;
            const BrewCmd* c = find_brew(id);
            if (!s.empty())
                s += ", ";
            // Internal keys are snake_case; show them with spaces in HA.
            std::string nm = c ? c->name : "?";
            for (char& ch : nm)
                if (ch == '_')
                    ch = ' ';
            s += nm;
        }
        if (profile >= 1 && profile <= USER_SLOTS)
            fav_[profile] = s;
        if (favorites_text_sensor_ != nullptr) {
            std::string out;
            for (int p = 1; p <= USER_SLOTS; p++) {
                if (fav_[p].empty())
                    continue;
                if (!out.empty())
                    out += " | ";
                out += "P" + std::to_string(p) + ": " + fav_[p];
            }
            favorites_text_sensor_->publish_state(out.empty() ? "None" : out);
        }
    }

    // a4 f0: d0 [len] a4 f0 [start_slot] [count] [22B record(s): name(20)+icon+active].
    // Request/response (the factory module polls it; also re-sent after create/delete/
    // switch/rename). f[4] is the START SLOT of the records that follow, and the
    // records map to consecutive slots f[4], f[4]+1, ... (a single-record update has
    // f[4] = the one slot). The count byte f[5] is the TOTAL number of user profiles,
    // NOT the record count, so we derive the record count from the frame length. We
    // capture the names, persist them to flash and use them as the dropdown options.
    void ECAM452::on_user_profiles(const uint8_t* f, size_t len)
    {
        if (len < 8)
            return;
        uint8_t start = f[4];
        uint8_t count = f[5];
        user_count_ = count;
        int nrec = (int)(len - 8) / 22; // (total - d0/len/prop(2)/start/count - crc(2)) / 22
        if (nrec < 1)
            return;
        bool changed = false;
        int active_slot = -1;
        const uint8_t* rec = f + 6;
        for (int r = 0; r < nrec; r++, rec += 22) {
            int slot = start + r; // records are consecutive slots from the start slot
            if (slot < 1 || slot > USER_SLOTS)
                continue;
            int i = slot - 1;
            user_icon_[slot] = rec[20]; // 0xff = placeholder / no custom icon
            if (rec[21] == 0x01)
                active_slot = slot; // per-record active flag
            // A placeholder (icon 0xff, e.g. "Explorer N") is stored as an empty name
            // so it stays hidden from the dropdown; a real user stores its name.
            std::string nm = (rec[20] == 0xff) ? std::string() : utf16be_name(rec, 20);
            if (nm != user_names_[i]) {
                user_names_[i] = nm;
                changed = true;
            }
        }
        if (changed) {
            UserNames un { };
            for (int i = 0; i < USER_SLOTS; i++) {
                size_t k = 0;
                for (; k + 1 < sizeof(un.n[i]) && k < user_names_[i].size(); k++)
                    un.n[i][k] = user_names_[i][k];
                un.n[i][k] = '\0';
            }
            user_names_pref_.save(&un);
            ESP_LOGI(TAG, "saved TFT profile names: %s | %s | %s | %s",
                user_names_[0].c_str(), user_names_[1].c_str(),
                user_names_[2].c_str(), user_names_[3].c_str());
            apply_user_options_();
        }
        if (active_slot >= 1)
            publish_user_active_((uint8_t)active_slot);
    }

} // namespace ecam452
} // namespace esphome
