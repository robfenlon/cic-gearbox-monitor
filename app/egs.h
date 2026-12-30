/* Reads of the ZF 8HP gearbox control unit (EGS) used by Gearbox Monitor.
 *
 * Adapted from OBDb BMW-5-Series, signalsets/v3/default.json, commit 7a470ee5996fccaf7a8c2fddc8d5f30525d7b9bf
 * (https://github.com/OBDb/BMW-5-Series), licensed CC BY-SA 4.0
 * (https://creativecommons.org/licenses/by-sa/4.0/). Changes: only the reads below, written as C constants.
 * This file is licensed CC BY-SA 4.0. The rest of Gearbox Monitor is not; see NOTICE.md.
 *
 * Positions count from the first data byte after the echo of the DID (62 <did> <data>). OBDb marks these reads
 * as unverified for cars up to model year 2010. */
#ifndef GEARBOX_EGS_H
#define GEARBOX_EGS_H

#define EGS_ADDRESS 0x18u

#define EGS_DID_ATF      0xDA12u /* u16 at 0: value - 48 = ATF temperature, °C. 0xFFFF: no value */
#define EGS_DID_KICKDOWN 0xDA1Fu /* u8 at 1: kickdown, 0..100 */
#define EGS_DID_LOCKUP   0xDA22u /* u8 at 1: converter lock-up, EGS_LOCKUP_* */
#define EGS_DID_OIL      0xDA25u /* u16 at 0: value - 48 = engine oil temperature, °C. 0xFFFF: no value */
#define EGS_DID_BRAKE    0xDA28u /* u8 at 1: brake switch, 0 or 1 */
#define EGS_DID_SPEEDS   0xDA2Au /* s16 at 0: converter (turbine) rpm; s16 at 2: output shaft rpm */
#define EGS_DID_SELECTOR 0xDA2Eu /* u8 at 0: EGS_SEL_*; u8 at 1: EGS_MODE_* */
#define EGS_DID_TIMES    0xDA37u /* u32 at 0, 4, 8: time in D, S and M. 0xFFFFFFFF at 0: no value */

#define EGS_TEMP_OFFSET 48
#define EGS_TEMP_NONE   0xFFFFu

#define EGS_LOCKUP_OPEN         0
#define EGS_LOCKUP_CONTROL_LOW  1
#define EGS_LOCKUP_CONTROL_HIGH 2
#define EGS_LOCKUP_CLOSED_LOW   3
#define EGS_LOCKUP_CLOSED_HIGH  4
#define EGS_LOCKUP_OPENING      8

#define EGS_SEL_PARK    0
#define EGS_SEL_REVERSE 1
#define EGS_SEL_NEUTRAL 2
/* 3..9 and 16 are Drive. */
#define EGS_SEL_DRIVE_FIRST 3
#define EGS_SEL_DRIVE_LAST  9
#define EGS_SEL_DRIVE_ALSO  16

#define EGS_MODE_DRIVE 3
#define EGS_MODE_SPORT 5

#endif
