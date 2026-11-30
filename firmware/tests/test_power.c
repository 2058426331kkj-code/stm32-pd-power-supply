#include "power.h"
#include "measurement.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned assertions, cases;
#define CHECK(x) do { ++assertions; if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)
#define EQ(a,b) CHECK((a) == (b))

typedef struct { power_t p; power_measurement_t m; uint32_t now; } rig_t;

static void invariant(const rig_t *r)
{
    CHECK(r->p.voltage_index < 5u);
    CHECK(r->p.limit_ma >= 100u && r->p.limit_ma <= power_max_current_ma(&r->p));
    CHECK(r->p.pd_mv == 5000u || r->p.pd_mv == 9000u || r->p.pd_mv == 12000u);
    if (r->p.state == POWER_START || r->p.state == POWER_ON) {
        power_rail_t expected = r->p.voltage_index == 0u ? RAIL_1V8 :
                                r->p.voltage_index == 1u ? RAIL_3V3 : RAIL_VBUS;
        EQ(r->p.rail, expected);
        EQ(r->p.pd_mv, power_target_mv(&r->p) < 5000u ? 5000u : power_target_mv(&r->p));
    } else EQ(r->p.rail, RAIL_OFF);
}

static void step(rig_t *r, uint32_t delta, uint8_t keys, uint16_t mv, uint16_t ma)
{
    r->now += delta;
    r->m = (power_measurement_t){r->now, mv, ma, mv, ma, true};
    power_step(&r->p, r->now, keys, &r->m);
    invariant(r);
}

static rig_t setup(uint32_t now)
{
    rig_t r = {0}; r.now = now;
    power_init(&r.p, now);
    step(&r, 0, 0, 0, 0);
    step(&r, 25, 0, 0, 0); /* Normal test fixture starts after stable release. */
    return r;
}

static void test_held_key_at_reset(void)
{
    for (uint8_t held = 1; held <= 7; held++) {
        rig_t r = {0};
        power_init(&r.p, 0);
        for (unsigned i=0; i<100; i++) step(&r, 20, held, 0, 0);
        EQ(r.p.state, POWER_OFF); EQ(r.p.field, FIELD_POWER);
        CHECK(!r.p.keys_armed);
        step(&r, 1, 0, 0, 0); step(&r, 24, 0, 0, 0);
        CHECK(!r.p.keys_armed);
        step(&r, 1, 2, 0, 0); step(&r, 30, 2, 0, 0);
        EQ(r.p.state, POWER_OFF); /* Too-short release does not arm. */
        step(&r, 1, 0, 0, 0); step(&r, 25, 0, 0, 0);
        CHECK(r.p.keys_armed);
        step(&r, 1, 2, 0, 0); step(&r, 25, 2, 0, 0);
        EQ(r.p.state, POWER_BREAK);
    }
}

static void click(rig_t *r, uint8_t key)
{
    uint16_t mv = r->p.rail == RAIL_OFF ? 0u : power_target_mv(&r->p);
    step(r, 1, key, mv, 0);
    step(r, 25, key, mv, 0);
    step(r, 1, 0, mv, 0);
    step(r, 25, 0, mv, 0);
}

static void select_voltage(rig_t *r, uint8_t index)
{
    click(r, 1); EQ(r->p.field, FIELD_VOLTAGE);
    while (r->p.voltage_index != index) click(r, 2);
    click(r, 1); EQ(r->p.field, FIELD_CURRENT);
    click(r, 1); EQ(r->p.field, FIELD_POWER);
}

static void request_start(rig_t *r)
{
    step(r, 1, 2, 0, 0);
    step(r, 25, 2, 0, 0);
    EQ(r->p.state, POWER_BREAK); EQ(r->p.rail, RAIL_OFF);
}

static rig_t running(uint8_t index, uint32_t now)
{
    rig_t r = setup(now);
    select_voltage(&r, index);
    request_start(&r);
    step(&r, 20, 0, 0, 0); EQ(r.p.state, POWER_PD_WAIT);
    step(&r, 800, 0, 0, 0); EQ(r.p.state, POWER_START);
    step(&r, 100, 0, power_target_mv(&r.p), 0); EQ(r.p.state, POWER_ON);
    return r;
}

