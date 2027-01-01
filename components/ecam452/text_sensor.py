import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text_sensor
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA

# Config key -> schema; the key also names the hub setter (set_<key>_text_sensor).
TYPES = {
    "machine_state": text_sensor.text_sensor_schema(
        icon="mdi:coffee-maker-check",
    ),
    "accessory": text_sensor.text_sensor_schema(
        icon="mdi:attachment",
    ),
    "water_level": text_sensor.text_sensor_schema(
        icon="mdi:cup-water",
    ),
    "warnings": text_sensor.text_sensor_schema(
        icon="mdi:alert-circle",
    ),
    # What became of the last button press or call, "None" after a minute.
    "last_request": text_sensor.text_sensor_schema(
        icon="mdi:message-reply-text",
    ),
    "brew_phase": text_sensor.text_sensor_schema(
        icon="mdi:progress-clock",
    ),
    "running_drink": text_sensor.text_sensor_schema(
        icon="mdi:coffee",
    ),
    "waiting_for": text_sensor.text_sensor_schema(
        icon="mdi:account-clock",
    ),
    # Which program of the display runs.
    "display_program": text_sensor.text_sensor_schema(
        icon="mdi:monitor-shimmer",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    "favorites": text_sensor.text_sensor_schema(
        icon="mdi:star",
    ),
    "serial": text_sensor.text_sensor_schema(
        icon="mdi:identifier",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    # "Enabled" / "Disabled", following the machine's WLAN-disable request.
    "wifi_state": text_sensor.text_sensor_schema(
        icon="mdi:wifi",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    # The present fault of the power board, else the last one.
    "last_fault": text_sensor.text_sensor_schema(
        icon="mdi:alert-circle-outline",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    "reset_cause": text_sensor.text_sensor_schema(
        icon="mdi:restart",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
}

CONFIG_SCHEMA = ECAM452_BASE_SCHEMA.extend(
    {cv.Optional(key): schema for key, schema in TYPES.items()}
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECAM452_ID])
    for key in TYPES:
        if conf := config.get(key):
            sens = await text_sensor.new_text_sensor(conf)
            cg.add(getattr(hub, f"set_{key}_text_sensor")(sens))
