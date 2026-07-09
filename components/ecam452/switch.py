import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import switch
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA, ecam452_ns

ECAM452Switch = ecam452_ns.class_("ECAM452Switch", switch.Switch)
SwitchType = ecam452_ns.enum("SwitchType", is_class=True)

# Config key -> (C++ type, icon). The key also names the hub setter
# (set_<key>_switch). State restore is disabled: both reflect (and are
# overwritten by) the machine's own user_conf once it is read on connect.
TYPES = {
    "energy_saving": (SwitchType.ENERGY_SAVING, "mdi:leaf"),
    "beep": (SwitchType.BEEP, "mdi:volume-high"),
}

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {
        cv.Optional(key): switch.switch_schema(
            ECAM452Switch,
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon=icon,
            default_restore_mode="DISABLED",
        )
        for key, (_, icon) in TYPES.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key, (type_, _) in TYPES.items():
        if conf := config.get(key):
            var = await switch.new_switch(conf)
            await cg.register_parented(var, config[CONF_ECAM452_ID])
            cg.add(var.set_type(type_))
            cg.add(getattr(hub, f"set_{key}_switch")(var))