static void test_defaults(void)
{
    rig_t r = setup(42);
    EQ(r.p.state, POWER_OFF); EQ(r.p.fault, FAULT_NONE);
    EQ(r.p.field, FIELD_POWER); EQ(power_target_mv(&r.p), 5000);
    EQ(r.p.limit_ma, 500); EQ(power_max_current_ma(&r.p), 1500);
    EQ(r.p.state_since, 42u);
}

static void test_voltage_cycle(void)
{
    const uint16_t up[] = {9000, 12000, 1800, 3300, 5000};
    const uint16_t down[] = {3300, 1800, 12000, 9000, 5000};
    rig_t r = setup(0); click(&r, 1);
    for (unsigned i = 0; i < 5; ++i) { click(&r, 2); EQ(power_target_mv(&r.p), up[i]); }
    for (unsigned i = 0; i < 5; ++i) { click(&r, 4); EQ(power_target_mv(&r.p), down[i]); }
}

static void test_current_limits(void)
{
    rig_t r = setup(0); click(&r, 1); click(&r, 1);
    for (unsigned i = 0; i < 20; ++i) click(&r, 2);
    EQ(r.p.limit_ma, 1500);
    for (unsigned i = 0; i < 20; ++i) click(&r, 4);
    EQ(r.p.limit_ma, 100);
    for (unsigned i = 0; i < 15; ++i) click(&r, 2);
    click(&r, 1); select_voltage(&r, 0); EQ(r.p.limit_ma, 200);
    click(&r, 1); click(&r, 1);
    for (unsigned i = 0; i < 10; ++i) click(&r, 2);
    EQ(r.p.limit_ma, 200); EQ(power_max_current_ma(&r.p), 200);
}

static void test_debounce_and_long_hold(void)
{
    rig_t r = setup(0);
    step(&r, 1, 1, 0, 0); step(&r, 10, 0, 0, 0);
    step(&r, 10, 1, 0, 0); step(&r, 24, 1, 0, 0);
    EQ(r.p.field, FIELD_POWER);
    step(&r, 1, 1, 0, 0); EQ(r.p.field, FIELD_VOLTAGE);
    for (unsigned i = 0; i < 100; ++i) step(&r, 100, 1, 0, 0);
    EQ(r.p.field, FIELD_VOLTAGE);
    step(&r, 1, 0, 0, 0); step(&r, 25, 0, 0, 0);
    click(&r, 1); EQ(r.p.field, FIELD_CURRENT);
}

static void test_chords_and_partial_release(void)
{
    rig_t r = setup(0);
    step(&r, 1, 3, 0, 0); step(&r, 25, 3, 0, 0);
    step(&r, 1, 2, 0, 0); step(&r, 25, 2, 0, 0);
    EQ(r.p.state, POWER_OFF); EQ(r.p.field, FIELD_POWER);
    step(&r, 1, 0, 0, 0); step(&r, 25, 0, 0, 0);
    click(&r, 1); EQ(r.p.field, FIELD_VOLTAGE);
}

static void test_all_rails_and_timing(void)
{
    for (uint8_t index = 0; index < 5; ++index) {
        rig_t r = setup(0); select_voltage(&r, index); request_start(&r);
        step(&r, 19, 0, 0, 0); EQ(r.p.state, POWER_BREAK); EQ(r.p.pd_mv, 5000);
        step(&r, 1, 0, 0, 0); EQ(r.p.state, POWER_PD_WAIT);
        step(&r, 799, 0, 0, 0); EQ(r.p.state, POWER_PD_WAIT);
        step(&r, 1, 0, 0, 0); EQ(r.p.state, POWER_START);
        step(&r, 99, 0, power_target_mv(&r.p), 0); EQ(r.p.state, POWER_START);
        step(&r, 1, 0, power_target_mv(&r.p), 0); EQ(r.p.state, POWER_ON);
        click(&r, 4); EQ(r.p.state, POWER_OFF); EQ(r.p.rail, RAIL_OFF);
    }
}

