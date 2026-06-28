import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import uart
from esphome.const import CONF_ID

CODEOWNERS = ["@shadowzzp"]
DEPENDENCIES = ["uart"]

panasonic_erv_ns = cg.esphome_ns.namespace("panasonic_erv")
PanasonicErv = panasonic_erv_ns.class_("PanasonicErv", cg.Component, uart.UARTDevice)

CONF_TX_AT_BOOT = "tx_enable_at_boot"
CONF_CKSUM_BASE = "cksum_base"

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(PanasonicErv),
            cv.Optional(CONF_TX_AT_BOOT, default=False): cv.boolean,
            cv.Optional(CONF_CKSUM_BASE, default=0xC0BA): cv.hex_uint16_t,
        }
    )
    .extend(uart.UART_DEVICE_SCHEMA)
    .extend(cv.COMPONENT_SCHEMA)
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_tx_enable(config[CONF_TX_AT_BOOT]))
    cg.add(var.set_cksum_base(config[CONF_CKSUM_BASE]))
