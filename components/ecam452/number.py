import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import number
from esphome.const import ENTITY_CATEGORY_CONFIG, UNIT_PERCENT, UNIT_SECOND

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA, ecam452_ns

ECAM452Number = ecam452_ns.class_("ECAM452Number", number.Number)
NumberType = ecam452_ns.enum("NumberType", is_class=True)

UNIT_MILLILITRE = "mL"

# Config key -> (C++ type, min, max, step, unit, icon). The key also names the hub setter (set_<key>_number).
# An amount that a drink does not have is 0.
TYPES = {
    "recipe_volume": (
        NumberType.RECIPE_COFFEE,
        0,
        250,
        1,
        UNIT_MILLILITRE,
        "mdi:coffee",
    ),
    "recipe_milk": (NumberType.RECIPE_MILK, 0, 75, 0.5, UNIT_SECOND, "mdi:cup"),
    "recipe_water": (
        NumberType.RECIPE_WATER,
        0,
        500,
        5,
        UNIT_MILLILITRE,
        "mdi:cup-water",
    ),
    # The dial of the grinder that the user sets by hand, 0 for none.
    "bean_grind": (NumberType.BEAN_GRIND, 0, 7, 1, None, "mdi:cog"),
    "brightness": (NumberType.BRIGHTNESS, 10, 100, 5, UNIT_PERCENT, "mdi:brightness-6"),
}

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {
        cv.Optional(key): number.number_schema(
            ECAM452Number,
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon=icon,
            unit_of_measurement=unit or cv.UNDEFINED,
        )
        for key, (_, _, _, _, unit, icon) in TYPES.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key, (type_, min_v, max_v, step, _, _) in TYPES.items():
        if conf := config.get(key):
            var = await number.new_number(
                conf, min_value=min_v, max_value=max_v, step=step
            )
            await cg.register_parented(var, config[CONF_ECAM452_ID])
            cg.add(var.set_type(type_))
            cg.add(getattr(hub, f"set_{key}_number")(var))
