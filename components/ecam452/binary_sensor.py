import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor
from esphome.const import (
    DEVICE_CLASS_PROBLEM,
    DEVICE_CLASS_RUNNING,
    ENTITY_CATEGORY_DIAGNOSTIC,
)

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA


def _problem(icon):
    return binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM, icon=icon
    )


def _load(icon):
    return binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_RUNNING,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon=icon,
    )


# Config key -> schema; the key also names the hub setter (set_<key>_binary_sensor).
# The "warnings" text sensor has all alarms in words.
TYPES = {
    "brewing": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_RUNNING,
    ),
    "ready": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_RUNNING,
    ),
    "grounds_full": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:trash-can",
    ),
    "tank_missing": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:water-off",
    ),
    "water_empty": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:water-remove",
    ),
    "water_above_mark": binary_sensor.binary_sensor_schema(
        icon="mdi:water-check",
    ),
    "container_missing": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:delete-alert",
    ),
    "milk_clean": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:spray-bottle",
    ),
    "descale_due": _problem("mdi:water-boiler-alert"),
    "filter_due": _problem("mdi:filter-remove"),
    # A drink waits for beans or ground coffee.
    "beans_empty": _problem("mdi:seed-off"),
    # Calculated, less than 50 g left.
    "beans_low": _problem("mdi:seed-outline"),
    "fault": _problem("mdi:alert"),
    # A program stands still until the user does what "waiting_for" says.
    "waiting": binary_sensor.binary_sensor_schema(icon="mdi:account-clock"),
    # Permission in the settings at the display, without which nothing starts from here.
    "remote_control": binary_sensor.binary_sensor_schema(
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC, icon="mdi:remote"
    ),
    # 60 pictures per second. Only the display can change it.
    "quick_display": binary_sensor.binary_sensor_schema(
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC, icon="mdi:monitor-shimmer"
    ),
    # Loads that are on
    "heater": _load("mdi:fire"),
    "pump": _load("mdi:pump"),
    "grinder": _load("mdi:grain"),
    "brew_unit_motor": _load("mdi:arrow-up-down"),
    "boiler_valve": _load("mdi:valve"),
    "outlet_valve": _load("mdi:valve"),
}

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {cv.Optional(key): schema for key, schema in TYPES.items()}
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key in TYPES:
        if conf := config.get(key):
            sens = await binary_sensor.new_binary_sensor(conf)
            cg.add(getattr(hub, f"set_{key}_binary_sensor")(sens))
