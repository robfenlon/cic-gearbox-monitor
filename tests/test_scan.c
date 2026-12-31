/* Host test of app/match.c and app/scan.c.
 * gcc -std=gnu99 -Wall -Wextra -Iapp tests/test_scan.c app/match.c app/scan.c */
#include <stdio.h>
#include <string.h>

#include "match.h"
#include "scan.h"

static unsigned checks, failures;
#define CHECK(cond) do { ++checks; if (!(cond)) { ++failures; printf("%s:%d: FAILED %s\n", __FILE__, __LINE__, #cond); } } while (0)

static Match m;
static Scan s;

/* Byte 1 follows the gear, byte 0 is constant, byte 2 counts every sample. */
static void feed(unsigned ecu, unsigned did, unsigned gear, unsigned times)
{
    static uint8_t counter;
    unsigned i;
    for (i = 0; i < times; ++i) {
        uint8_t b[3];
        b[0] = 0x11;
        b[1] = (uint8_t)(gear + 4u);
        b[2] = counter++;
        match_sample(&m, ecu, did, gear, b, sizeof b);
    }
}

static void test_match_gear_byte(void)
{
    MatchCand c[3];
    unsigned n;
    match_reset(&m);
    feed(0x18, 0xDA0C, 1, 3);
    feed(0x18, 0xDA0C, 2, 3);
    n = match_best(&m, c, 3);
    CHECK(n == 0); /* two gears are not enough */
    feed(0x18, 0xDA0C, 3, 3);
    n = match_best(&m, c, 3);
    CHECK(n == 1 && c[0].ecu == 0x18 && c[0].did == 0xDA0C && c[0].byte == 1);
    CHECK(c[0].gears == 0x07 && c[0].returns == 0 && c[0].samples == 9 && c[0].misses == 0);
    CHECK(c[0].value[0] == 5 && c[0].value[1] == 6 && c[0].value[2] == 7);
    /* Back in a gear already left: one return, however many samples follow. */
    feed(0x18, 0xDA0C, 2, 2);
    n = match_best(&m, c, 3);
    CHECK(n == 1 && c[0].returns == 1 && c[0].samples == 11);
    CHECK(match_gear_count(0xFF) == 8 && match_gear_count(0) == 0 && match_gear_count(0x15) == 3);
}

static void test_match_misses(void)
{
    MatchCand c[3];
    unsigned i;
    match_reset(&m);
    feed(0x18, 0xDA0C, 1, 4);
    feed(0x18, 0xDA0C, 2, 4);
    feed(0x18, 0xDA0C, 3, 3);
    /* One sample in ten may be wrong, as when a shift falls between two reads. A shorter reply shortens the
     * compared bytes. */
    match_sample(&m, 0x18, 0xDA0C, 3, (const uint8_t *)"\x11\x09", 2);
    CHECK(match_best(&m, c, 3) == 1 && c[0].misses == 1 && c[0].samples == 12);
    CHECK(m.slot[0].size == 2);
    match_sample(&m, 0x18, 0xDA0C, 3, (const uint8_t *)"\x11\x09\x00\x00", 4);
    CHECK(match_best(&m, c, 3) == 0 && m.slot[0].size == 2);
    /* The same value in two gears is no gear byte. */
    match_reset(&m);
    for (i = 0; i < 4; ++i) {
        uint8_t v[1];
        v[0] = (uint8_t)(i == 3 ? 1 : i);
        match_sample(&m, 0x12, 0x5881, i + 1u, v, 1);
        match_sample(&m, 0x12, 0x5881, i + 1u, v, 1);
    }
    CHECK(match_best(&m, c, 3) == 0);
}

