import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor
from esphome.const import (
    DEVICE_CLASS_DURATION,
    DEVICE_CLASS_ENERGY,
    DEVICE_CLASS_FREQUENCY,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_VOLTAGE,
    DEVICE_CLASS_VOLUME_STORAGE,
    DEVICE_CLASS_WATER,
    DEVICE_CLASS_WEIGHT,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_CELSIUS,
    UNIT_HERTZ,
    UNIT_HOUR,
    UNIT_KILOGRAM,
    UNIT_KILOWATT_HOURS,
    UNIT_LITRE,
    UNIT_MINUTE,
    UNIT_PERCENT,
    UNIT_SECOND,
    UNIT_VOLT,
    UNIT_WATT,
)

from . import CONF_ECAM452_ID, ECAM452_BASE_SCHEMA

UNIT_GRAM = "g"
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


def _measured(icon, accuracy_decimals=0, **kwargs):
    return sensor.sensor_schema(
        accuracy_decimals=accuracy_decimals,
        state_class=STATE_CLASS_MEASUREMENT,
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
    # Cups with the first user profile.
    "cups_user_1": _counter("mdi:account"),
    # Coffees without milk of every kind, espresso and coffee included.
    "total_black_coffee": _counter("mdi:coffee"),
    "total_coffee": _counter("mdi:coffee"),
    "total_espresso": _counter("mdi:coffee-outline"),
    "total_latte": _counter("mdi:coffee"),
    "total_cappuccino": _counter("mdi:coffee"),
    "total_hot_water": _counter("mdi:water-boiler"),
    "total_tea": _counter("mdi:tea"),
    "descale_cycles": _counter("mdi:water-boiler-alert"),
    # Drinks since the descaling became due.
    "drinks_overdue": _counter("mdi:counter"),
    "milk_cleanings": _counter("mdi:spray-bottle"),
    # Every drink, hot water and milk included.
    "total_drinks": _counter("mdi:cup"),
    "total_milk_drinks": _counter("mdi:coffee"),
    "total_long_coffee": _counter("mdi:coffee"),
    "total_doppio": _counter("mdi:coffee-outline"),
    "total_americano": _counter("mdi:coffee"),
    "total_caffelatte": _counter("mdi:coffee"),
    "total_flat_white": _counter("mdi:coffee"),
    "total_espresso_macchiato": _counter("mdi:coffee-outline"),
    "total_hot_milk": _counter("mdi:cup"),
    "total_cappuccino_doppio": _counter("mdi:coffee"),
    "total_iced": _counter("mdi:snowflake"),
    "total_cold_brew": _counter("mdi:snowflake"),
    "total_to_go": _counter("mdi:cup-outline"),
    "cups_other_users": _counter("mdi:account-multiple"),
    # Of the boiler, usable in the energy dashboard.
    "total_energy": _counter(
        "mdi:lightning-bolt",
        accuracy_decimals=3,
        unit_of_measurement=UNIT_KILOWATT_HOURS,
        device_class=DEVICE_CLASS_ENERGY,
    ),
    # From the thickness of the pucks.
    "total_beans": _counter(
        "mdi:seed",
        accuracy_decimals=2,
        unit_of_measurement=UNIT_KILOGRAM,
        device_class=DEVICE_CLASS_WEIGHT,
    ),
    "operating_time": _counter(
        "mdi:timer",
        accuracy_decimals=1,
        unit_of_measurement=UNIT_HOUR,
        device_class=DEVICE_CLASS_DURATION,
    ),
    "switch_ons": _counter("mdi:power"),
    # Part of total_water.
    "rinse_water": _counter(
        "mdi:water-sync",
        accuracy_decimals=1,
        unit_of_measurement=UNIT_LITRE,
        device_class=DEVICE_CLASS_WATER,
    ),
    "rinses": _counter("mdi:water-sync"),
    "brew_unit_cleanings": _counter("mdi:spray-bottle"),
    # Falls to 0 with the cleaning program of the brew unit.
    "brews_since_cleaning": _measured("mdi:counter"),
    # Calculated from the coffee that was ground since the refill.
    "beans_left": sensor.sensor_schema(
        unit_of_measurement=UNIT_GRAM,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_WEIGHT,
        state_class=STATE_CLASS_MEASUREMENT,
        icon="mdi:seed",
    ),
    "black_coffee_water": _counter(
        "mdi:cup-water", unit_of_measurement=UNIT_MILLILITRE
    ),
    "milk_coffee_water": _counter("mdi:coffee", unit_of_measurement=UNIT_MILLILITRE),
    # Water that was turned into steam for milk.
    "steam_water": _counter("mdi:kettle-steam", unit_of_measurement=UNIT_MILLILITRE),
    # What the state of the machine tells
    "boiler_temperature": _measured(
        "mdi:thermometer",
        unit_of_measurement=UNIT_CELSIUS,
        device_class=DEVICE_CLASS_TEMPERATURE,
    ),
    # 0 while the boiler is off.
    "boiler_target": _measured(
        "mdi:thermometer-check",
        unit_of_measurement=UNIT_CELSIUS,
        device_class=DEVICE_CLASS_TEMPERATURE,
    ),
    "heater_level": _measured("mdi:fire", unit_of_measurement=UNIT_PERCENT),
    # Calculated from level and mains voltage.
    "heater_power": _measured(
        "mdi:flash", unit_of_measurement=UNIT_WATT, device_class=DEVICE_CLASS_POWER
    ),
    "mains_voltage": _measured(
        "mdi:sine-wave",
        unit_of_measurement=UNIT_VOLT,
        device_class=DEVICE_CLASS_VOLTAGE,
    ),
    "mains_frequency": _measured(
        "mdi:sine-wave",
        unit_of_measurement=UNIT_HERTZ,
        device_class=DEVICE_CLASS_FREQUENCY,
    ),
    # Encoder edges above home.
    "brew_unit_position": _measured("mdi:arrow-up-down"),
    # Only known while the boiler heats the water.
    "water_flow": _measured(
        "mdi:waves-arrow-right", accuracy_decimals=1, unit_of_measurement="mL/s"
    ),
    "dispensed_water": _measured("mdi:cup-water", unit_of_measurement=UNIT_MILLILITRE),
    # Above the low mark.
    "water_left": _measured(
        "mdi:water",
        unit_of_measurement=UNIT_MILLILITRE,
        device_class=DEVICE_CLASS_VOLUME_STORAGE,
    ),
    # Ground coffee in encoder edges.
    "puck_thickness": _measured("mdi:coffee-maker"),
    "puck_thickness_wanted": _measured("mdi:coffee-maker-outline"),
    # From the thickness of the puck.
    "last_dose": _measured(
        "mdi:scale",
        accuracy_decimals=1,
        unit_of_measurement=UNIT_GRAM,
        device_class=DEVICE_CLASS_WEIGHT,
    ),
    "last_extraction_time": _measured(
        "mdi:timer-outline",
        accuracy_decimals=1,
        unit_of_measurement=UNIT_SECOND,
        device_class=DEVICE_CLASS_DURATION,
    ),
    # Test espresso of the active beans that the user has liked, 0 without one.
    "good_cup_time": _measured(
        "mdi:timer-star-outline",
        accuracy_decimals=1,
        unit_of_measurement=UNIT_SECOND,
        device_class=DEVICE_CLASS_DURATION,
    ),
    "good_cup_thickness": _measured("mdi:coffee-maker-check-outline"),
    # Amounts of the running or last drink.
    "drink_coffee": _measured("mdi:coffee", unit_of_measurement=UNIT_MILLILITRE),
    "drink_milk": _measured(
        "mdi:cup", accuracy_decimals=1, unit_of_measurement=UNIT_SECOND
    ),
    "drink_water": _measured("mdi:cup-water", unit_of_measurement=UNIT_MILLILITRE),
    # Errors of both connections of the power board since its start.
    "damaged_display": _counter("mdi:lan-disconnect"),
    "damaged_module": _counter("mdi:lan-disconnect"),
    "until_off": _measured(
        "mdi:timer-off",
        unit_of_measurement=UNIT_MINUTE,
        device_class=DEVICE_CLASS_DURATION,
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
