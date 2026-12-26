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

// Recipes, TFT user profiles, favourites and BeanAdapt profiles.

#include "ecam452.h"

#include <algorithm>
#include <iterator>

#include "esphome/core/log.h"

namespace esphome::ecam452 {

static const char *const TAG = "ecam452";

// Drink ids behind the "Recipe: Drink" options, in the same order as in select.py.
static constexpr uint8_t RECIPE_IDS[] = {0x01, 0x02, 0x03, 0x04, 0x06, 0x07, 0x08, 0x10, 0x16};

static constexpr size_t USER_NAME_BYTES = 20;  // UTF-16BE, 10 characters
static constexpr size_t USER_RECORD_BYTES = 22;
static constexpr size_t BEAN_NAME_BYTES = 40;  // UTF-16BE, 20 characters
static constexpr uint8_t ICON_PLACEHOLDER = 0xff;

// ---------------------------------------------------------------------------
// Dynamic select options
// ---------------------------------------------------------------------------

bool DynamicOptions::apply(select::Select *sel, std::vector<std::string> &&new_names,
                           std::vector<uint8_t> &&new_slots) {
  if (sel == nullptr || new_names == this->names)
    return false;
  this->names = std::move(new_names);
  this->slots = std::move(new_slots);
  FixedVector<const char *> options;
  options.init(this->names.size());
  for (const auto &name : this->names)
    options.push_back(name.c_str());
  sel->traits.set_options(options);
  return true;
}

int DynamicOptions::position_of(uint8_t slot) const {
  for (size_t pos = 0; pos < this->slots.size(); pos++) {
    if (this->slots[pos] == slot)
      return (int) pos;
  }
  return -1;
}

void publish_select_index(select::Select *sel, size_t index) {
  if (sel == nullptr || index >= sel->size())
    return;
  auto current = sel->active_index();
  if (!sel->has_state() || !current.has_value() || *current != index)
    sel->publish_state(index);
}

// ---------------------------------------------------------------------------
// Recipes
// ---------------------------------------------------------------------------

void ECAM452::write_recipe(uint8_t drink_id, uint16_t volume_ml, uint8_t intensity) {
  this->pending_recipe_ = {drink_id, RECIPE_SAVE, intensity, volume_ml};
  this->read_recipe(this->active_user_slot_, drink_id);
}

void ECAM452::reset_recipe(uint8_t drink_id) {
  this->pending_recipe_ = {drink_id, RECIPE_RESET, 0, 0};
  this->read_recipe(this->active_user_slot_, drink_id);
}

int ECAM452::selected_recipe_id_() const {
  if (this->recipe_drink_select_ == nullptr)
    return -1;
  auto index = this->recipe_drink_select_->active_index();
  if (!index.has_value() || *index >= std::size(RECIPE_IDS))
    return -1;
  return RECIPE_IDS[*index];
}

void ECAM452::refresh_selected_recipe() {
  const int id = this->selected_recipe_id_();
  if (id >= 0)
    this->read_recipe(this->active_user_slot_, id);
}

void ECAM452::write_selected_recipe(uint16_t volume_ml, uint8_t intensity) {
  const int id = this->selected_recipe_id_();
  if (id >= 0)
    this->write_recipe(id, volume_ml, intensity);
}

void ECAM452::reset_selected_recipe() {
  const int id = this->selected_recipe_id_();
  if (id >= 0)
    this->reset_recipe(id);
}

void ECAM452::write_recipe_from_inputs() {
  if (this->recipe_intensity_select_ == nullptr || this->recipe_volume_number_ == nullptr)
    return;
  auto intensity = this->recipe_intensity_select_->active_index();
  if (!intensity.has_value() || !this->recipe_volume_number_->has_state())
    return;
  this->write_selected_recipe(this->recipe_volume_number_->state, *intensity + 1);
}

// a6 f0: d0 [len] a6 f0 [profile] [drink] [TLV body] [crc 2]. Publishes volume and intensity
// if the drink is the one selected in "Recipe: Drink", and sends a waiting change.
void ECAM452::on_recipe_(const uint8_t *frame, size_t len) {
  if (len < 9)
    return;
  const uint8_t profile = frame[4], drink = frame[5];
  const uint8_t *begin = frame + 6;
  const uint8_t *end = frame + len - 2;
  bool has_coffee = false, complete = true;
  int volume = -1, intensity = -1;
  for (const uint8_t *p = begin; p < end;) {
    const uint8_t tag = *p++;
    const int tag_len = recipe_tag_len(tag);
    if (tag_len < 0 || p + tag_len > end) {
      complete = false;
      break;
    }
    if (tag == RECIPE_TAG_VOLUME) {
      has_coffee = true;
      volume = be16(p);
    } else if (tag == RECIPE_TAG_WATER && !has_coffee) {
      volume = be16(p);
    } else if (tag == RECIPE_TAG_INTENSITY) {
      intensity = p[0];
    }
    p += tag_len;
  }

  if (this->pending_recipe_.drink == drink && drink != 0 && profile == this->active_user_slot_) {
    const auto edit = this->pending_recipe_;
    this->pending_recipe_ = {};
    if (!complete) {
      ESP_LOGW(TAG, "Recipe 0x%02x not changed: the stored one cannot be read", drink);
      return;
    }
    // Everything else stays as it is stored, a milk drink needs its milk and accessory.
    std::vector<uint8_t> data = {drink, 0x00};
    for (const uint8_t *p = begin; p < end;) {
      const uint8_t tag = *p++;
      const int tag_len = recipe_tag_len(tag);
      if (tag != RECIPE_TAG_RINSE) {
        data.push_back(tag);
        const bool save = edit.operation == RECIPE_SAVE;
        if (save && tag == (has_coffee ? RECIPE_TAG_VOLUME : RECIPE_TAG_WATER)) {
          data.push_back(edit.volume >> 8);
          data.push_back(edit.volume & 0xff);
        } else if (save && tag == RECIPE_TAG_INTENSITY) {
          data.push_back(edit.intensity);
        } else {
          data.insert(data.end(), p, p + tag_len);
        }
      }
      p += tag_len;
    }
    data.insert(data.end(), {RECIPE_TAG_RINSE, 0x00, recipe_tail(profile, edit.operation)});
    this->enqueue_(PROP_RECIPE, data);
    this->read_recipe(profile, drink);  // confirm
    return;
  }

  if (this->selected_recipe_id_() != drink)
    return;
  if (volume >= 0 && this->recipe_volume_number_ != nullptr)
    this->recipe_volume_number_->publish_state(volume);
  if (intensity >= 1 && intensity <= 5)
    publish_select_index(this->recipe_intensity_select_, intensity - 1);
}

// ---------------------------------------------------------------------------
// TFT user profiles
// ---------------------------------------------------------------------------

// a5 f0 create / rename: [slot][count][name 20B][00][ff]. Any non-zero byte in the [00]
// position corrupts the record and the STM32 resets the profile to its factory default.
void ECAM452::create_profile(uint8_t slot, const std::string &name, uint8_t total) {
  std::vector<uint8_t> data = {slot, total};
  utf16be_encode(data, name, USER_NAME_BYTES);
  data.push_back(0x00);
  data.push_back(0xff);
  this->send_frame_(PROP_USER_WRITE, data);
}

// a5 f0 delete: [slot][count][zeros 20B][ff][00].
void ECAM452::delete_profile(uint8_t slot, uint8_t total) {
  std::vector<uint8_t> data = {slot, total};
  data.insert(data.end(), USER_NAME_BYTES, 0x00);
  data.push_back(0xff);
  data.push_back(0x00);
  this->send_frame_(PROP_USER_WRITE, data);
}

void ECAM452::set_user_profile_name(uint8_t slot, const std::string &name) {
  if (slot < 1 || slot > USER_SLOTS)
    return;
  this->create_profile(slot, name, this->user_count_ ? this->user_count_ : slot);
}

// The machine pushes a4 f0 after a create, which updates the dropdown.
void ECAM452::create_user_profile(const std::string &name) {
  if (name.empty())
    return;
  for (uint8_t slot = 1; slot <= USER_SLOTS; slot++) {
    if (!this->users_[slot - 1].name.empty())
      continue;
    const uint8_t count = this->user_count_ ? this->user_count_ + 1 : slot;
    ESP_LOGI(TAG, "Creating user profile '%s' in slot %u (count %u)", name.c_str(), slot, count);
    this->create_profile(slot, name, count);
    this->read_user_profiles_();
    return;
  }
  ESP_LOGW(TAG, "Create user profile: all %u slots in use", USER_SLOTS);
}

void ECAM452::select_user_position(size_t pos) {
  if (pos < this->user_options_.slots.size())
    this->switch_profile(this->user_options_.slots[pos]);
}

// a4 f0 request: [start slot][count].
void ECAM452::read_user_profiles_() {
  this->enqueue_(PROP_USER_LIST, {0x01, this->user_count_ ? this->user_count_ : USER_SLOTS});
}

// Lists only created profiles; placeholder slots have an empty name.
void ECAM452::apply_user_options_() {
  std::vector<std::string> names;
  std::vector<uint8_t> slots;
  for (uint8_t slot = 1; slot <= USER_SLOTS; slot++) {
    if (this->users_[slot - 1].name.empty())
      continue;
    names.push_back(this->users_[slot - 1].name);
    slots.push_back(slot);
  }
  if (names.empty()) {
    names.emplace_back("Profile 1");
    slots.push_back(1);
  }
  this->user_options_.apply(this->profile_select_, std::move(names), std::move(slots));
}

void ECAM452::publish_user_active_(uint8_t slot) {
  const int pos = this->user_options_.position_of(slot);
  if (pos >= 0)
    publish_select_index(this->profile_select_, pos);
}

void ECAM452::save_user_names_() {
  StoredUserNames stored{};
  for (uint8_t i = 0; i < USER_SLOTS; i++)
    this->users_[i].name.copy(stored.names[i], sizeof(stored.names[i]) - 1);
  this->user_names_pref_.save(&stored);
}

// a4 f0: d0 [len] a4 f0 [start slot] [user count] [22-byte records] [crc 2]. Records are for
// consecutive slots from the start slot; each is [name 20B][icon][cup]. The count byte
// is the total number of users, not the number of records.
void ECAM452::on_user_profiles_(const uint8_t *frame, size_t len) {
  if (len < 8)
    return;
  const uint8_t start = frame[4];
  this->user_count_ = frame[5];
  const size_t records = (len - 8) / USER_RECORD_BYTES;
  bool changed = false;
  for (size_t r = 0; r < records; r++) {
    const uint8_t *rec = frame + 6 + r * USER_RECORD_BYTES;
    const size_t slot = start + r;
    if (slot < 1 || slot > USER_SLOTS)
      continue;
    UserSlot &user = this->users_[slot - 1];
    const uint8_t icon = rec[USER_NAME_BYTES];
    std::string name = icon == ICON_PLACEHOLDER ? std::string() : utf16be_decode(rec, USER_NAME_BYTES);
    if (name != user.name) {
      user.name = std::move(name);
      changed = true;
    }
  }
  if (changed) {
    this->save_user_names_();
    ESP_LOGI(TAG, "TFT user profiles: %s | %s | %s | %s", this->users_[0].name.c_str(), this->users_[1].name.c_str(),
             this->users_[2].name.c_str(), this->users_[3].name.c_str());
    this->apply_user_options_();
  }
  // The active user comes from a9 f0 and 95 f0.
  this->publish_user_active_(this->active_user_slot_);
}

// a9 f0: d0 07 a9 f0 [slot] [00] [crc 2]
void ECAM452::on_user_active_(const uint8_t *frame, size_t len) {
  if (len < 6)
    return;
  const uint8_t slot = frame[4];
  if (slot >= 1 && slot <= USER_SLOTS) {
    this->active_user_slot_ = slot;
    this->publish_user_active_(slot);
  }
}

// 95 f0 at 0x03ee: active TFT user, 0-based. Not the BeanAdapt profile.
void ECAM452::on_profile_setting_(const uint8_t *frame, size_t len) {
  if (len < 12)
    return;
  const uint32_t value = be32(frame + 6);
  if (be16(frame + 4) == ADDR_ACTIVE_USER && value < USER_SLOTS) {
    this->active_user_slot_ = value + 1;
    this->publish_user_active_(this->active_user_slot_);
  }
}

// ---------------------------------------------------------------------------
// Favourites
// ---------------------------------------------------------------------------

// ad f0: [profile][11 drink ids, 0 = empty].
void ECAM452::write_favorites(uint8_t profile, const std::vector<uint8_t> &drinks) {
  if (profile < 1 || profile > USER_SLOTS || drinks.size() > FAV_MAX)
    return;
  std::vector<uint8_t> data = {profile};
  for (uint8_t id : drinks) {
    if (find_brew(id) == nullptr) {
      ESP_LOGW(TAG, "write_favorites: unknown drink id 0x%02x", id);
      return;
    }
    data.push_back(id);
  }
  data.resize(1 + FAV_MAX, 0x00);
  this->enqueue_(PROP_FAVORITES_WRITE, data);
  this->read_favorites_(profile);
}

void ECAM452::read_all_favorites_() {
  for (uint8_t profile = 1; profile <= USER_SLOTS; profile++)
    this->read_favorites_(profile);
}

// ac f0: d0 [len] ac f0 [profile] [drink ids, 0 = empty] [crc 2]
void ECAM452::on_favorites_(const uint8_t *frame, size_t len) {
  if (len < 6)
    return;
  const uint8_t profile = frame[4];
  std::string list;
  for (size_t i = 5; i + 2 < len; i++) {
    if (frame[i] == 0)
      continue;
    const BrewCmd *cmd = find_brew(frame[i]);
    std::string name = cmd != nullptr ? cmd->name : "?";
    std::replace(name.begin(), name.end(), '_', ' ');
    if (!list.empty())
      list += ", ";
    list += name;
  }
  if (profile >= 1 && profile <= USER_SLOTS)
    this->users_[profile - 1].favorites = list;

  if (this->favorites_text_sensor_ == nullptr)
    return;
  std::string out;
  for (uint8_t slot = 1; slot <= USER_SLOTS; slot++) {
    const std::string &favs = this->users_[slot - 1].favorites;
    if (favs.empty())
      continue;
    if (!out.empty())
      out += " | ";
    out += "P" + std::to_string(slot) + ": " + favs;
  }
  this->favorites_text_sensor_->publish_state(out.empty() ? "None" : out);
}

// ---------------------------------------------------------------------------
// BeanAdapt
// ---------------------------------------------------------------------------

// bb f0: [slot][name 40B][B0][B1][B2][B3=0][B4]
void ECAM452::write_beanadapt(uint8_t slot, const std::string &name, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b4) {
  std::vector<uint8_t> data = {slot};
  utf16be_encode(data, name, BEAN_NAME_BYTES);
  data.insert(data.end(), {b0, b1, b2, 0x00, b4});
  this->send_frame_(PROP_BEAN_WRITE, data);
}

// Rename and delete keep B0-B2, so the slot is read first and written in on_beanadapt_().
// Delete clears B4; the machine then restores the factory name itself.
void ECAM452::set_beanadapt_name(uint8_t slot, const std::string &name) {
  if (slot >= BEAN_SLOTS)
    return;
  this->pending_bean_slot_ = slot;
  this->pending_bean_name_ = name;
  this->pending_bean_b4_ = 0x01;
  this->read_beanadapt(slot);
}

void ECAM452::delete_beanadapt(uint8_t slot) {
  if (slot >= BEAN_SLOTS)
    return;
  this->pending_bean_slot_ = slot;
  this->pending_bean_name_.clear();
  this->pending_bean_b4_ = 0x00;
  this->read_beanadapt(slot);
}

void ECAM452::calibrate_beanadapt(uint8_t slot, const std::string &name, const std::string &roast, int grinder,
                                  const std::string &feedback) {
  const BeanAdaptResult r = beanadapt_calc(roast, grinder, feedback);
  ESP_LOGI(TAG, "BeanAdapt slot %u '%s': roast=%s grind=%d feedback=%s -> B0=%02x B1=%02x B2=%02x dial=%d", slot,
           name.c_str(), roast.c_str(), grinder, feedback.c_str(), r.b0, r.b1, r.b2, r.dial);
  if (this->bean_dial_sensor_ != nullptr)
    this->bean_dial_sensor_->publish_state(r.dial);
  this->write_beanadapt(slot, name, r.b0, r.b1, r.b2);
}

// Slot 0 (Standard) is never touched.
void ECAM452::create_beanadapt(const std::string &name, const std::string &roast, int grinder,
                               const std::string &feedback) {
  if (name.empty())
    return;
  for (uint8_t slot = 1; slot < BEAN_SLOTS; slot++) {
    if (this->beans_[slot].configured)
      continue;
    this->calibrate_beanadapt(slot, name, roast, grinder, feedback);
    this->read_beanadapt(slot);
    return;
  }
  ESP_LOGW(TAG, "BeanAdapt create: all %u profiles configured", BEAN_SLOTS - 1);
}

// The wizard only distinguishes dark from other roasts.
void ECAM452::create_beanadapt_from_inputs(const std::string &name) {
  std::string roast = "light";
  if (this->bean_roast_select_ != nullptr && this->bean_roast_select_->current_option() == "Dark")
    roast = "dark";
  std::string taste = "balanced";
  if (this->bean_taste_select_ != nullptr) {
    if (this->bean_taste_select_->current_option() == "Too Watery") {
      taste = "too_watery";
    } else if (this->bean_taste_select_->current_option() == "Too Strong") {
      taste = "too_strong";
    }
  }
  int grinder = 4;
  if (this->bean_grind_number_ != nullptr && this->bean_grind_number_->has_state())
    grinder = (int) this->bean_grind_number_->state;
  this->create_beanadapt(name, roast, grinder, taste);
}

int ECAM452::selected_bean_slot_() const {
  if (this->beanadapt_select_ == nullptr)
    return -1;
  auto pos = this->beanadapt_select_->active_index();
  if (!pos.has_value() || *pos >= this->bean_options_.slots.size())
    return -1;
  return this->bean_options_.slots[*pos];
}

void ECAM452::select_bean_position(size_t pos) {
  if (pos < this->bean_options_.slots.size())
    this->set_bean_profile(this->bean_options_.slots[pos]);
}

void ECAM452::rename_selected_beanadapt(const std::string &name) {
  const int slot = this->selected_bean_slot_();
  if (slot >= 0 && !name.empty())
    this->set_beanadapt_name(slot, name);
}

void ECAM452::delete_selected_beanadapt() {
  const int slot = this->selected_bean_slot_();
  if (slot >= 0)
    this->delete_beanadapt(slot);
}

void ECAM452::read_all_beanadapt_() {
  for (uint8_t slot = 0; slot < BEAN_SLOTS; slot++)
    this->read_beanadapt(slot);
}

// Lists Standard plus the configured profiles, as "<slot>: <name>".
void ECAM452::apply_bean_options_() {
  std::vector<std::string> names;
  std::vector<uint8_t> slots;
  for (uint8_t slot = 0; slot < BEAN_SLOTS; slot++) {
    if (slot != 0 && !this->beans_[slot].configured)
      continue;
    std::string name = this->beans_[slot].name;
    if (name.empty())
      name = slot == 0 ? "Standard" : "Profile " + std::to_string(slot);
    names.push_back(std::to_string(slot) + ": " + name);
    slots.push_back(slot);
  }
  this->bean_options_.apply(this->beanadapt_select_, std::move(names), std::move(slots));
}

void ECAM452::publish_bean_active_(uint8_t slot) {
  if (this->beanadapt_select_ == nullptr || slot >= BEAN_SLOTS)
    return;
  this->apply_bean_options_();
  const int pos = this->bean_options_.position_of(slot);
  if (pos < 0)
    return;
  auto current = this->beanadapt_select_->active_index();
  if (!current.has_value() || *current != (size_t) pos)
    publish_select_index(this->beanadapt_select_, pos);
}

// ba f0: d0 34 ba f0 [slot] [name 40B] [B0..B5] [crc 2]
//
// A profile switch on the TFT only shows up in the B5 active flag. Some machines leave B5 set
// on several profiles, so the dropdown follows a B5 0 -> 1 transition, or a single set flag
// once every slot has been read.
void ECAM452::on_beanadapt_(const uint8_t *frame, size_t len) {
  if (len < 4 + 1 + BEAN_NAME_BYTES + 6 + 2)
    return;
  const uint8_t slot = frame[4];
  if (slot >= BEAN_SLOTS)
    return;
  const uint8_t *flags = frame + 5 + BEAN_NAME_BYTES;
  BeanSlot &bean = this->beans_[slot];
  bean.name = utf16be_decode(frame + 5, BEAN_NAME_BYTES);
  bean.b0 = flags[0];
  bean.b1 = flags[1];
  bean.b2 = flags[2];
  bean.configured = flags[4] == 0x01;
  const bool active = flags[5] != 0;
  const bool turned_on = bean.read && !bean.active && active;
  bean.read = true;
  bean.active = active;

  if (this->pending_bean_slot_ == slot) {
    this->pending_bean_slot_ = NO_SLOT;
    const std::string &name = this->pending_bean_name_.empty() ? bean.name : this->pending_bean_name_;
    this->write_beanadapt(slot, name, bean.b0, bean.b1, bean.b2, this->pending_bean_b4_);
    this->read_beanadapt(slot);  // confirm
  }

  this->apply_bean_options_();
  if (turned_on) {
    ESP_LOGI(TAG, "BeanAdapt slot %u became active", slot);
    this->publish_bean_active_(slot);
    return;
  }
  int active_slot = -1;
  uint8_t active_count = 0;
  for (uint8_t i = 0; i < BEAN_SLOTS; i++) {
    if (!this->beans_[i].read)
      return;
    if (this->beans_[i].active) {
      active_slot = i;
      active_count++;
    }
  }
  if (active_count == 1)
    this->publish_bean_active_(active_slot);
}

// b9 f0: d0 07 b9 f0 [slot] [00] [crc 2]. Sent on connect and when we switch the profile.
void ECAM452::on_bean_active_(const uint8_t *frame, size_t len) {
  if (len >= 6)
    this->publish_bean_active_(frame[4]);
}

}  // namespace esphome::ecam452
