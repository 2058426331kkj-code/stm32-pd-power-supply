#ifndef CALIBRATION_H
#define CALIBRATION_H
/* Board V2: R16=10k, R17=3.3k, R15=20mOhm, INA199A1 gain=50.
 * Set these using a calibrated meter after assembly, then rebuild.
 * Defaults are schematic nominal values, not a completed physical calibration. */
#define VOLTAGE_TOP_OHM 10000u
#define VOLTAGE_BOTTOM_OHM 3300u
#define CURRENT_SHUNT_MILLIOHM 20u
#define CURRENT_AMPLIFIER_GAIN 50u
#define CURRENT_OFFSET_MV 0u
#define VOLTAGE_CORRECTION_PPM 1000000u
#define CURRENT_CORRECTION_PPM 1000000u
#endif
