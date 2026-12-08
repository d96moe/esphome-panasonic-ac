from esphome.const import (
    CONF_ID,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_HUMIDITY,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    UNIT_CELSIUS,
    UNIT_WATT,
    UNIT_PERCENT,
)
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import uart, climate, sensor, select, switch, text_sensor, binary_sensor

AUTO_LOAD = ["switch", "sensor", "select", "text_sensor", "binary_sensor"]
DEPENDENCIES = ["uart"]

panasonic_ac_ns = cg.esphome_ns.namespace("panasonic_ac")
PanasonicAC = panasonic_ac_ns.class_(
    "PanasonicAC", cg.Component, uart.UARTDevice, climate.Climate
)
panasonic_ac_cnt_ns = panasonic_ac_ns.namespace("CNT")
PanasonicACCNT = panasonic_ac_cnt_ns.class_("PanasonicACCNT", PanasonicAC)
panasonic_ac_wlan_ns = panasonic_ac_ns.namespace("WLAN")
PanasonicACWLAN = panasonic_ac_wlan_ns.class_("PanasonicACWLAN", PanasonicAC)

PanasonicACSwitch = panasonic_ac_ns.class_(
    "PanasonicACSwitch", switch.Switch, cg.Component
)
PanasonicACSelect = panasonic_ac_ns.class_(
    "PanasonicACSelect", select.Select, cg.Component
)


CONF_HORIZONTAL_SWING_SELECT = "horizontal_swing_select"
CONF_VERTICAL_SWING_SELECT = "vertical_swing_select"
CONF_OUTSIDE_TEMPERATURE = "outside_temperature"
CONF_OUTSIDE_TEMPERATURE_OFFSET = "outside_temperature_offset"
CONF_CURRENT_TEMPERATURE_SENSOR = "current_temperature_sensor"
CONF_CURRENT_TEMPERATURE_OFFSET = "current_temperature_offset"
CONF_NANOEX_SWITCH = "nanoex_switch"
CONF_ECO_SWITCH = "eco_switch"
CONF_ECONAVI_SWITCH = "econavi_switch"
CONF_MILD_DRY_SWITCH = "mild_dry_switch"
CONF_CURRENT_POWER_CONSUMPTION = "current_power_consumption"
CONF_ERROR_CODE = "error_code"
CONF_ERROR_DESCRIPTION = "error_description"
CONF_DEFROST_SENSOR = "defrost_sensor"
CONF_ANOMALY_SENSOR = "anomaly_sensor"
CONF_HUMIDITY_SENSOR = "humidity_sensor"
CONF_COIL_TEMPERATURE_SENSOR = "coil_temperature_sensor"
CONF_HEAT_8_15_PRESET = "heat_8_15_preset"
CONF_KEY_0x88 = "key_0x88"
CONF_WLAN = "wlan"
CONF_CNT = "cnt"

HORIZONTAL_SWING_OPTIONS = ["auto", "left", "left_center", "center", "right_center", "right"]

VERTICAL_SWING_OPTIONS = ["swing", "auto", "up", "up_center", "center", "down_center", "down"]

SWITCH_SCHEMA = switch._SWITCH_SCHEMA.extend(cv.COMPONENT_SCHEMA).extend(
    {cv.GenerateID(): cv.declare_id(PanasonicACSwitch)}
)
SELECT_SCHEMA = select._SELECT_SCHEMA.extend(
    {cv.GenerateID(CONF_ID): cv.declare_id(PanasonicACSelect)}
)

