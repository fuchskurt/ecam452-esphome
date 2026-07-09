import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA, ecam452_ns

ECAM452Select = ecam452_ns.class_("ECAM452Select", select.Select, cg.Component)
SelectType = ecam452_ns.enum("SelectType", is_class=True)

# Config key -> (C++ type, options, initial option, icon). The key also names the
# hub setter (set_<key>_select). The profile / beanadapt option lists are
# placeholders: they are replaced at runtime with the names read from the machine
# (selection is by position).
TYPES = {
    "temperature": (
        SelectType.TEMPERATURE,
        ["Low", "Medium", "High"],
        None,
        "mdi:thermometer",
    ),
    "auto_off": (
        SelectType.AUTO_OFF,
        ["15 min", "30 min", "1 hour", "3 hours"],
        None,
        "mdi:timer-off",
    ),
    "water_hardness": (
        SelectType.WATER_HARDNESS,
        ["Level 1 (soft)", "Level 2", "Level 3", "Level 4 (hard)"],
        None,
        "mdi:water-opacity",
    ),
    "profile": (
        SelectType.PROFILE,
        ["Profile 1", "Profile 2", "Profile 3", "Profile 4"],
        None,
        "mdi:account",
    ),
    "beanadapt": (
        SelectType.BEANADAPT,
        [
            "0: Standard",
            "1: Profile 1",
            "2: Profile 2",
            "3: Profile 3",
            "4: Profile 4",
            "5: Profile 5",
            "6: Profile 6",
        ],
        None,
        "mdi:coffee-maker",
    ),
    # Order must match RECIPE_IDS in ecam452.cpp.
    "recipe_drink": (
        SelectType.RECIPE_DRINK,
        [
            "Espresso",
            "Coffee",
            "Long Coffee",
            "2x Espresso",
            "Americano",
            "Cappuccino",
            "Latte Macchiato",
            "Hot Water",
            "Tea",
        ],
        "Espresso",
        "mdi:coffee-outline",
    ),
    "recipe_intensity": (
        SelectType.RECIPE_INTENSITY,
        ["Extra Light", "Light", "Medium", "Strong", "Extra Strong"],
        "Medium",
        "mdi:coffee",
    ),
    # BeanAdapt wizard inputs used by "BeanAdapt: Create New".
    "bean_roast": (
        SelectType.BEAN_ROAST,
        ["Light", "Medium", "Dark"],
        "Medium",
        "mdi:fire",
    ),
    "bean_taste": (
        SelectType.BEAN_TASTE,
        ["Balanced", "Too Watery", "Too Strong"],
        "Balanced",
        "mdi:cup",
    ),
}

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {
        cv.Optional(key): select.select_schema(
            ECAM452Select,
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon=icon,
        ).extend(cv.COMPONENT_SCHEMA)
        for key, (_, _, _, icon) in TYPES.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key, (type_, options, initial, _) in TYPES.items():
        if conf := config.get(key):
            var = await select.new_select(conf, options=options)
            await cg.register_component(var, conf)
            await cg.register_parented(var, config[CONF_ECAM452_ID])
            cg.add(var.set_type(type_))
            if initial is not None:
                cg.add(var.set_initial_option(initial))
            cg.add(getattr(hub, f"set_{key}_select")(var))
