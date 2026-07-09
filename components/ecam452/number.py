import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import number
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA, ecam452_ns

ECAM452Number = ecam452_ns.class_("ECAM452Number", number.Number, cg.Component)

UNIT_MILLILITRE = "mL"

# Config key -> (min, max, step, initial, unit, icon). The key also names the
# hub setter (set_<key>_number). Both are optimistic value holders consumed by
# the Recipe: Write / BeanAdapt: Create actions.
TYPES = {
    "recipe_volume": (20, 420, 5, 40, UNIT_MILLILITRE, "mdi:cup-water"),
    "bean_grind": (1, 7, 1, 4, None, "mdi:cog"),
}

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {
        cv.Optional(key): number.number_schema(
            ECAM452Number,
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon=icon,
            unit_of_measurement=unit if unit else cv.UNDEFINED,
        ).extend(cv.COMPONENT_SCHEMA)
        for key, (_, _, _, _, unit, icon) in TYPES.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key, (min_v, max_v, step, initial, _, _) in TYPES.items():
        if conf := config.get(key):
            var = await number.new_number(
                conf, min_value=min_v, max_value=max_v, step=step
            )
            await cg.register_component(var, conf)
            cg.add(var.set_initial_value(initial))
            cg.add(getattr(hub, f"set_{key}_number")(var))
