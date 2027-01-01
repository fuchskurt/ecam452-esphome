import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import switch
from esphome.const import ENTITY_CATEGORY_CONFIG, ENTITY_CATEGORY_NONE

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA, ecam452_ns

ECAM452Switch = ecam452_ns.class_("ECAM452Switch", switch.Switch)
SwitchType = ecam452_ns.enum("SwitchType", is_class=True)

# Config key -> (C++ type, icon, category). The key also names the hub setter
# (set_<key>_switch). Not restored: the machine tells the state.
TYPES = {
    "energy_saving": (SwitchType.ENERGY_SAVING, "mdi:leaf", ENTITY_CATEGORY_CONFIG),
    "beep": (SwitchType.BEEP, "mdi:volume-high", ENTITY_CATEGORY_CONFIG),
    "soft_tones": (SwitchType.SOFT_TONES, "mdi:volume-low", ENTITY_CATEGORY_CONFIG),
    # Of the drink that the recipe entities show, in the active profile.
    "favorite": (SwitchType.FAVORITE, "mdi:star", ENTITY_CATEGORY_CONFIG),
    "power": (SwitchType.POWER, "mdi:power", ENTITY_CATEGORY_NONE),
}

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {
        cv.Optional(key): switch.switch_schema(
            ECAM452Switch,
            entity_category=category,
            icon=icon,
            default_restore_mode="DISABLED",
        )
        for key, (_, icon, category) in TYPES.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key, (type_, _, _) in TYPES.items():
        if conf := config.get(key):
            var = await switch.new_switch(conf)
            await cg.register_parented(var, config[CONF_ECAM452_ID])
            cg.add(var.set_type(type_))
            cg.add(getattr(hub, f"set_{key}_switch")(var))
