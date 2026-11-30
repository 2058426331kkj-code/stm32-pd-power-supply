


#include "board.h"
#include "display.h"
#include "measurement.h"
#include "power.h"

static void apply_outputs(power_t *p, uint32_t now)
{
    static power_rail_t applied_rail = RAIL_OFF;
    static uint16_t applied_pd = 5000;
    /* Always remove the load before modifying the PD request. */
    if (p->rail == RAIL_OFF || p->pd_mv != applied_pd) {
        board_output_off();
        applied_rail = RAIL_OFF;
    }
    if (p->pd_mv != applied_pd) {
        if (!board_pd_voltage(p->pd_mv)) power_trip(p, FAULT_ADC, now);
        else applied_pd = p->pd_mv;
    }
    if (p->rail != applied_rail) {
        board_rail_t rail = BOARD_RAIL_OFF;
        if (p->rail == RAIL_VBUS) rail = BOARD_RAIL_VBUS;
        else if (p->rail == RAIL_3V3) rail = BOARD_RAIL_3V3;
        else if (p->rail == RAIL_1V8) rail = BOARD_RAIL_1V8;
        board_output_enable(rail);
        applied_rail = p->rail;
    }
}

int main(void)
{
    if (!board_init()) Error_Handler();
    power_t app;
    power_init(&app,board_millis());
    power_measurement_t measurement = {0};
    uint16_t vref_cal = board_vref_cal();
    /* Let the display power settle while every output is disabled. */
    uint32_t boot = board_millis();
    while ((uint32_t)(board_millis()-boot) < 100u) { }
    bool display_ok = display_init();
    if (!display_ok) power_trip(&app,FAULT_DISPLAY,board_millis());
    if (!board_watchdog_start()) Error_Handler();
    uint32_t last_sequence = 0;
    for (;;) {
        board_sample_t sample;
        if (board_sample_snapshot(&sample)) {
            if (sample.sequence != last_sequence) {
                last_sequence = sample.sequence;
                const measurement_raw_t raw = {
                    .current = sample.avg_current, .voltage = sample.avg_voltage,
                    .vref = sample.avg_vref, .peak_current = sample.peak_current,
                    .peak_voltage = sample.peak_voltage, .timestamp_ms = sample.timestamp_ms,
                    .hardware_fault = sample.fault_flags != 0u
                };
                measurement = measurement_convert(&raw,vref_cal);
            }
            /* Errors can arrive between complete DMA batches. */
            if (sample.fault_flags != 0u) measurement.valid = false;
        }
        uint32_t now = board_millis();
        power_step(&app,now,board_keys_pressed(),&measurement);
        /* A lost display remains an enable interlock even if another fault
         * was latched first and the operator acknowledges that first cause. */
        if (!display_ok) power_trip(&app,FAULT_DISPLAY,now);
        apply_outputs(&app,now);
        if (display_ok && !display_service(&app,&measurement,now)) {
            display_ok = false;
            power_trip(&app,FAULT_DISPLAY,board_millis());
            board_output_off();
        }
        /* Only feed after measurement, protection and hardware commands finish. */
        board_watchdog_feed();
    }
}
