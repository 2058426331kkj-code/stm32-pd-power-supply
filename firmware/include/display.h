#ifndef DISPLAY_H
#define DISPLAY_H
#include "power.h"
bool display_init(void);
/* Sends one small I2C transaction per call; never transfers a whole frame here. */
bool display_service(const power_t *p, const power_measurement_t *m, uint32_t now);
#endif
