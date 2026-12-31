/* Reads of the ZF 8HP gearbox control unit (EGS) used by Gearbox Monitor, and the gear reads of other control units
 * that it tries.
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
#define EGS_DID_TIMES    0xDA37u /* u32 at 0, 4, 8: time in D, S and M. 0xFFFFFFFF at 0: no value */

#define EGS_TEMP_OFFSET 48
#define EGS_TEMP_NONE   0xFFFFu

#define EGS_LOCKUP_OPEN         0
#define EGS_LOCKUP_CONTROL_LOW  1
#define EGS_LOCKUP_CONTROL_HIGH 2
#define EGS_LOCKUP_CLOSED_LOW   3
#define EGS_LOCKUP_CLOSED_HIGH  4
#define EGS_LOCKUP_OPENING      8

/* Not from OBDb: measured on a 2010 F10 (EGS SGBD index 0F14B0), and published from measurements on an F30 LCI
 * (0F14B8), with the engine running.
 * - DA27, u8 at 1: lever position, 1 P, 2 R, 3 N, 4 D; the other byte stayed 0. On both cars.
 * - DA2E, u8 at 1: the gear the EGS has engaged, 1 to 8, 0A in R; u8 at 0 stayed 0. On the F10: 01 in P, N and D at
 *   a standstill and in 1st, 02 from the shift to 2nd, 0A in R. On the F30: 02 in P, N and D, 0A in R. Gears 3 to 8
 *   are not confirmed yet. OBDb codes DA2E as selector and mode, which these values do not fit.
 * - DA34, u16 at 0: engine rpm on the F10, 1 rpm per bit, a guess. About 681 at idle, always above the turbine speed
 *   while driving. */
#define EGS_DID_POSITION 0xDA27u
#define EGS_POS_PARK    1
#define EGS_POS_REVERSE 2
#define EGS_POS_NEUTRAL 3
#define EGS_POS_DRIVE   4
#define EGS_DID_GEAR     0xDA2Eu
#define EGS_GEAR_REVERSE 0x0Au
#define EGS_DID_ENGINE   0xDA34u

/* Identification of a BMW UDS control unit: its SGBD index, three bytes on the cars seen so far. */
#define UDS_DID_SGBD_INDEX 0xF150u

/* Gear reads of other control units, all u8 at 0 with an unknown coding:
 * - DDE (12) 5881 "Actual gear": OBDb lists it from model year 2011, as unverified up to 2013.
 * - DDE (12) 564F "Internal gear, including neutral and reverse": OBDb lists it from model year 2017.
 * - Address 63 D031 "Current gear", 254 = no value: OBDb lists it from model year 2007, as unverified up to 2010.
 *   63 is the address of the head unit, so the CIC may be asked about itself. */
#define DDE_DID_ACTUAL_GEAR   0x5881u
#define DDE_DID_INTERNAL_GEAR 0x564Fu
#define HU_ADDRESS            0x63u
#define HU_DID_GEAR           0xD031u
#define HU_GEAR_NONE          254u

#endif
