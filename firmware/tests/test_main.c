/* Run the real infinite main loop with deterministic board/display substitutes.
 * Each scenario is a fresh process so production function-static state resets. */
#include "board.h"
#include "display.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define main firmware_main
#include "../src/main.c"
#undef main

static unsigned assertions;
#define CHECK(x) do { ++assertions; if (!(x)) { \
    fprintf(stderr,"FAIL main %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); \
} } while (0)
#define EQ(a,b) CHECK((a)==(b))
typedef struct { uint32_t from, to; uint8_t key; } key_action_t;
static key_action_t keys[16];
static unsigned key_count;
static jmp_buf done;
static uint32_t fake_clock, tick, sequence, start_at, stop_at, end_at;
static uint32_t enabled_at, disabled_at, pd_at;
static uint16_t requested_mv = 5000, target_mv = 5000;
static board_rail_t actual_rail = BOARD_RAIL_OFF, expected_rail;
static unsigned enables, disables, pd_changes, feeds, displays;
static bool watchdog, fault_scenario, display_lost, observed_oc, injected_oc;
static bool observed_wait, observed_on, observed_off, output_disabled_before_display;

static uint32_t add_key(uint32_t at, uint8_t key)
{
    CHECK(key_count < 16);
    keys[key_count++] = (key_action_t){at, at+40u, key};
    return at + 70u;
}

bool board_init(void) { EQ(actual_rail,BOARD_RAIL_OFF); return true; }
uint32_t board_millis(void)
{
    if (!watchdog) ++fake_clock;
    return fake_clock;
}
uint8_t board_keys_pressed(void)
{
    for (unsigned i=0; i<key_count; ++i)
        if (tick >= keys[i].from && tick < keys[i].to) return keys[i].key;
    return 0;
}
void board_output_off(void)
{
    if (actual_rail != BOARD_RAIL_OFF) { disabled_at=tick; ++disables; }
    actual_rail=BOARD_RAIL_OFF;
}
void board_output_enable(board_rail_t rail)
{
    EQ(actual_rail,BOARD_RAIL_OFF);
    CHECK(!display_lost);
    EQ(rail,expected_rail);
    EQ(requested_mv,target_mv < 5000u ? 5000u : target_mv);
    CHECK(tick >= start_at+25u+20u+800u);
    if (pd_changes) CHECK(tick-pd_at >= 800u);
    actual_rail=rail; enabled_at=tick; ++enables;
}
bool board_pd_voltage(uint16_t millivolts)
{
    EQ(actual_rail,BOARD_RAIL_OFF);
    CHECK(tick >= start_at+25u+20u);
    if (disables) CHECK(tick-disabled_at >= 20u);
    requested_mv=millivolts; pd_at=tick; ++pd_changes;
    return true;
}
bool board_sample_snapshot(board_sample_t *sample)
{
    ++tick; ++fake_clock; ++sequence;
    uint16_t mv=actual_rail == BOARD_RAIL_OFF ? 0u : target_mv;
    uint16_t raw_voltage=(uint16_t)(((uint32_t)mv*4095u+6650u)/13300u);
    uint16_t raw_current=actual_rail == BOARD_RAIL_OFF ? 0u : 124u;
    if (fault_scenario && enables && !injected_oc && tick-enabled_at >= 150u) {
        raw_current=1000u; injected_oc=true;
    }
    *sample=(board_sample_t){raw_current,raw_voltage,1500u,raw_current,raw_voltage,
                            fake_clock,sequence,0u};
    return true;
}
uint16_t board_vref_cal(void) { return 1500u; }
bool board_i2c_write(uint8_t address, const uint8_t *data, uint16_t length, uint32_t timeout)
{
    (void)address; (void)data; (void)length; (void)timeout;
    CHECK(false); return false; /* Display is replaced at its service boundary. */
}
bool board_watchdog_start(void) { watchdog=true; return true; }
void board_watchdog_feed(void)
{
    ++feeds;
    if (display_lost) EQ(actual_rail,BOARD_RAIL_OFF);
    if (tick >= end_at) longjmp(done,1);
}
void board_emergency_off(void) { actual_rail=BOARD_RAIL_OFF; }
void Error_Handler(void) { CHECK(false); exit(1); }
bool display_init(void) { EQ(actual_rail,BOARD_RAIL_OFF); return true; }
bool display_service(const power_t *p, const power_measurement_t *m, uint32_t now)
{
    (void)now; ++displays; CHECK(m->valid);
    if (p->state == POWER_PD_WAIT) { observed_wait=true; EQ(actual_rail,BOARD_RAIL_OFF); }
    if (p->state == POWER_ON) { observed_on=true; EQ(actual_rail,expected_rail); }
    if (p->state == POWER_OFF && enables) { observed_off=true; EQ(actual_rail,BOARD_RAIL_OFF); }
    if (p->state == POWER_FAULT) EQ(actual_rail,BOARD_RAIL_OFF);
    if (fault_scenario && p->fault == FAULT_OVERCURRENT) {
        observed_oc=true;
        output_disabled_before_display=actual_rail == BOARD_RAIL_OFF;
        /* First fault precedes display failure in the same main iteration. */
        display_lost=true;
        return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    CHECK(argc==3);
    fault_scenario=strcmp(argv[1],"fault-display")==0;
    unsigned index=(unsigned)strtoul(argv[2],NULL,10);
    CHECK(index<5u);
    const uint16_t voltages[]={1800,3300,5000,9000,12000};
    target_mv=voltages[index];
    expected_rail=index==0u?BOARD_RAIL_1V8:index==1u?BOARD_RAIL_3V3:BOARD_RAIL_VBUS;
    uint32_t at=40; /* Release all keys for 25ms before first deliberate press. */
    at=add_key(at,BOARD_KEY_SET);
    unsigned advances=(index+5u-2u)%5u;
    for (unsigned i=0;i<advances;++i) at=add_key(at,BOARD_KEY_ADD);
    at=add_key(at,BOARD_KEY_SET);
    at=add_key(at,BOARD_KEY_SET);
    start_at=at;
    (void)add_key(start_at,BOARD_KEY_ADD);
    stop_at=start_at+1100u;
    if (fault_scenario) {
        /* Acknowledge OC, then try both start keys and a second acknowledgement. */
        at=add_key(stop_at,BOARD_KEY_SET);
        at=add_key(at,BOARD_KEY_ADD);
        /* Leave enough time for an unsafe restart to reach the physical relay. */
        at+=1100u;
        at=add_key(at,BOARD_KEY_SUB);
        at=add_key(at,BOARD_KEY_SET);
        at=add_key(at,BOARD_KEY_ADD);
        end_at=at+1000u;
    } else {
        (void)add_key(stop_at,BOARD_KEY_SUB);
        end_at=stop_at+100u;
    }
    if (setjmp(done)==0) { (void)firmware_main(); CHECK(false); }
    EQ(feeds,tick); CHECK(displays>100u); CHECK(observed_wait); CHECK(observed_on);
    EQ(enables,1u); EQ(disables,1u); EQ(actual_rail,BOARD_RAIL_OFF); EQ(requested_mv,5000u);
    if (fault_scenario) {
        CHECK(injected_oc); CHECK(observed_oc); CHECK(display_lost);
        CHECK(output_disabled_before_display);
    } else {
        CHECK(observed_off); EQ(disabled_at,stop_at+25u);
        if (target_mv>5000u) { EQ(pd_changes,2u); EQ(pd_at,disabled_at+20u); }
    }
    printf("PASS main %s %u mV: %u assertions, %u loop iterations\n",
           argv[1],target_mv,assertions,feeds);
    return 0;
}
