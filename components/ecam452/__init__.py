import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import pins
from esphome.components import uart
from esphome.const import CONF_ID

CODEOWNERS = ["@fuchskurt"]
DEPENDENCIES = ["uart"]
MULTI_CONF = False

CONF_ECAM452_ID = "ecam452_id"
CONF_WLAN_DISABLE_PIN = "wlan_disable_pin"

ecam452_ns = cg.esphome_ns.namespace("ecam452")
ECAM452 = ecam452_ns.class_("ECAM452", cg.Component, uart.UARTDevice)

# Shared by the entity platforms to reference the hub.
ECAM452_BASE_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_ECAM452_ID): cv.use_id(ECAM452),
    }
)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(ECAM452),
            # TFT WLAN-disable request input (EN-Pin, J1A pin 7).
            cv.Optional(CONF_WLAN_DISABLE_PIN): pins.gpio_input_pin_schema,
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
    if CONF_WLAN_DISABLE_PIN in config:
        pin = await cg.gpio_pin_expression(config[CONF_WLAN_DISABLE_PIN])
        cg.add(var.set_wlan_disable_pin(pin))
