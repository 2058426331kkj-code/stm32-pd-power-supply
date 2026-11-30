#ifndef MEASUREMENT_H
#define MEASUREMENT_H
#include "power.h"
typedef struct {
    uint16_t current, voltage, vref, peak_current, peak_voltage;
    uint32_t timestamp_ms;
    bool hardware_fault;
} measurement_raw_t;
power_measurement_t measurement_convert(const measurement_raw_t *raw, uint16_t factory_vref);
#endif
