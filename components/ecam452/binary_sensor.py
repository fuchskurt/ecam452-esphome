import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor
from esphome.const import DEVICE_CLASS_PROBLEM, DEVICE_CLASS_RUNNING

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA

# Config key -> schema; the key also names the hub setter (set_<key>_binary_sensor).
# grounds_full, tank_missing, water_empty and milk_clean are also summarised by the
# "warnings" text sensor.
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
    "grounds_alert": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:delete-alert",
    ),
    "milk_clean": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:spray-bottle",
    ),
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
