#ifndef POWER_METER_BOARD_H
#define POWER_METER_BOARD_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BOARD_RAIL_OFF = 0,
    BOARD_RAIL_VBUS,
    BOARD_RAIL_3V3,
    BOARD_RAIL_1V8
} board_rail_t;

enum {
    BOARD_KEY_SET = 1u << 0,
    BOARD_KEY_ADD = 1u << 1,
    BOARD_KEY_SUB = 1u << 2
};

enum {
    BOARD_SAMPLE_FAULT_ADC = 1u << 0,
    BOARD_SAMPLE_FAULT_DMA_LATE = 1u << 1
};

typedef struct {
    uint16_t avg_current;
    uint16_t avg_voltage;
    uint16_t avg_vref;
    uint16_t peak_current;
    uint16_t peak_voltage;
    uint32_t timestamp_ms;
    uint32_t sequence;
    uint32_t fault_flags;
} board_sample_t;

/* Main-context APIs. Output starts OFF, and sample faults stay latched. */
bool board_init(void);
uint32_t board_millis(void);
uint8_t board_keys_pressed(void);
void board_output_off(void);
void board_output_enable(board_rail_t rail);
bool board_pd_voltage(uint16_t millivolts);

/* Atomic copy; averages are latest batch, peaks span all batches since last copy. */
bool board_sample_snapshot(board_sample_t *sample);
uint16_t board_vref_cal(void);

/* addr7 is unshifted. At most 17 bytes and 5 SysTick ms; main only.
 * An I2C error disables the peripheral and switches the output off. */
bool board_i2c_write(uint8_t addr7, const uint8_t *data, uint16_t length,
                     uint32_t timeout_ms);
bool board_watchdog_start(void);
void board_watchdog_feed(void);

/* Safe before HAL init. No time-base, allocator, or interrupt dependency. */
void board_emergency_off(void);
void Error_Handler(void);

#endif
