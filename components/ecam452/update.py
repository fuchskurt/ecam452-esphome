"""Updates of the machine from a release: power board, display board and pictures."""

import esphome.codegen as cg
from esphome.components import http_request, update
import esphome.config_validation as cv
from esphome.const import CONF_FILE, CONF_ID, CONF_URL

from . import CONF_ECAM452_ID, ECAM452, ecam452_ns

DEPENDENCIES = ["ecam452", "http_request"]
AUTO_LOAD = ["json", "sha256"]

CONF_BOARD = "board"
DEFAULT_URL = "https://fuchskurt.github.io/OpenHAF/coffee/ecam452/firmware.json"

MachineUpdate = ecam452_ns.class_("MachineUpdate", update.UpdateEntity, cg.Component)

CONFIG_SCHEMA = (
    update.update_schema(MachineUpdate, device_class="firmware")
    .extend(
        {
            cv.GenerateID(CONF_ECAM452_ID): cv.use_id(ECAM452),
            cv.GenerateID(http_request.CONF_HTTP_REQUEST_ID): cv.use_id(
                http_request.HttpRequestComponent
            ),
            cv.Optional(CONF_URL, default=DEFAULT_URL): http_request.validate_url,
            cv.Optional(CONF_BOARD): cv.invalid(
                "'board' was removed: one entity updates the power board, the display and "
                "the pictures. Keep a single 'platform: ecam452' under 'update:' without 'board'"
            ),
            cv.Optional(CONF_FILE): cv.invalid(
                "'file' was removed: the ESP32 downloads the firmware. Delete the line, or "
                "set 'url' to the address of your own firmware.json"
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_ECAM452_ID])
    var = cg.new_Pvariable(config[CONF_ID], parent)
    await update.register_update(var, config)
    await cg.register_component(var, config)
    cg.add_define("USE_ECAM452_UPDATE")
    request = await cg.get_variable(config[http_request.CONF_HTTP_REQUEST_ID])
    cg.add(var.set_request(request))
    cg.add(var.set_url(config[CONF_URL]))
