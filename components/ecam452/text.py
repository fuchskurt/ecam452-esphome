import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text
from esphome.const import CONF_ID, ENTITY_CATEGORY_CONFIG

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA, ecam452_ns

ECAM452Text = ecam452_ns.class_("ECAM452Text", text.Text, cg.Component)
TextType = ecam452_ns.enum("TextType", is_class=True)

# Config key -> (C++ type, max length, icon). Type the value and press Enter to
# apply; the field clears its state on boot.
TYPES = {
    "machine_pin": (TextType.PIN, 4, "mdi:lock"),
    "beanadapt_rename": (TextType.BEANADAPT_RENAME, 10, "mdi:rename-box"),
    "beanadapt_create": (TextType.BEANADAPT_CREATE, 10, "mdi:plus-box"),
    "user_create": (TextType.USER_CREATE, 10, "mdi:account-plus"),
}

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
    for key, (type_, max_len, _) in TYPES.items():
        if conf := config.get(key):
            var = cg.new_Pvariable(conf[CONF_ID])
            await text.register_text(var, conf, max_length=max_len)
            await cg.register_component(var, conf)
            await cg.register_parented(var, config[CONF_ECAM452_ID])
            cg.add(var.set_type(type_))