static void test_stop_keeps_pd_until_release(void)
{
    rig_t r = running(4, 0);
    step(&r, 1, 2, 12000, 0); step(&r, 25, 2, 12000, 0);
    EQ(r.p.state, POWER_OFF); EQ(r.p.pd_mv, 12000);
    step(&r, 19, 0, 0, 0); EQ(r.p.pd_mv, 12000);
    step(&r, 1, 0, 0, 0); EQ(r.p.pd_mv, 5000);
}

static void test_stop_during_pd_wait(void)
{
    rig_t r = setup(0); select_voltage(&r, 3); request_start(&r);
    step(&r, 20, 0, 0, 0); step(&r, 25, 0, 0, 0);
    step(&r, 1, 4, 0, 0); step(&r, 25, 4, 0, 0);
    EQ(r.p.state, POWER_OFF); EQ(r.p.rail, RAIL_OFF); EQ(r.p.pd_mv, 9000);
    step(&r, 1000, 0, 0, 0); EQ(r.p.state, POWER_OFF); EQ(r.p.pd_mv, 5000);
}

static void test_stop_during_start(void)
{
    rig_t r = setup(0); request_start(&r);
    step(&r, 20, 0, 0, 0); step(&r, 800, 0, 0, 0);
    step(&r, 1, 4, 5000, 0); step(&r, 25, 4, 5000, 0);
    EQ(r.p.state, POWER_OFF); EQ(r.p.rail, RAIL_OFF);
}

static void test_editing_locked_while_on(void)
{
    rig_t r = running(3, 0); click(&r, 1);
    EQ(r.p.field, FIELD_POWER); EQ(r.p.voltage_index, 3); EQ(r.p.state, POWER_ON);
}

static void test_bad_sample_prevents_start(void)
{
    rig_t r = setup(0);
    step(&r, 1, 2, 0, 0); r.now += 25;
    r.m.valid = false; power_step(&r.p, r.now, 2, &r.m);
    EQ(r.p.state, POWER_FAULT); EQ(r.p.fault, FAULT_ADC); EQ(r.p.rail, RAIL_OFF);
}

static void test_stale_sample_boundary(void)
{
    rig_t r = running(2, 0);
    r.now += 50; power_step(&r.p, r.now, 0, &r.m); EQ(r.p.state, POWER_ON);
    ++r.now; power_step(&r.p, r.now, 0, &r.m);
    EQ(r.p.state, POWER_FAULT); EQ(r.p.fault, FAULT_ADC); EQ(r.p.rail, RAIL_OFF);
}

static void test_invalid_sample_all_active_states(void)
{
    for (unsigned stage = 0; stage < 4; ++stage) {
        rig_t r = setup(0); request_start(&r);
        if (stage > 0) step(&r, 20, 0, 0, 0);
        if (stage > 1) step(&r, 800, 0, 0, 0);
        if (stage > 2) step(&r, 100, 0, 5000, 0);
        r.m.valid = false; power_step(&r.p, r.now, 0, &r.m);
        EQ(r.p.state, POWER_FAULT); EQ(r.p.fault, FAULT_ADC); EQ(r.p.rail, RAIL_OFF);
    }
}

static void test_peak_current_trips_before_display_average(void)
{
    rig_t r = running(2, 0);
    r.m.current_ma = 50; r.m.peak_current_ma = 500;
    power_step(&r.p, r.now, 0, &r.m); EQ(r.p.state, POWER_ON);
    r.m.peak_current_ma = 501; power_step(&r.p, r.now, 0, &r.m);
    EQ(r.p.state, POWER_FAULT); EQ(r.p.fault, FAULT_OVERCURRENT); EQ(r.p.rail, RAIL_OFF);
}

static void test_protection_while_key_held(void)
{
    rig_t r = running(2, 0);
    step(&r, 1, 1, 5000, 0); step(&r, 25, 1, 5000, 0);
    step(&r, 2000, 1, 5000, 501);
    EQ(r.p.state, POWER_FAULT); EQ(r.p.fault, FAULT_OVERCURRENT);
}

static void test_protection_in_startup(void)
{
    rig_t r = setup(0); request_start(&r);
    step(&r, 20, 0, 0, 0); step(&r, 800, 0, 0, 0);
    step(&r, 1, 0, 5000, 501);
    EQ(r.p.state, POWER_FAULT); EQ(r.p.fault, FAULT_OVERCURRENT);
}