PANASONIC_COMMON_SCHEMA = {
    cv.Optional(CONF_HORIZONTAL_SWING_SELECT): SELECT_SCHEMA,
    cv.Optional(CONF_VERTICAL_SWING_SELECT): SELECT_SCHEMA,
    cv.Optional(CONF_OUTSIDE_TEMPERATURE): sensor.sensor_schema(
        unit_of_measurement=UNIT_CELSIUS,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_TEMPERATURE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    cv.Optional(CONF_DEFROST_SENSOR): binary_sensor.binary_sensor_schema(
        device_class="cold",
    ),
    cv.Optional(CONF_NANOEX_SWITCH): SWITCH_SCHEMA,
    cv.Optional(CONF_OUTSIDE_TEMPERATURE_OFFSET): cv.int_range(min=-15, max=15),
    cv.Optional(CONF_CURRENT_TEMPERATURE_OFFSET): cv.int_range(min=-15, max=15),
    # Only known to be readable on the WLAN protocol (DNSK-P11) - opt-in, not
    # exposed by default, so CNT setups aren't affected. error_description is
    # nested since it's meaningless without error_code enabled too.
    cv.Optional(CONF_ERROR_CODE): text_sensor.text_sensor_schema(
        icon="mdi:alert-circle-outline",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ).extend(
        {
            cv.Optional(CONF_ERROR_DESCRIPTION): text_sensor.text_sensor_schema(
                icon="mdi:alert-circle-outline",
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
        }
    ),
    cv.Optional(CONF_HEAT_8_15_PRESET, default=False): cv.boolean,
}

PANASONIC_CNT_SCHEMA = {
    cv.Optional(CONF_ANOMALY_SENSOR): text_sensor.text_sensor_schema(
        icon="mdi:alert-decagram-outline",
    ),
    cv.Optional(CONF_HUMIDITY_SENSOR): sensor.sensor_schema(
        unit_of_measurement=UNIT_PERCENT,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_HUMIDITY,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    cv.Optional(CONF_COIL_TEMPERATURE_SENSOR): sensor.sensor_schema(
        unit_of_measurement=UNIT_CELSIUS,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_TEMPERATURE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    cv.Optional(CONF_ECO_SWITCH): SWITCH_SCHEMA,
    cv.Optional(CONF_ECONAVI_SWITCH): SWITCH_SCHEMA,
    cv.Optional(CONF_MILD_DRY_SWITCH): SWITCH_SCHEMA,
    cv.Optional(CONF_CURRENT_TEMPERATURE_SENSOR): cv.use_id(sensor.Sensor),
    cv.Optional(CONF_CURRENT_POWER_CONSUMPTION): sensor.sensor_schema(
        unit_of_measurement=UNIT_WATT,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_POWER,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
}

SCHEMA = climate._CLIMATE_SCHEMA.extend(PANASONIC_COMMON_SCHEMA).extend(
    uart.UART_DEVICE_SCHEMA
)

CONFIG_SCHEMA = cv.typed_schema(
    {
        CONF_WLAN: SCHEMA.extend(
            {
                cv.GenerateID(): cv.declare_id(PanasonicACWLAN),
                # Opt-in: also poll undocumented key 0x88 and publish its raw value as hex.
                cv.Optional(CONF_KEY_0x88): text_sensor.text_sensor_schema(
                    icon="mdi:bit-array",
                    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
                ),
            }
        ),
        CONF_CNT: SCHEMA.extend(PANASONIC_CNT_SCHEMA).extend(
            {
                cv.GenerateID(): cv.declare_id(PanasonicACCNT),
            }
        ),
    }
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await climate.register_climate(var, config)
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    if CONF_HORIZONTAL_SWING_SELECT in config:
        conf = config[CONF_HORIZONTAL_SWING_SELECT]
        swing_select = await select.new_select(conf, options=HORIZONTAL_SWING_OPTIONS)
        await cg.register_component(swing_select, conf)
        cg.add(var.set_horizontal_swing_select(swing_select))

    if CONF_VERTICAL_SWING_SELECT in config:
        conf = config[CONF_VERTICAL_SWING_SELECT]
        swing_select = await select.new_select(conf, options=VERTICAL_SWING_OPTIONS)
        await cg.register_component(swing_select, conf)
        cg.add(var.set_vertical_swing_select(swing_select))

    if CONF_OUTSIDE_TEMPERATURE in config:
        sens = await sensor.new_sensor(config[CONF_OUTSIDE_TEMPERATURE])
        cg.add(var.set_outside_temperature_sensor(sens))

    if CONF_DEFROST_SENSOR in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_DEFROST_SENSOR])
        cg.add(var.set_defrost_sensor(sens))

    if CONF_OUTSIDE_TEMPERATURE_OFFSET in config:
        cg.add(var.set_outside_temperature_offset(config[CONF_OUTSIDE_TEMPERATURE_OFFSET]))

    for s in [CONF_ECO_SWITCH, CONF_NANOEX_SWITCH, CONF_MILD_DRY_SWITCH, CONF_ECONAVI_SWITCH]:
        if s in config:
            conf = config[s]
            a_switch = cg.new_Pvariable(conf[CONF_ID])
            await cg.register_component(a_switch, conf)
            await switch.register_switch(a_switch, conf)
            cg.add(getattr(var, f"set_{s}")(a_switch))

    if CONF_CURRENT_TEMPERATURE_SENSOR in config:
        sens = await cg.get_variable(config[CONF_CURRENT_TEMPERATURE_SENSOR])
        cg.add(var.set_current_temperature_sensor(sens))

    if CONF_CURRENT_TEMPERATURE_OFFSET in config:
        cg.add(var.set_current_temperature_offset(config[CONF_CURRENT_TEMPERATURE_OFFSET]))

    if CONF_CURRENT_POWER_CONSUMPTION in config:
        sens = await sensor.new_sensor(config[CONF_CURRENT_POWER_CONSUMPTION])
        cg.add(var.set_current_power_consumption_sensor(sens))

    if CONF_ERROR_CODE in config:
        conf = config[CONF_ERROR_CODE]
        cg.add(var.set_error_code_enabled(True))
        ts = await text_sensor.new_text_sensor(conf)
        cg.add(var.set_error_code_text_sensor(ts))

        if CONF_ERROR_DESCRIPTION in conf:
            cg.add_define("USE_PANASONIC_ERROR_DESCRIPTION")
            desc_ts = await text_sensor.new_text_sensor(conf[CONF_ERROR_DESCRIPTION])
            cg.add(var.set_error_description_text_sensor(desc_ts))

    cg.add(var.set_heat_8_15_preset_enabled(config[CONF_HEAT_8_15_PRESET]))

    if CONF_KEY_0x88 in config:
        ts = await text_sensor.new_text_sensor(config[CONF_KEY_0x88])
        cg.add(var.set_key_0x88_text_sensor(ts))

    if CONF_ANOMALY_SENSOR in config:
        ts = await text_sensor.new_text_sensor(config[CONF_ANOMALY_SENSOR])
        cg.add(var.set_anomaly_sensor(ts))

    if CONF_HUMIDITY_SENSOR in config:
        sens = await sensor.new_sensor(config[CONF_HUMIDITY_SENSOR])
        cg.add(var.set_humidity_sensor(sens))

    if CONF_COIL_TEMPERATURE_SENSOR in config:
        sens = await sensor.new_sensor(config[CONF_COIL_TEMPERATURE_SENSOR])
        cg.add(var.set_coil_temperature_sensor(sens))
