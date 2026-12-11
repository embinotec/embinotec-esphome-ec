import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor, esp32, sensor
from esphome.const import (
    CONF_ID,
    CONF_UPDATE_INTERVAL,
    DEVICE_CLASS_MOTION,
    STATE_CLASS_MEASUREMENT,
)

CODEOWNERS = []
DEPENDENCIES = ["wifi"]
AUTO_LOAD = ["binary_sensor", "sensor"]

wifi_csi_ns = cg.esphome_ns.namespace("wifi_csi")
WifiCsiComponent = wifi_csi_ns.class_("WifiCsiComponent", cg.Component)

CONF_MOTION = "motion"
CONF_SCORE = "score"
CONF_WINDOW_SIZE = "window_size"
CONF_THRESHOLD_ON = "threshold_on"
CONF_THRESHOLD_OFF = "threshold_off"
CONF_OFF_DELAY = "off_delay"
CONF_PING_INTERVAL = "ping_interval"
CONF_PING_TARGET = "ping_target"


def _validate(config):
    if config[CONF_THRESHOLD_OFF] > config[CONF_THRESHOLD_ON]:
        raise cv.Invalid(
            f"{CONF_THRESHOLD_OFF} darf nicht größer sein als {CONF_THRESHOLD_ON}"
        )
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(WifiCsiComponent),
            cv.Optional(CONF_MOTION): binary_sensor.binary_sensor_schema(
                device_class=DEVICE_CLASS_MOTION
            ),
            cv.Optional(CONF_SCORE): sensor.sensor_schema(
                icon="mdi:wifi-marker",
                accuracy_decimals=2,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            # Anzahl Pakete im gleitenden Fenster
            cv.Optional(CONF_WINDOW_SIZE, default=100): cv.int_range(min=20, max=500),
            cv.Optional(
                CONF_UPDATE_INTERVAL, default="1s"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_THRESHOLD_ON, default=2.0): cv.positive_float,
            cv.Optional(CONF_THRESHOLD_OFF, default=1.2): cv.positive_float,
            # Haltezeit, bevor "keine Bewegung" gemeldet wird
            cv.Optional(
                CONF_OFF_DELAY, default="30s"
            ): cv.positive_time_period_milliseconds,
            # Abstand der Pings zum Router (erzeugt die Pakete, aus denen CSI entsteht)
            cv.Optional(
                CONF_PING_INTERVAL, default="30ms"
            ): cv.positive_time_period_milliseconds,
            # Standard: Gateway aus der DHCP-Konfiguration
            cv.Optional(CONF_PING_TARGET): cv.ipv4address,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _validate,
    cv.only_on_esp32,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    esp32.add_idf_sdkconfig_option("CONFIG_ESP_WIFI_CSI_ENABLED", True)

    if CONF_MOTION in config:
        b = await binary_sensor.new_binary_sensor(config[CONF_MOTION])
        cg.add(var.set_motion_sensor(b))
    if CONF_SCORE in config:
        s = await sensor.new_sensor(config[CONF_SCORE])
        cg.add(var.set_score_sensor(s))

    cg.add(var.set_window_size(config[CONF_WINDOW_SIZE]))
    cg.add(var.set_update_interval_ms(config[CONF_UPDATE_INTERVAL].total_milliseconds))
    cg.add(var.set_threshold_on(config[CONF_THRESHOLD_ON]))
    cg.add(var.set_threshold_off(config[CONF_THRESHOLD_OFF]))
    cg.add(var.set_off_delay_ms(config[CONF_OFF_DELAY].total_milliseconds))
    cg.add(var.set_ping_interval_ms(config[CONF_PING_INTERVAL].total_milliseconds))
    if CONF_PING_TARGET in config:
        cg.add(var.set_ping_target(str(config[CONF_PING_TARGET])))