static void test_overvoltage_boundary(void)
{
    rig_t r = running(2, 0);
    r.m.peak_voltage_mv = 5600; power_step(&r.p, r.now, 0, &r.m); EQ(r.p.state, POWER_ON);
    r.m.peak_voltage_mv = 5601; power_step(&r.p, r.now, 0, &r.m);
    EQ(r.p.fault, FAULT_OVERVOLTAGE); EQ(r.p.rail, RAIL_OFF);
}

static void test_undervoltage_filter_and_recovery(void)
{
    rig_t r = running(2, 0);
    step(&r, 1, 0, 3999, 0); step(&r, 19, 0, 3999, 0); EQ(r.p.state, POWER_ON);
    step(&r, 1, 0, 4000, 0); CHECK(!r.p.uv_pending);
    step(&r, 1, 0, 3999, 0); step(&r, 19, 0, 3999, 0); EQ(r.p.state, POWER_ON);
    step(&r, 1, 0, 3999, 0); EQ(r.p.fault, FAULT_UNDERVOLTAGE); EQ(r.p.rail, RAIL_OFF);
}

static void test_undervoltage_startup_grace(void)
{
    rig_t r = setup(0); request_start(&r);
    step(&r, 20, 0, 0, 0); step(&r, 800, 0, 0, 0);
    step(&r, 99, 0, 0, 0); EQ(r.p.state, POWER_START);
    step(&r, 1, 0, 0, 0); EQ(r.p.state, POWER_ON);
    step(&r, 1, 0, 0, 0); step(&r, 20, 0, 0, 0);
    EQ(r.p.fault, FAULT_UNDERVOLTAGE);
}

static void test_residual_wait_and_timeout(void)
{
    rig_t r = setup(0); request_start(&r); step(&r, 20, 0, 0, 0);
    step(&r, 800, 0, 300, 0); EQ(r.p.state, POWER_PD_WAIT); EQ(r.p.rail, RAIL_OFF);
    step(&r, 2199, 0, 300, 0); EQ(r.p.state, POWER_PD_WAIT);
    step(&r, 1, 0, 300, 0); EQ(r.p.fault, FAULT_RESIDUAL); EQ(r.p.rail, RAIL_OFF);
}

static void test_residual_clear_allows_start(void)
{
    rig_t r = setup(0); request_start(&r); step(&r, 20, 0, 0, 0);
    step(&r, 800, 0, 2000, 0); EQ(r.p.state, POWER_PD_WAIT);
    step(&r, 100, 0, 299, 0); EQ(r.p.state, POWER_START);
}

static void test_latched_fault_and_ack(void)
{
    rig_t r = running(4, 0); step(&r, 1, 0, 12000, 501);
    EQ(r.p.fault, FAULT_OVERCURRENT); EQ(r.p.pd_mv, 12000);
    power_trip(&r.p, FAULT_OVERVOLTAGE, r.now); EQ(r.p.fault, FAULT_OVERCURRENT);
    click(&r, 2); EQ(r.p.state, POWER_FAULT);
    click(&r, 4); EQ(r.p.state, POWER_FAULT);
    click(&r, 1); EQ(r.p.state, POWER_OFF); EQ(r.p.fault, FAULT_NONE); EQ(r.p.rail, RAIL_OFF);
    request_start(&r); EQ(r.p.state, POWER_BREAK);
}

static void test_fault_sample_cannot_ack_same_step(void)
{
    rig_t r = running(2, 0);
    step(&r, 1, 1, 5000, 0); step(&r, 25, 1, 5000, 501);
    EQ(r.p.state, POWER_FAULT); EQ(r.p.fault, FAULT_OVERCURRENT);
    step(&r, 1000, 1, 0, 0); EQ(r.p.state, POWER_FAULT);
    step(&r, 1, 0, 0, 0); step(&r, 25, 0, 0, 0);
    click(&r, 1); EQ(r.p.state, POWER_OFF);
}

static void test_ack_requires_good_sample(void)
{
    rig_t r = running(2, 0); power_trip(&r.p, FAULT_ADC, r.now);
    step(&r, 1, 1, 0, 0); r.now += 25; r.m.valid = false;
    power_step(&r.p, r.now, 1, &r.m); EQ(r.p.state, POWER_FAULT);
    step(&r, 1, 0, 0, 0); step(&r, 25, 0, 0, 0);
    click(&r, 1); EQ(r.p.state, POWER_OFF);
}

