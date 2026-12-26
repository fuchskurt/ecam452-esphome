import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import pins
from esphome.components import uart
from esphome.const import CONF_ID

CODEOWNERS = ["@fuchskurt"]
DEPENDENCIES = ["uart"]

CONF_ECAM452_ID = "ecam452_id"
CONF_WLAN_DISABLE_PIN = "wlan_disable_pin"
CONF_BEAN_CAPACITY = "bean_capacity"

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
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(uart.UART_DEVICE_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "ecam452", baud_rate=115200, require_tx=True, require_rx=True
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_bean_capacity(config[CONF_BEAN_CAPACITY]))
    if CONF_WLAN_DISABLE_PIN in config:
        pin = await cg.gpio_pin_expression(config[CONF_WLAN_DISABLE_PIN])
        cg.add(var.set_wlan_disable_pin(pin))
