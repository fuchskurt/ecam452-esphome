"""Updates of the power board and of the display board, whose firmware is stored in the ESP."""

from pathlib import Path
import struct
import zlib

import esphome.codegen as cg
from esphome.components import update
import esphome.config_validation as cv
from esphome.const import CONF_FILE, CONF_RAW_DATA_ID
from esphome.core import CORE, HexInt

from . import CONF_ECAM452_ID, ECAM452, ecam452_ns

DEPENDENCIES = ["ecam452"]

CONF_BOARD = "board"
POWER = "power"
DISPLAY = "display"

# Files for the loaders: a head, and the firmware.
HEAD = struct.Struct("<4s3BxII")
DEFAULT_FILES = {
    POWER: Path(__file__).parent / "firmware.update",
    DISPLAY: Path(__file__).parent / "display.update",
}

FirmwareUpdate = ecam452_ns.class_("FirmwareUpdate", update.UpdateEntity, cg.Component)
DisplayUpdate = ecam452_ns.class_("DisplayUpdate", update.UpdateEntity, cg.Component)


def crc32_mpeg2(data):
    """Get the CRC-32/MPEG-2, which has the highest bit first and no final XOR."""
    table = []
    for byte in range(256):
        crc = byte << 24
        for _ in range(8):
            crc = (crc << 1 ^ (0x04C11DB7 if crc & 0x80000000 else 0)) & 0xFFFFFFFF
        table.append(crc)
    crc = 0xFFFFFFFF
    for byte in data:
        crc = (crc << 8 & 0xFFFFFFFF) ^ table[crc >> 24 ^ byte]
    return crc


# Mark of the file, shortest and longest firmware, unit of its length, and check value.
BOARDS = {
    POWER: (b"ECMU", 8, 124 * 1024 - 8, 8, zlib.crc32),
    DISPLAY: (b"ECDU", 0x400, 96 * 1024 - 16, 16, crc32_mpeg2),
}


def read_file(board, path):
    """Get the version and the content of a file."""
    magic, least, most, unit, checksum = BOARDS[board]
    data = Path(path).read_bytes()
    if len(data) <= HEAD.size:
        raise cv.Invalid(f"{path} is too short")
    mark, major, minor, patch, length, value = HEAD.unpack_from(data)
    firmware = data[HEAD.size :]
    if mark != magic:
        raise cv.Invalid(f"{path} is not a firmware for the loader of the {board} board")
    if length != len(firmware) or not least <= length <= most or length % unit or checksum(firmware) != value:
        raise cv.Invalid(f"{path} is damaged")
    return f"{major}.{minor}.{patch}", data


def find_file(config):
    """Get the file of a configuration, None for a display without one."""
    board = config[CONF_BOARD]
    if CONF_FILE in config:
        return CORE.relative_config_path(config[CONF_FILE])
    path = DEFAULT_FILES[board]
    return None if board == DISPLAY and not path.is_file() else path


def validate_content(config):
    """Check the file while the configuration is read."""
    if path := find_file(config):
        read_file(config[CONF_BOARD], path)
    return config


def schema_of(class_):
    """Get the schema of the entity for a board."""
    return (
        update.update_schema(class_, device_class="firmware")
        .extend(
            {
                cv.GenerateID(CONF_ECAM452_ID): cv.use_id(ECAM452),
                cv.GenerateID(CONF_RAW_DATA_ID): cv.declare_id(cg.uint8),
                cv.Optional(CONF_FILE): cv.file_,
            }
        )
        .extend(cv.COMPONENT_SCHEMA)
    )


CONFIG_SCHEMA = cv.All(
    cv.typed_schema(
        {POWER: schema_of(FirmwareUpdate), DISPLAY: schema_of(DisplayUpdate)},
        key=CONF_BOARD,
        default_type=POWER,
    ),
    validate_content,
)


async def to_code(config):
    var = await update.new_update(config)
    await cg.register_component(var, config)
    cg.add(var.set_parent(await cg.get_variable(config[CONF_ECAM452_ID])))
    if (path := find_file(config)) is None:
        return
    version, data = read_file(config[CONF_BOARD], path)
    array = cg.progmem_array(config[CONF_RAW_DATA_ID], [HexInt(byte) for byte in data])
    cg.add(var.set_file(array, len(data)))
    cg.add(var.set_version(version))