static void test_match_rank_and_slots(void)
{
    MatchCand c[3];
    unsigned g, n;
    int at;
    match_reset(&m);
    at = match_add(&m, 0x12, 0x5881);
    CHECK(at == 0 && m.count == 1);
    CHECK(match_add(&m, 0x12, 0x5881) == 0 && m.count == 1);
    /* A slot made before its first sample takes the size of that sample. */
    for (g = 1; g <= 3; ++g) {
        uint8_t v[4] = {0, 0, 0, (uint8_t)g};
        match_sample(&m, 0x12, 0x5881, g, v, 4);
        match_sample(&m, 0x12, 0x5881, g, v, 4);
    }
    CHECK(m.slot[0].size == 4);
    n = match_best(&m, c, 3);
    CHECK(n == 1 && c[0].byte == 3);
    /* Four gears rank before three; with as many gears, a byte seen again in a gear ranks first. */
    feed(0x18, 0xDA0C, 1, 2);
    feed(0x18, 0xDA0C, 2, 2);
    feed(0x18, 0xDA0C, 3, 2);
    feed(0x18, 0xDA0C, 4, 2);
    feed(0x18, 0xDA40, 1, 2);
    feed(0x18, 0xDA40, 2, 2);
    feed(0x18, 0xDA40, 3, 2);
    feed(0x18, 0xDA40, 4, 1);
    feed(0x18, 0xDA40, 3, 1);
    n = match_best(&m, c, 3);
    CHECK(n == 3);
    CHECK(c[0].did == 0xDA40 && c[0].returns == 1);
    CHECK(c[1].did == 0xDA0C);
    CHECK(c[2].did == 0x5881);
    n = match_best(&m, c, 1);
    CHECK(n == 1 && c[0].did == 0xDA40);
    /* Slots after the first are forgotten. */
    match_keep(&m, 1);
    CHECK(m.count == 1 && match_best(&m, c, 3) == 1 && c[0].did == 0x5881);
    /* No sample without a gear. */
    match_sample(&m, 0x18, 0xDA01, 0, (const uint8_t *)"\x01", 1);
    match_sample(&m, 0x18, 0xDA01, 9, (const uint8_t *)"\x01", 1);
    CHECK(m.count == 1);
    /* Full. */
    for (g = 0; g < MATCH_MAX + 2u; ++g) match_sample(&m, 0x18, 0xDB00 + g, 1, (const uint8_t *)"\x01", 1);
    CHECK(m.count == MATCH_MAX && m.full == 3);
    CHECK(match_add(&m, 0x18, 0xDC00) == -1);
}

static void test_scan_find(void)
{
    unsigned did, n = 0, saw_excluded = 0, first = 0, last = 0, flags;
    const uint8_t data[4] = {1, 2, 3, 4};
    scan_init(&s);
    CHECK(s.state == SCAN_IDLE && !scan_next(&s, &did));
    scan_exclude(&s, 0xDA2E);
    scan_exclude(&s, 0xDA2A);
    scan_start(&s);
    while (scan_next(&s, &did)) {
        if (!n) first = did;
        last = did;
        ++n;
        if (did == 0xDA2E || did == 0xDA2A) ++saw_excluded;
        if (did == 0xDA05) {
            /* No answer: asked again once, then skipped. */
            CHECK(scan_result(&s, did, SCAN_SILENT, 0, 0, 0) == SCAN_RETRY);
            CHECK(scan_next(&s, &did) && did == 0xDA05);
            CHECK(scan_result(&s, did, SCAN_SILENT, 0, 0, 0) == SCAN_SKIPPED);
        } else if (did == 0xDA06) {
            /* Silent once, then answered: kept. */
            CHECK(scan_result(&s, did, SCAN_SILENT, 0, 0, 0) == SCAN_RETRY);
            CHECK(scan_next(&s, &did) && did == 0xDA06);
            CHECK(scan_result(&s, did, SCAN_ANSWER, 0, data, 4) == SCAN_FOUND);
        } else if (did == 0xDA0C || did == 0xDA40) {
            CHECK(scan_result(&s, did, SCAN_ANSWER, 0, data, 4) == SCAN_FOUND);
        } else if (did == 0xDA41) {
            CHECK(scan_result(&s, did, SCAN_BAD, 0, data, 2) == 0);
        } else {
            flags = scan_result(&s, did, SCAN_REFUSED, did == 0xDAFF ? 0x12 : 0x31, 0, 0);
            CHECK(flags == 0);
        }
    }
    CHECK(first == 0xDA00 && last == 0xDAFF && saw_excluded == 0);
    CHECK(n == 256u - 2u); /* the second asks of DA05 and DA06 are made above */
    CHECK(s.state == SCAN_WATCH && s.count == 3);
    CHECK(s.silent == 1 && s.bad == 1 && s.nrc[0x12] == 1);
    CHECK(s.nrc[0x31] == 256u - 2u - 6u); /* all but DA05 DA06 DA0C DA40 DA41 DAFF */
    CHECK(scan_find(&s, 0xDA06) && scan_find(&s, 0xDA06)->size == 4 && !scan_find(&s, 0xDA05));
}

