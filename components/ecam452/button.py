import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button

from . import CONF_ECAM452_ID, DRINKS, ECAM452_BASE_SCHEMA, SIZES, ecam452_ns

ECAM452Button = ecam452_ns.class_("ECAM452Button", button.Button)
ButtonAction = ecam452_ns.enum("ButtonAction", is_class=True)

CONF_DRINK = "drink"
CONF_ACTION = "action"
CONF_SIZE = "size"

DRINK_NUMBERS = {key: number for number, (key, _) in enumerate(DRINKS, 1)}
SIZE_NUMBERS = {name.lower(): number for number, name in enumerate(SIZES)}

ACTIONS = {
    "power": ButtonAction.POWER,
    "cancel": ButtonAction.CANCEL,
    "confirm": ButtonAction.CONFIRM,
    "more": ButtonAction.MORE,
    "rinse": ButtonAction.RINSE,
    "clean_milk": ButtonAction.CLEAN_MILK,
    "descale": ButtonAction.DESCALE,
    "change_filter": ButtonAction.CHANGE_FILTER,
    "empty": ButtonAction.EMPTY,
    "remove_brew_unit": ButtonAction.REMOVE_BREW_UNIT,
    "remove_filter": ButtonAction.REMOVE_FILTER,
    "recipe_brew": ButtonAction.RECIPE_BREW,
    "recipe_write": ButtonAction.RECIPE_WRITE,
    "recipe_reset": ButtonAction.RECIPE_RESET,
    "beanadapt_delete": ButtonAction.BEANADAPT_DELETE,
    "beans_refilled": ButtonAction.BEANS_REFILLED,
    "end_quick_display": ButtonAction.END_QUICK_DISPLAY,
}

CONFIG_SCHEMA = cv.All(
    button.button_schema(ECAM452Button)
    .extend(ECAM452_BASE_SCHEMA)
    .extend(
        {
            cv.Optional(CONF_DRINK): cv.one_of(*DRINK_NUMBERS, lower=True),
            cv.Optional(CONF_SIZE, default="medium"): cv.one_of(
                *SIZE_NUMBERS, lower=True
            ),
            cv.Optional(CONF_ACTION): cv.one_of(*ACTIONS, lower=True),
        }
    ),
    cv.has_exactly_one_key(CONF_DRINK, CONF_ACTION),
)


async def to_code(config):
    var = await button.new_button(config)
    await cg.register_parented(var, config[CONF_ECAM452_ID])
    if CONF_DRINK in config:
        drink = DRINK_NUMBERS[config[CONF_DRINK]]
        cg.add(var.set_drink(drink, SIZE_NUMBERS[config[CONF_SIZE]]))
    else:
        cg.add(var.set_action(ACTIONS[config[CONF_ACTION]]))
