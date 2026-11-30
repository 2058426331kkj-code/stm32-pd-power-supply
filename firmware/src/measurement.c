#include "measurement.h"
#include "calibration.h"

static uint16_t voltage(uint16_t raw, uint32_t vdda)
{
    uint64_t n = (uint64_t)raw * vdda * (VOLTAGE_TOP_OHM + VOLTAGE_BOTTOM_OHM);
    n = n * VOLTAGE_CORRECTION_PPM / ((uint64_t)4095u * VOLTAGE_BOTTOM_OHM * 1000000u);
    return (uint16_t)(n > 65535u ? 65535u : n);
}
static uint16_t current(uint16_t raw, uint32_t vdda)
{
    uint32_t mv = ((uint32_t)raw * vdda + 2047u) / 4095u;
    if (mv <= CURRENT_OFFSET_MV) return 0;
    uint64_t n = (uint64_t)(mv - CURRENT_OFFSET_MV) * 1000u * CURRENT_CORRECTION_PPM;
    n /= (uint64_t)CURRENT_AMPLIFIER_GAIN * CURRENT_SHUNT_MILLIOHM * 1000000u;
    return (uint16_t)(n > 65535u ? 65535u : n);
}
power_measurement_t measurement_convert(const measurement_raw_t *raw, uint16_t factory_vref)
{
    power_measurement_t m = {0};
    m.timestamp_ms = raw->timestamp_ms;
    if (raw->hardware_fault || raw->vref == 0u || raw->vref > 4095u ||
        factory_vref < 1000u || factory_vref > 2000u ||
        raw->peak_current >= 4090u || raw->peak_voltage >= 4090u ||
        raw->current > raw->peak_current || raw->voltage > raw->peak_voltage) return m;
    /* STM32F070 VREFINT_CAL is measured at VDDA=3.3V. */
    uint32_t vdda = ((uint32_t)3300u * factory_vref + raw->vref / 2u) / raw->vref;
    if (vdda < 2700u || vdda > 3600u) return m;
    m.voltage_mv = voltage(raw->voltage, vdda);
    m.current_ma = current(raw->current, vdda);
    m.peak_voltage_mv = voltage(raw->peak_voltage, vdda);
    m.peak_current_ma = current(raw->peak_current, vdda);
    m.valid = true;
    return m;
}
