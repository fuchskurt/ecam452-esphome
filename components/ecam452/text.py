import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA, ecam452_ns

CONF_TILES_ID = "tiles_id"

ECAM452Text = ecam452_ns.class_("ECAM452Text", text.Text, cg.Component)
HomeTiles = ecam452_ns.class_("HomeTiles", cg.Component)
TileText = ecam452_ns.class_("TileText", text.Text)
TextType = ecam452_ns.enum("TextType", is_class=True)

# Config key -> (C++ type, whether the hub shows a name in it, icon). The value is applied on Enter.
TYPES = {
    "profile_name": (TextType.PROFILE_NAME, True, "mdi:account-edit"),
    "beanadapt_name": (TextType.BEANADAPT_RENAME, True, "mdi:rename-box"),
    "beanadapt_create": (TextType.BEANADAPT_CREATE, False, "mdi:plus-box"),
}
# A name has at most 16 bytes, so one with umlauts is shorter.
NAME_LENGTH = 16
# Entities of Home Assistant on the display, such as "light.kitchen". The display has three pages with six tiles each.
TILES = tuple(f"tile_{place}" for place in range(1, 19))
ENTITY_LENGTH = 64


def validate_tiles(config):
    """Check that Home Assistant can tell the states of the tiles."""
    if any(key in config for key in TILES):
        cv.requires_component("api")(config)
    return config


CONFIG_SCHEMA = cv.All(
    ECAM452_BASE_SCHEMA.extend(
        {
            cv.GenerateID(CONF_TILES_ID): cv.declare_id(HomeTiles),
            **{
                cv.Optional(key): text.text_schema(
                    ECAM452Text,
                    entity_category=ENTITY_CATEGORY_CONFIG,
                    icon=icon,
                    mode="TEXT",
                ).extend(cv.COMPONENT_SCHEMA)
                for key, (_, _, icon) in TYPES.items()
            },
            **{
                cv.Optional(key): text.text_schema(
                    TileText,
                    entity_category=ENTITY_CATEGORY_CONFIG,
                    icon="mdi:view-grid-plus",
                    mode="TEXT",
                )
                for key in TILES
            },
        }
    ),
    validate_tiles,
)


async def tiles_to_code(config, hub):
    """Create the tiles that the configuration has."""
    cg.add_define("USE_ECAM452_TILES")
    cg.add_define("USE_API_HOMEASSISTANT_STATES")
    cg.add_define("USE_API_HOMEASSISTANT_SERVICES")
    tiles = cg.new_Pvariable(config[CONF_TILES_ID])
    await cg.register_component(tiles, {})
    cg.add(tiles.set_parent(hub))
    for place, key in enumerate(TILES):
        if conf := config.get(key):
            var = await text.new_text(conf, max_length=ENTITY_LENGTH)
            await cg.register_parented(var, config[CONF_TILES_ID])
            cg.add(var.set_place(place))
            cg.add(tiles.set_text(place, var))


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
    if any(key in config for key in TILES):
        await tiles_to_code(config, hub)
