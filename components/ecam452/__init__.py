import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import pins
from esphome.components import ota, time as time_, uart
from esphome.const import CONF_ID, CONF_OTA, CONF_TIME_ID
from esphome.core import CORE

CODEOWNERS = ["@fuchskurt"]
DEPENDENCIES = ["uart"]

CONF_ECAM452_ID = "ecam452_id"
CONF_WLAN_DISABLE_PIN = "wlan_disable_pin"
CONF_BEAN_CAPACITY = "bean_capacity"

# Key and name of each drink in the order of their numbers, which begin with 1.
DRINKS = (
    ("espresso", "Espresso"),
    ("2x_espresso", "2x Espresso"),
    ("coffee", "Coffee"),
    ("long_coffee", "Long Coffee"),
    ("doppio_pl", "Doppio Più"),
    ("americano", "Americano"),
    ("coffee_pot", "Coffee Pot"),
    ("cappuccino", "Cappuccino"),
    ("latte_macch", "Latte Macchiato"),
    ("caffelatte", "Caffè Latte"),
    ("flat_white", "Flat White"),
    ("espr_macch", "Espresso Macchiato"),
    ("capp_doppio_pl", "Cappuccino Doppio Più"),
    ("capp_reverse", "Cappuccino Reverse"),
    ("cortado", "Cortado"),
    ("hot_milk", "Hot Milk"),
    ("hot_water", "Hot Water"),
    ("tea", "Tea"),
    ("brew_over_ice", "Brew Over Ice"),
    ("ice_espr", "Iced Espresso"),
    ("i_americano", "Iced Americano"),
    ("i_cappuccino", "Iced Cappuccino"),
    ("i_capp_mix", "Iced Cappuccino Mix"),
    ("i_latte_macch", "Iced Latte Macchiato"),
    ("i_caffelatte", "Iced Caffè Latte"),
    ("i_flatwhite", "Iced Flat White"),
    ("i_coldmilk", "Cold Milk"),
    ("cb_coffee", "Cold Brew"),
    ("cb_coffee_ess", "Cold Brew Espresso"),
    ("cb_coffee_pot", "Cold Brew Pot"),
    ("cb_latte", "Cold Brew Latte"),
    ("cb_cappuccino", "Cold Brew Cappuccino"),
    ("m_americano", "To Go Americano"),
    ("m_cappuccino", "To Go Cappuccino"),
    ("m_capp_mix", "To Go Cappuccino Mix"),
    ("m_latte_macch", "To Go Latte Macchiato"),
    ("m_caffelatte", "To Go Caffè Latte"),
    ("m_flat_white", "To Go Flat White"),
    ("m_hot_milk", "To Go Hot Milk"),
    ("mi_over_ice", "To Go Over Ice"),
    ("mi_americano", "To Go Iced Americano"),
    ("mi_capp", "To Go Iced Cappuccino"),
    ("mi_capp_mix", "To Go Iced Cappuccino Mix"),
    ("mi_latte_macch", "To Go Iced Latte Macchiato"),
    ("mi_cafflatt", "To Go Iced Caffè Latte"),
    ("mi_flat_white", "To Go Iced Flat White"),
    ("mi_cold_milk", "To Go Cold Milk"),
    ("cb_mug", "To Go Cold Brew"),
    ("cb_latte_mug", "To Go Cold Brew Latte"),
    ("cb_capp_mug", "To Go Cold Brew Cappuccino"),
)
SIZES = ("Small", "Medium", "Large")

ecam452_ns = cg.esphome_ns.namespace("ecam452")
ECAM452 = ecam452_ns.class_("ECAM452", cg.Component, uart.UARTDevice)

ECAM452_BASE_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_ECAM452_ID): cv.use_id(ECAM452),
    }
)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(ECAM452),
            # TFT WLAN-disable request (EN-Pin, J1A pin 7)
            cv.Optional(CONF_WLAN_DISABLE_PIN): pins.gpio_input_pin_schema,
            # Beans in a full hopper, in grams
            cv.Optional(CONF_BEAN_CAPACITY, default=420): cv.int_range(
                min=50, max=2000
            ),
            # Clock of the display
            cv.Optional(CONF_TIME_ID): cv.use_id(time_.RealTimeClock),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(uart.UART_DEVICE_SCHEMA)
)

# The component changes the rate for the loader of the power board by itself.
FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "ecam452", baud_rate=2000000, require_tx=True, require_rx=True
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_drinks([name for _, name in DRINKS]))
    cg.add(var.set_bean_capacity(config[CONF_BEAN_CAPACITY]))
    if CONF_TIME_ID in config:
        cg.add(var.set_clock(await cg.get_variable(config[CONF_TIME_ID])))
    # The display shows the update of this ESP32.
    if CONF_OTA in CORE.config:
        ota.request_ota_state_listeners()
    if CONF_WLAN_DISABLE_PIN in config:
        pin = await cg.gpio_pin_expression(config[CONF_WLAN_DISABLE_PIN])
        cg.add(var.set_wlan_disable_pin(pin))
