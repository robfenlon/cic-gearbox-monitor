/* The reading job of Gearbox Monitor. It runs while the full screen is on, and READER_KEEP_MS after. */
#ifndef GEARBOX_READER_H
#define GEARBOX_READER_H

#include "gearbox.h"

#define READER_KEEP_MS 15000u

void reader_show(void);             /* the full screen appeared: read, starting the job when needed */
void reader_hide(void);             /* it went away: stop after READER_KEEP_MS */
void reader_snapshot(GbModel *out); /* the latest values, for the app thread */
void reader_scan(int on);           /* 1: start the EGS scan again from its first DID; 0: stop it */

#endif