static void test_display_fault_requires_restart(void)
{
    rig_t r = running(2, 0); power_trip(&r.p, FAULT_DISPLAY, r.now);
    click(&r, 1); click(&r, 2); EQ(r.p.state, POWER_FAULT); EQ(r.p.fault, FAULT_DISPLAY);
    power_init(&r.p, r.now); EQ(r.p.state, POWER_OFF); EQ(r.p.fault, FAULT_NONE);
}

static void test_unsigned_time_wrap(void)
{
    rig_t r = setup(UINT32_MAX - 10u);
    request_start(&r); CHECK(r.now < 100u); EQ(r.p.state, POWER_BREAK);
    step(&r, 20, 0, 0, 0); step(&r, 800, 0, 0, 0);
    step(&r, 100, 0, 5000, 0); EQ(r.p.state, POWER_ON);
    r.now = UINT32_MAX - 5u;
    r.m.timestamp_ms = r.now;
    r.m.voltage_mv = 3999; r.m.peak_voltage_mv = 3999;
    power_step(&r.p, r.now, 0, &r.m);
    step(&r, 19, 0, 3999, 0); EQ(r.p.state, POWER_ON);
    step(&r, 1, 0, 3999, 0); EQ(r.p.fault, FAULT_UNDERVOLTAGE);
}

static void test_wrap_sample_and_fault_release(void)
{
    rig_t r = running(4, 0);
    r.now = UINT32_MAX - 10u; r.m.timestamp_ms = r.now;
    r.now += 50; power_step(&r.p, r.now, 0, &r.m); EQ(r.p.state, POWER_ON);
    ++r.now; power_step(&r.p, r.now, 0, &r.m); EQ(r.p.fault, FAULT_ADC);
    EQ(r.p.pd_mv, 12000); step(&r, 19, 0, 0, 0); EQ(r.p.pd_mv, 12000);
    step(&r, 1, 0, 0, 0); EQ(r.p.pd_mv, 5000);
}

static void test_future_sample_rejected(void)
{
    rig_t r = running(2, 0); r.m.timestamp_ms = r.now + 1u;
    power_step(&r.p, r.now, 0, &r.m); EQ(r.p.fault, FAULT_ADC);
}

static measurement_raw_t raw_default(void)
{
    measurement_raw_t raw = {1241, 1540, 1500, 1241, 1540, 1234, false};
    return raw;
}

static void near_value(uint16_t actual, unsigned expected, unsigned tolerance)
{
    CHECK((unsigned)actual + tolerance >= expected && (unsigned)actual <= expected + tolerance);
}

static void test_measurement_known_circuit_values(void)
{
    measurement_raw_t raw = raw_default();
    power_measurement_t m = measurement_convert(&raw, 1500);
    CHECK(m.valid); EQ(m.timestamp_ms, 1234u);
    near_value(m.voltage_mv, 5002, 1); near_value(m.current_ma, 1000, 1);
    EQ(m.peak_current_ma, m.current_ma); EQ(m.peak_voltage_mv, m.voltage_mv);
    raw.current = raw.voltage = raw.peak_current = raw.peak_voltage = 0;
    m = measurement_convert(&raw, 1500); CHECK(m.valid);
    EQ(m.current_ma, 0); EQ(m.voltage_mv, 0);
}

static void test_measurement_tracks_peak_separately(void)
{
    measurement_raw_t raw = raw_default();
    raw.peak_current = 2482; raw.peak_voltage = 3080;
    power_measurement_t m = measurement_convert(&raw, 1500);
    CHECK(m.valid); near_value(m.current_ma, 1000, 1); near_value(m.peak_current_ma, 2000, 1);
    near_value(m.voltage_mv, 5002, 1); near_value(m.peak_voltage_mv, 10003, 1);
}

static void test_measurement_vdda_compensation(void)
{
    measurement_raw_t raw = {1138, 1411, 1375, 1138, 1411, 0, false};
    power_measurement_t m = measurement_convert(&raw, 1500); CHECK(m.valid);
    near_value(m.current_ma, 1000, 1); near_value(m.voltage_mv, 4999, 2);
    raw = raw_default(); raw.vref = 1833;
    m = measurement_convert(&raw, 1500); CHECK(m.valid); near_value(m.current_ma, 818, 1);
}

