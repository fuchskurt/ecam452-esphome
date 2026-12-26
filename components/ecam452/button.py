import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA, ecam452_ns

ECAM452Button = ecam452_ns.class_("ECAM452Button", button.Button)
ButtonAction = ecam452_ns.enum("ButtonAction", is_class=True)

CONF_DRINK = "drink"
CONF_ACTION = "action"

# Drink key -> wire id. Keep in sync with BREW_CMDS in ecam452_protocol.cpp.
DRINKS = {
    # Coffee / espresso (accessory: any)
    "espresso": 0x01,
    "coffee": 0x02,
    "long_coffee": 0x03,
    "2x_espresso": 0x04,
    "doppio_pl": 0x05,
    "espresso_bs": 0xC8,
    # Dispenser drinks (water spout)
    "americano": 0x06,
    "hot_water": 0x10,
    "tea": 0x16,
    # Coffee pot (accessory: any)
    "coffee_pot": 0x17,
    # Hot milk drinks (hot milk carafe)
    "cortado": 0x18,
    "cappuccino": 0x07,
    "latte_macch": 0x08,
    "caffelatte": 0x09,
    "flat_white": 0x0A,
    "espr_macch": 0x0B,
    "hot_milk": 0x0C,
    "capp_doppio_pl": 0x0D,
    "capp_reverse": 0x0F,
    # Brew over ice (accessory: any)
    "brew_over_ice": 0x1B,
    # Iced milk drinks (cold milk carafe)
    "i_americano": 0x32,
    "i_cappuccino": 0x33,
    "i_latte_macch": 0x34,
    "i_capp_mix": 0x35,
    "i_flatwhite": 0x36,
    "i_coldmilk": 0x37,
    "i_caffelatte": 0x38,
    "ice_espr": 0x39,
    # To go, hot (hot milk carafe)
    "m_americano": 0x50,
    "m_cappuccino": 0x51,
    "m_latte_macch": 0x52,
    "m_caffelatte": 0x53,
    "m_capp_mix": 0x54,
    "m_flat_white": 0x55,
    "m_hot_milk": 0x56,
    # To go, iced (cold milk carafe)
    "mi_over_ice": 0x64,
    "mi_americano": 0x65,
    "mi_capp": 0x66,
    "mi_latte_macch": 0x67,
    "mi_cafflatt": 0x68,
    "mi_capp_mix": 0x69,
    "mi_flat_white": 0x6A,
    "mi_cold_milk": 0x6B,
    # Cold brew (milk drinks: cold milk carafe)
    "cb_coffee": 0x78,
    "cb_coffee_ess": 0x79,
    "cb_coffee_pot": 0x7A,
    "cb_latte": 0x7B,
    "cb_cappuccino": 0x7C,
    "cb_mug": 0x8C,
    "cb_latte_mug": 0x8D,
    "cb_capp_mug": 0x8E,
}

ACTIONS = {
    "power": ButtonAction.POWER,
    "cancel": ButtonAction.CANCEL,
    "recipe_write": ButtonAction.RECIPE_WRITE,
    "recipe_reset": ButtonAction.RECIPE_RESET,
    "beanadapt_delete": ButtonAction.BEANADAPT_DELETE,
    "beans_refilled": ButtonAction.BEANS_REFILLED,
}

CONFIG_SCHEMA = cv.All(
    button.button_schema(ECAM452Button)
    .extend(ECAM452_BASE_SCHEMA)
    .extend(
        {
            cv.Optional(CONF_DRINK): cv.one_of(*DRINKS, lower=True),
            cv.Optional(CONF_ACTION): cv.one_of(*ACTIONS, lower=True),
        }
    ),
    cv.has_exactly_one_key(CONF_DRINK, CONF_ACTION),
)


async def to_code(config):
    var = await button.new_button(config)
    await cg.register_parented(var, config[CONF_ECAM452_ID])
    if CONF_DRINK in config:
        cg.add(var.set_drink(DRINKS[config[CONF_DRINK]]))
    else:
        cg.add(var.set_action(ACTIONS[config[CONF_ACTION]]))
