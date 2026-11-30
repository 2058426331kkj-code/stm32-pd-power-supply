#ifndef POWER_H
#define POWER_H
#include <stdbool.h>
#include <stdint.h>

typedef enum { RAIL_OFF, RAIL_VBUS, RAIL_3V3, RAIL_1V8 } power_rail_t;
typedef enum { POWER_OFF, POWER_BREAK, POWER_PD_WAIT, POWER_START, POWER_ON, POWER_FAULT } power_state_t;
typedef enum { FAULT_NONE, FAULT_ADC, FAULT_OVERCURRENT, FAULT_OVERVOLTAGE,
               FAULT_UNDERVOLTAGE, FAULT_RESIDUAL, FAULT_DISPLAY } power_fault_t;
typedef enum { FIELD_POWER, FIELD_VOLTAGE, FIELD_CURRENT } power_field_t;
typedef struct {
    uint32_t timestamp_ms;
    uint16_t voltage_mv, current_ma, peak_voltage_mv, peak_current_ma;
    bool valid;
} power_measurement_t;
typedef struct {
    power_state_t state;
    power_fault_t fault;
    power_field_t field;
    power_rail_t rail;
    uint16_t pd_mv, limit_ma;
    uint8_t voltage_index;
    uint32_t state_since, uv_since;
    bool uv_pending;
    uint8_t key_candidate, key_stable;
    uint32_t key_since;
    bool keys_armed;
} power_t;

void power_init(power_t *p, uint32_t now);
void power_step(power_t *p, uint32_t now, uint8_t pressed_keys,
                const power_measurement_t *measurement);
void power_trip(power_t *p, power_fault_t fault, uint32_t now);
uint16_t power_target_mv(const power_t *p);
uint16_t power_max_current_ma(const power_t *p);
const char *power_fault_name(power_fault_t fault);
#endif
