import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor
from esphome.const import (
    DEVICE_CLASS_DURATION,
    DEVICE_CLASS_WATER,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_HOUR,
    UNIT_LITRE,
    UNIT_PERCENT,
)

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA

UNIT_MILLILITRE = "mL"


def _percent(icon, **kwargs):
    return sensor.sensor_schema(
        unit_of_measurement=UNIT_PERCENT,
        accuracy_decimals=0,
        state_class=STATE_CLASS_MEASUREMENT,
        icon=icon,
        **kwargs,
    )


def _counter(icon, accuracy_decimals=0, **kwargs):
    return sensor.sensor_schema(
        accuracy_decimals=accuracy_decimals,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon=icon,
        **kwargs,
    )


# Config key -> schema; the key also names the hub setter (set_<key>_sensor).
TYPES = {
    "brew_progress": _percent("mdi:coffee-maker"),
    "descale_level": _percent("mdi:water-boiler-alert"),
    "filter_level": _percent("mdi:filter-check"),
    "grounds_level": _percent("mdi:delete-variant"),
    "grounds_bin_level": _percent(
        "mdi:delete-variant", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
    ),
    "filter_replacements": _counter("mdi:filter-plus"),
    "total_water": _counter(
        "mdi:water",
        accuracy_decimals=1,
        unit_of_measurement=UNIT_LITRE,
        device_class=DEVICE_CLASS_WATER,
    ),
    "on_time": _counter(
        "mdi:timer",
        accuracy_decimals=1,
        unit_of_measurement=UNIT_HOUR,
        device_class=DEVICE_CLASS_DURATION,
    ),
    "pump_operations": _counter("mdi:pump"),
    "total_coffee": _counter("mdi:coffee"),
    "total_espresso": _counter("mdi:coffee-outline"),
    "total_latte": _counter("mdi:coffee"),
    "total_cappuccino": _counter("mdi:coffee"),
    "total_hot_water": _counter("mdi:water-boiler"),
    "total_tea": _counter("mdi:tea"),
    "descale_cycles": _counter("mdi:water-boiler-alert"),
    "drinks_since_descale": _counter("mdi:counter"),
    "beverage_water": _counter("mdi:cup-water", unit_of_measurement=UNIT_MILLILITRE),
    "b2c_coffee_water": _counter("mdi:coffee", unit_of_measurement=UNIT_MILLILITRE),
    # Raw value, the unit is unconfirmed.
    "milk_frothing_time": _counter("mdi:cup"),
    # Recommended grinder dial from the BeanAdapt wizard.
    "bean_dial": sensor.sensor_schema(
        accuracy_decimals=0,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon="mdi:cog",
    ),
}

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {cv.Optional(key): schema for key, schema in TYPES.items()}
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key in TYPES:
        if conf := config.get(key):
            sens = await sensor.new_sensor(conf)
            cg.add(getattr(hub, f"set_{key}_sensor")(sens))