static void test_measurement_rejects_saturation(void)
{
    measurement_raw_t raw = raw_default(); raw.peak_current = raw.peak_voltage = 4089;
    CHECK(measurement_convert(&raw, 1500).valid);
    raw.peak_current = 4090; CHECK(!measurement_convert(&raw, 1500).valid);
    raw.peak_current = 4089; raw.peak_voltage = 4090; CHECK(!measurement_convert(&raw, 1500).valid);
    raw.peak_voltage = 65535; CHECK(!measurement_convert(&raw, 1500).valid);
}

static void test_measurement_rejects_bad_reference(void)
{
    measurement_raw_t raw = raw_default();
    raw.vref = 0; CHECK(!measurement_convert(&raw, 1500).valid);
    raw.vref = 4096; CHECK(!measurement_convert(&raw, 1500).valid);
    raw = raw_default(); CHECK(!measurement_convert(&raw, 999).valid);
    CHECK(!measurement_convert(&raw, 2001).valid);
    raw.vref = 1000; CHECK(!measurement_convert(&raw, 1500).valid);
    raw.vref = 2000; CHECK(!measurement_convert(&raw, 1500).valid);
    raw.vref = 1000; CHECK(measurement_convert(&raw, 1000).valid);
    raw.vref = 2000; CHECK(measurement_convert(&raw, 2000).valid);
}

static void test_measurement_rejects_bad_capture(void)
{
    measurement_raw_t raw = raw_default(); raw.hardware_fault = true;
    power_measurement_t m = measurement_convert(&raw, 1500);
    CHECK(!m.valid); EQ(m.timestamp_ms, raw.timestamp_ms);
    raw = raw_default(); raw.current = raw.peak_current + 1u;
    CHECK(!measurement_convert(&raw, 1500).valid);
    raw = raw_default(); raw.voltage = raw.peak_voltage + 1u;
    CHECK(!measurement_convert(&raw, 1500).valid);
}

static void test_fault_names(void)
{
    for (unsigned i = FAULT_NONE; i <= FAULT_DISPLAY; ++i)
        CHECK(strcmp(power_fault_name((power_fault_t)i), "UNKNOWN") != 0);
    EQ(strcmp(power_fault_name((power_fault_t)999), "UNKNOWN"), 0);
}

static void run(void (*test)(void), const char *name)
{
    test(); ++cases; printf("PASS %s\n", name);
}
#define RUN(name) run(test_##name, #name)
int main(void)
{
    RUN(defaults); RUN(held_key_at_reset); RUN(voltage_cycle); RUN(current_limits);
    RUN(debounce_and_long_hold); RUN(chords_and_partial_release);
    RUN(all_rails_and_timing); RUN(stop_keeps_pd_until_release);
    RUN(stop_during_pd_wait); RUN(stop_during_start); RUN(editing_locked_while_on);
    RUN(bad_sample_prevents_start); RUN(stale_sample_boundary);
    RUN(invalid_sample_all_active_states); RUN(peak_current_trips_before_display_average);
    RUN(protection_while_key_held); RUN(protection_in_startup); RUN(overvoltage_boundary);
    RUN(undervoltage_filter_and_recovery); RUN(undervoltage_startup_grace);
    RUN(residual_wait_and_timeout); RUN(residual_clear_allows_start);
    RUN(latched_fault_and_ack); RUN(fault_sample_cannot_ack_same_step);
    RUN(ack_requires_good_sample); RUN(display_fault_requires_restart);
    RUN(unsigned_time_wrap); RUN(wrap_sample_and_fault_release); RUN(future_sample_rejected);
    RUN(measurement_known_circuit_values); RUN(measurement_tracks_peak_separately);
    RUN(measurement_vdda_compensation); RUN(measurement_rejects_saturation);
    RUN(measurement_rejects_bad_reference); RUN(measurement_rejects_bad_capture);
    RUN(fault_names);
    printf("PASS: %u cases, %u assertions\n", cases, assertions);
    return 0;
}
