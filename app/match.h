/* Finds the bytes of the reads that follow the gear. Pure: no CFW or LVGL calls.
 *
 * The reader feeds every good reply together with the gear the EGS reports in D (DA2E; only while that gear is
 * steady). For each byte, the first value seen in each gear is kept; a later value in the same gear that differs
 * counts as a miss. A byte is a candidate when it has been seen in at least MATCH_MIN_GEARS gears, with a different
 * value in each, and misses on at most 1 sample in 10. */
#ifndef GEARBOX_MATCH_H
#define GEARBOX_MATCH_H

#include <stdint.h>

#define MATCH_BYTES 8u      /* first data bytes of a read that are compared */
#define MATCH_MAX 112u      /* reads followed */
#define MATCH_GEARS 8u
#define MATCH_MIN_GEARS 3u
#define MATCH_MIN_SAMPLES 6u

typedef struct MatchSlot {
    uint8_t ecu, size;          /* size: bytes compared, the shortest reply seen */
    uint16_t did;
    uint8_t gears;              /* bit g - 1: gear g seen */
    uint8_t last_gear;
    uint8_t returns;            /* samples in a gear already left once: shows it is not a counter */
    uint16_t samples;
    uint8_t value[MATCH_BYTES][MATCH_GEARS];
    uint16_t misses[MATCH_BYTES];
} MatchSlot;

typedef struct Match {
    MatchSlot slot[MATCH_MAX];
    unsigned count;
    unsigned full;              /* samples dropped: no free slot */
} Match;

typedef struct MatchCand {
    uint8_t ecu, byte, gears, returns;
    uint16_t did, samples, misses;
    uint8_t value[MATCH_GEARS]; /* by gear - 1; valid where gears has the bit */
} MatchCand;

void match_reset(Match *m);
int match_add(Match *m, unsigned ecu, unsigned did);  /* a slot without samples; -1 when full */
void match_keep(Match *m, unsigned count);  /* forgets the slots from count on */
void match_sample(Match *m, unsigned ecu, unsigned did, unsigned gear, const uint8_t *data, unsigned size);
unsigned match_best(const Match *m, MatchCand *out, unsigned max);  /* best first; returns how many */
unsigned match_gear_count(uint8_t gears);

#endif