/* Goes on from the state test_scan_find leaves: DA06, DA0C and DA40 found. */
static void test_scan_watch(void)
{
    unsigned did, i, order[6];
    uint8_t data[2] = {0, 0};
    /* Round robin over what was found. */
    for (i = 0; i < 6; ++i) {
        CHECK(scan_next(&s, &order[i]));
        CHECK(scan_result(&s, order[i], SCAN_ANSWER, 0, (const uint8_t *)"\x01\x02\x03\x04", 4) == 0);
    }
    CHECK(order[0] == 0xDA06 && order[1] == 0xDA0C && order[2] == 0xDA40 && order[3] == 0xDA06);
    CHECK(s.rounds == 2);
    CHECK(scan_result(&s, 0xDA0C, SCAN_ANSWER, 0, (const uint8_t *)"\x01\x02\x07\x04", 4) == SCAN_CHANGED);
    CHECK(scan_result(&s, 0xDA0C, SCAN_REFUSED, 0x22, 0, 0) == 0);
    CHECK(scan_result(&s, 0xDB00, SCAN_ANSWER, 0, data, 2) == 0);
    /* A counter: muted after 20 reads with changes on most of them. */
    for (i = 0; scan_find(&s, 0xDA40)->reads < SCAN_MUTE_READS - 1u; ++i) {
        data[1] = (uint8_t)i;
        CHECK(scan_result(&s, 0xDA40, SCAN_ANSWER, 0, data, 2) == SCAN_CHANGED);
    }
    data[1] = 0xEE;
    CHECK(scan_result(&s, 0xDA40, SCAN_ANSWER, 0, data, 2) == (SCAN_CHANGED | SCAN_MUTED));
    CHECK(scan_watched(&s) == 2);
    for (i = 0; i < 4; ++i) CHECK(scan_next(&s, &did) && did != 0xDA40);
    s.found[0].muted = s.found[1].muted = 1;
    CHECK(!scan_next(&s, &did) && s.state == SCAN_WATCH);
    scan_stop(&s);
    CHECK(s.state == SCAN_STOPPED && !scan_next(&s, &did));
    /* A new start finds again, with the same exclusions. */
    scan_start(&s);
    CHECK(s.state == SCAN_FIND && s.count == 0 && s.excludes == 2 && s.nrc[0x31] == 0);
}

static void test_scan_nothing_and_full(void)
{
    unsigned did, n = 0;
    uint8_t data[1] = {0};
    scan_init(&s);
    scan_stop(&s);
    CHECK(s.state == SCAN_IDLE);
    scan_start(&s);
    while (scan_next(&s, &did)) scan_result(&s, did, SCAN_REFUSED, 0x31, 0, 0);
    CHECK(s.state == SCAN_STOPPED && s.count == 0);
    scan_start(&s);
    while (scan_next(&s, &did)) {
        unsigned flags = scan_result(&s, did, SCAN_ANSWER, 0, data, 1);
        if (n++ < SCAN_FOUND_MAX) CHECK(flags == SCAN_FOUND);
        else CHECK(flags == SCAN_FULL);
    }
    CHECK(s.count == SCAN_FOUND_MAX && s.full == 256u - SCAN_FOUND_MAX && s.state == SCAN_WATCH);
}

int main(void)
{
    test_match_gear_byte();
    test_match_misses();
    test_match_rank_and_slots();
    test_scan_find();
    test_scan_watch();
    test_scan_nothing_and_full();
    printf("scan: %u checks, %u failed\n", checks, failures);
    return failures != 0;
}
