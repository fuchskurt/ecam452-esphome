import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA, ecam452_ns

ECAM452Text = ecam452_ns.class_("ECAM452Text", text.Text, cg.Component)
TextType = ecam452_ns.enum("TextType", is_class=True)

# Config key -> (C++ type, whether the hub shows a name in it, icon). The value is applied on Enter.
TYPES = {
    "profile_name": (TextType.PROFILE_NAME, True, "mdi:account-edit"),
    "beanadapt_name": (TextType.BEANADAPT_RENAME, True, "mdi:rename-box"),
    "beanadapt_create": (TextType.BEANADAPT_CREATE, False, "mdi:plus-box"),
}
# A name has at most 16 bytes, so one with umlauts is shorter.
NAME_LENGTH = 16

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {
        cv.Optional(key): text.text_schema(
            ECAM452Text,
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon=icon,
            mode="TEXT",
        ).extend(cv.COMPONENT_SCHEMA)
        for key, (_, _, icon) in TYPES.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key, (type_, is_shown, _) in TYPES.items():
        if conf := config.get(key):
            var = await text.new_text(conf, max_length=NAME_LENGTH)
            await cg.register_component(var, conf)
            await cg.register_parented(var, config[CONF_ECAM452_ID])
            cg.add(var.set_type(type_))
            if is_shown:
                cg.add(getattr(hub, f"set_{key}_text")(var))
