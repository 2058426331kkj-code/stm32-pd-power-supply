#include "power.h"

/* Durations are measured with unsigned subtraction so SysTick wrap is safe. */
#define BREAK_MS 20u
#define PD_WAIT_MS 800u
#define RESIDUAL_TIMEOUT_MS 3000u
#define START_MS 100u
#define UV_FILTER_MS 20u
#define SAMPLE_TIMEOUT_MS 50u
#define DEBOUNCE_MS 25u
static const uint16_t voltages[] = {1800, 3300, 5000, 9000, 12000};

uint16_t power_target_mv(const power_t *p) { return voltages[p->voltage_index]; }
uint16_t power_max_current_ma(const power_t *p)
{
    /* 1.8 V LDO dissipation is board/cooling dependent; conservative ceiling. */
    return p->voltage_index == 0u ? 200u : 1500u;
}

void power_init(power_t *p, uint32_t now)
{
    *p = (power_t){.state = POWER_OFF, .fault = FAULT_NONE,
                   .field = FIELD_POWER, .rail = RAIL_OFF};
    p->state = POWER_OFF;
    p->field = FIELD_POWER;
    p->rail = RAIL_OFF;
    p->pd_mv = 5000;
    p->voltage_index = 2;
    p->limit_ma = 500;
    p->state_since = p->key_since = now;
}

static void stop(power_t *p, uint32_t now)
{
    p->rail = RAIL_OFF;
    p->state = POWER_OFF;
    p->state_since = now;
    p->field = FIELD_POWER;
    p->uv_pending = false;
    /* Keep the old PD command until the relay has physically released. */
}

void power_trip(power_t *p, power_fault_t fault, uint32_t now)
{
    if (p->state == POWER_FAULT) return; /* Keep first cause. */
    stop(p, now);
    p->state = POWER_FAULT;
    p->fault = fault;
}

static uint8_t key_event(power_t *p, uint32_t now, uint8_t raw)
{
    raw &= 7u;
    if (raw != p->key_candidate) {
        p->key_candidate = raw;
        p->key_since = now;
    }
    /* A key held across a reset must never restart the output automatically. */
    if (!p->keys_armed) {
        if (raw == 0u && (uint32_t)(now - p->key_since) >= DEBOUNCE_MS)
            p->keys_armed = true;
        return 0;
    }
    if ((uint32_t)(now - p->key_since) < DEBOUNCE_MS || raw == p->key_stable)
        return 0;
    uint8_t previous = p->key_stable;
    p->key_stable = raw;
    /* One event per complete press/release; simultaneous keys do nothing. */
    if (previous != 0u || (raw != 1u && raw != 2u && raw != 4u)) return 0;
    return raw;
}

static bool sample_ok(const power_measurement_t *m, uint32_t now)
{
    return m->valid && (uint32_t)(now - m->timestamp_ms) <= SAMPLE_TIMEOUT_MS;
}

static void handle_key(power_t *p, uint8_t event, uint32_t now,
                       const power_measurement_t *m)
{
    if (!event) return;
    if (p->state == POWER_FAULT) {
        if (event == 1u && sample_ok(m, now) && p->fault != FAULT_DISPLAY) {
            /* Keep the release timestamp: acknowledgement must not bypass it. */
            p->state = POWER_OFF;
            p->fault = FAULT_NONE;
        }
        return;
    }
    if (p->state != POWER_OFF) {
        if (event == 2u || event == 4u) stop(p, now);
        return;
    }
    if (event == 1u) {
        p->field = (power_field_t)(((unsigned)p->field + 1u) % 3u);
    } else if (p->field == FIELD_VOLTAGE) {
        p->voltage_index = (uint8_t)((p->voltage_index + (event == 2u ? 1u : 4u)) % 5u);
        if (p->limit_ma > power_max_current_ma(p)) p->limit_ma = power_max_current_ma(p);
    } else if (p->field == FIELD_CURRENT) {
        if (event == 2u && p->limit_ma < power_max_current_ma(p)) p->limit_ma += 100;
        if (event == 4u && p->limit_ma > 100u) p->limit_ma -= 100;
    } else if (sample_ok(m, now)) {
        p->state = POWER_BREAK;
        p->state_since = now;
        p->rail = RAIL_OFF;
    } else {
        power_trip(p, FAULT_ADC, now);
    }
}

void power_step(power_t *p, uint32_t now, uint8_t pressed_keys,
                const power_measurement_t *m)
{
    uint8_t event = key_event(p, now, pressed_keys);
    bool active = p->state != POWER_OFF && p->state != POWER_FAULT;
    /* Protection precedes UI. A press observed with a fault cannot clear it. */
    if (active && !sample_ok(m, now)) {
        power_trip(p, FAULT_ADC, now);
        event = 0;
    }
    if (p->rail != RAIL_OFF) {
        if (m->peak_current_ma > p->limit_ma) {
            power_trip(p, FAULT_OVERCURRENT, now);
            event = 0;
        } else if (m->peak_voltage_mv > (uint32_t)power_target_mv(p) * 110u / 100u + 100u) {
            power_trip(p, FAULT_OVERVOLTAGE, now);
            event = 0;
        }
    }
    if (p->state == POWER_ON) {
        if (m->voltage_mv < (uint32_t)power_target_mv(p) * 80u / 100u) {
            if (!p->uv_pending) { p->uv_pending = true; p->uv_since = now; }
            if ((uint32_t)(now - p->uv_since) >= UV_FILTER_MS) {
                power_trip(p, FAULT_UNDERVOLTAGE, now);
                event = 0;
            }
        } else p->uv_pending = false;
    }
    handle_key(p, event, now, m);
    uint32_t elapsed = now - p->state_since;
    switch (p->state) {
    case POWER_OFF:
    case POWER_FAULT:
        p->rail = RAIL_OFF;
        if (elapsed >= BREAK_MS) p->pd_mv = 5000;
        break;
    case POWER_BREAK:
        if (elapsed >= BREAK_MS) {
            uint16_t target = power_target_mv(p);
            p->pd_mv = target < 5000u ? 5000u : target;
            p->state = POWER_PD_WAIT;
            p->state_since = now;
        }
        break;
    case POWER_PD_WAIT:
        /* Reject residual/external voltage before paralleling a new rail. */
        if (elapsed >= PD_WAIT_MS && m->voltage_mv < 300u) {
            p->rail = p->voltage_index == 0u ? RAIL_1V8 :
                      p->voltage_index == 1u ? RAIL_3V3 : RAIL_VBUS;
            p->state = POWER_START;
            p->state_since = now;
        } else if (elapsed >= RESIDUAL_TIMEOUT_MS) power_trip(p, FAULT_RESIDUAL, now);
        break;
    case POWER_START:
        if (elapsed >= START_MS) {
            p->state = POWER_ON;
            p->state_since = now;
            /* Start undervoltage qualification on the next sample. */
            p->uv_pending = false;
        }
        break;
    case POWER_ON: break;
    }
}

const char *power_fault_name(power_fault_t fault)
{
    static const char *const names[] = {"NONE", "ADC", "OVER CURRENT", "OVER VOLTAGE",
                                       "LOW VOLTAGE", "OUTPUT LIVE", "DISPLAY"};
    return (unsigned)fault < sizeof(names)/sizeof(names[0]) ? names[fault] : "UNKNOWN";
}
