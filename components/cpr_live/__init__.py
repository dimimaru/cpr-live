import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import esp32, socket
from esphome.const import CONF_ID
DEPENDENCIES = ["esp32", "network"]
AUTO_LOAD = ["json"]
ns = cg.esphome_ns.namespace("cpr_live")
CPRLive = ns.class_("CPRLive", cg.Component)
CONFIG_SCHEMA = cv.All(cv.Schema({
    cv.GenerateID(): cv.declare_id(CPRLive),
    cv.Required("url"): cv.string,
    cv.Required("key"): cv.string,
    cv.Required("room"): cv.string,
}).extend(cv.COMPONENT_SCHEMA), socket.consume_sockets(1, "cpr_live", socket.SocketType.TCP))
async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_url(config["url"]))
    cg.add(var.set_key(config["key"]))
    cg.add(var.set_room(config["room"]))
    esp32.add_idf_component(name="espressif/esp_websocket_client", ref="1.5.0")
    esp32.include_builtin_idf_component("esp-tls")
    esp32.add_idf_sdkconfig_option("CONFIG_MBEDTLS_CERTIFICATE_BUNDLE", True)
