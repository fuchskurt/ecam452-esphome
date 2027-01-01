import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_ECAM452_ID, DRINKS, ECAM452_BASE_SCHEMA, SIZES, ecam452_ns

ECAM452Select = ecam452_ns.class_("ECAM452Select", select.Select)
SelectType = ecam452_ns.enum("SelectType", is_class=True)

# Config key -> (C++ type, options, icon). The key also names the hub setter (set_<key>_select). The index of an
# option is its value in the power board.
TYPES = {
    "temperature": (
        SelectType.TEMPERATURE,
        ["Low", "Medium", "High"],
        "mdi:thermometer",
    ),
    "auto_off": (
        SelectType.AUTO_OFF,
        ["15 min", "30 min", "1 hour", "3 hours"],
        "mdi:timer-off",
    ),
    "water_hardness": (
        SelectType.WATER_HARDNESS,
        ["Level 1 (soft)", "Level 2", "Level 3", "Level 4 (hard)"],
        "mdi:water-opacity",
    ),
    "profile": (
        SelectType.PROFILE,
        ["Profile 1", "Profile 2", "Profile 3", "Profile 4"],
        "mdi:account",
    ),
    "beanadapt": (
        SelectType.BEANADAPT,
        ["0: Standard", "1: Profile 1", "2: Profile 2", "3: Profile 3", "4: Profile 4"],
        "mdi:coffee-maker",
    ),
    "bean_temperature": (
        SelectType.BEAN_TEMPERATURE,
        ["As in the settings", "Low", "Medium", "High"],
        "mdi:thermometer",
    ),
    "bean_strength": (
        SelectType.BEAN_STRENGTH,
        ["As in the recipe", "Stronger", "Weaker"],
        "mdi:coffee",
    ),
    "bean_roast": (
        SelectType.BEAN_ROAST,
        ["Unknown", "Light", "Medium", "Dark"],
        "mdi:fire",
    ),
    "language": (
        SelectType.LANGUAGE,
        ["German", "English"],
        "mdi:translate",
    ),
    "dark_after": (
        SelectType.DARK_AFTER,
        ["30 s", "1 min", "5 min", "30 min"],
        "mdi:monitor-off",
    ),
    "standby_brightness": (
        SelectType.STANDBY_BRIGHTNESS,
        ["As by day", "10 %", "15 %", "20 %", "30 %", "40 %", "60 %", "80 %"],
        "mdi:brightness-4",
    ),
    "recipe_drink": (
        SelectType.RECIPE_DRINK,
        [name for _, name in DRINKS],
        "mdi:coffee-outline",
    ),
    "recipe_size": (SelectType.RECIPE_SIZE, list(SIZES), "mdi:cup"),
    "recipe_intensity": (
        SelectType.RECIPE_INTENSITY,
        [
            "No Beans",
            "Extra Light",
            "Light",
            "Medium",
            "Strong",
            "Extra Strong",
            "Double",
        ],
        "mdi:coffee",
    ),
    "recipe_tea": (
        SelectType.RECIPE_TEA,
        [
            "None",
            "Green, 78 °C",
            "White, 86 °C",
            "Oolong, 91 °C",
            "Black, 96 °C",
            "Fruit, 96 °C",
            "Herbs, 96 °C",
            "Rooibos, 96 °C",
            "Mint, 96 °C",
        ],
        "mdi:tea",
    ),
}

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {
        cv.Optional(key): select.select_schema(
            ECAM452Select,
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon=icon,
        )
        for key, (_, _, icon) in TYPES.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key, (type_, options, _) in TYPES.items():
        if conf := config.get(key):
            var = await select.new_select(conf, options=options)
            await cg.register_parented(var, config[CONF_ECAM452_ID])
            cg.add(var.set_type(type_))
            cg.add(getattr(hub, f"set_{key}_select")(var))
