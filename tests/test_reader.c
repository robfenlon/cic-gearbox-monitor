/* Host test of app/reader.c: the job runs against a simulated gearbox (EGS), engine (DDE) and head unit address, with
 * a fake clock and stubs of the CFW services. reader.c is included to reset its state between scenarios.
 * gcc -std=gnu99 -Wall -Wextra -I<SDK>/include -Iapp tests/test_reader.c app/gearbox.c app/match.c app/scan.c
 * READER_LOG=1 prints every log line with the simulated time. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "reader.c"

#define LATENCY_MS 20u
#define LOG_MAX 3000
#define LOG_LINE 512

static unsigned checks, failures;
#define CHECK(cond) do { ++checks; if (!(cond)) { ++failures; printf("%s:%d: FAILED %s\n", __FILE__, __LINE__, #cond); } } while (0)

enum { ACT_HIDE, ACT_SHOW, ACT_STEAL, ACT_SCAN_START, ACT_SCAN_STOP };

/* How a guess is answered. */
enum { GUESS_NRC, GUESS_SILENT, GUESS_REFUSED, GUESS_GEAR, GUESS_COUNT };

typedef struct Action {
    uint32_t at;
    int what, done;
} Action;

typedef struct EgsDid {
    uint16_t did;
    uint8_t nrc;               /* refused with this NRC */
    uint8_t size;
    uint8_t data[12];
} EgsDid;

static struct Sim {
    EgsDid egs[64];
    unsigned egs_count;
    uint32_t egs_silent_from, egs_silent_to;
    uint32_t no_car_from, no_car_to;
    int no_service;
    uint8_t direct_nrc;        /* DDE refuses 22 5955 */
    int direct_short;          /* DDE answers 22 5955 with one byte */
    uint8_t define_nrc;        /* DDE refuses 2C 01 */
    int defined;               /* F303 holds 5955 */
    uint8_t dde_gear, dde_gear_int, hu_gear; /* GUESS_*: DDE 5881, DDE 564F, 63 D031 */
    uint32_t schedule_from;    /* gears 1 2 3 4 3 2 1, 6 s each, from here; 0: 4th at 2000/1200 rpm */
    Action actions[8];
    unsigned action_count;
    uint32_t end;
    /* what the reader did */
    unsigned queries, egs_queries, defines, clears, directs, dynamic_reads, bad_steps;
    unsigned engine_nrc_seen;  /* cycles that began with a refused engine read on screen */
    unsigned asked[GB_READS];
    unsigned scan_asked[256];  /* EGS DIDs DAxx that are not reads of gb_reads */
    unsigned silent_reads;     /* EGS reads not answered because of egs_silent_from..to */
    uint32_t last_query, last_scan;
} sim;

static uint32_t now;
static char logs[LOG_MAX][LOG_LINE];
static unsigned log_count;

static void run_actions(void)
{
    unsigned i;
    for (i = 0; i < sim.action_count; ++i) {
        Action *a = &sim.actions[i];
        if (a->done || now < a->at) continue;
        a->done = 1;
        if (a->what == ACT_HIDE) reader_hide();
        else if (a->what == ACT_SHOW) reader_show();
        else if (a->what == ACT_SCAN_START) reader_scan(1);
        else if (a->what == ACT_SCAN_STOP) reader_scan(0);
        else sim.defined = 0;
    }
}

/* ---- stubs of the CFW services ---- */

void cfw_log(const char *format, ...)
{
    va_list ap;
    if (log_count == LOG_MAX) return;
    va_start(ap, format);
    vsnprintf(logs[log_count], sizeof logs[0], format, ap);
    va_end(ap);
    if (getenv("READER_LOG")) printf("%6u %s\n", (unsigned)now, logs[log_count]);
    ++log_count;
}

uint32_t cfw_time_ms(void) { return now; }
int cfw_job_cancelled(void) { return now >= sim.end; }
void cfw_lock(void) {}
void cfw_unlock(void) {}

void cfw_sleep_ms(uint32_t ms)
{
    now += ms;
    run_actions();
}

int cfw_job(CfwJobFn work_fn, CfwJobFn done, void *arg)
{
    work_fn(arg);
    if (done) done(arg);
    return 0;
}

static int positive(CfwCarReply *reply, unsigned did, const uint8_t *data, unsigned size)
{
    reply->bytes[0] = 0x62;
    reply->bytes[1] = (uint8_t)(did >> 8);
    reply->bytes[2] = (uint8_t)did;
    memcpy(reply->bytes + 3, data, size);
    reply->size = 3u + size;
    return 0;
}

static int negative(CfwCarReply *reply, uint8_t service, uint8_t nrc)
{
    reply->bytes[0] = 0x7F;
    reply->bytes[1] = service;
    reply->bytes[2] = nrc;
    reply->size = 3;
    reply->nrc = nrc;
    return 1;
}

static int read_index(unsigned ecu, unsigned did)
{
    unsigned i;
    for (i = 0; i < GB_READS; ++i)
        if (gb_reads[i].ecu == ecu && gb_reads[i].did == did) return (int)i;
    return -1;
}

static int in(uint32_t from, uint32_t to)
{
    return from != to && now >= from && now < to;
}

static unsigned sim_gear(void)
{
    static const uint8_t schedule[7] = {1, 2, 3, 4, 3, 2, 1};
    if (!sim.schedule_from) return 4;
    return schedule[(now - sim.schedule_from) / 6000u % 7u];
}

static int guess(unsigned mode, unsigned did, uint32_t timeout, CfwCarReply *reply)
{
    uint8_t b[1];
    switch (mode) {
    case GUESS_SILENT:
        now += timeout;
        return 2;
    case GUESS_REFUSED:
        memcpy(reply->bytes, "address not allowed", 19);
        reply->size = 19;
        reply->nrc = CFW_CAR_NO_SERVICE;
        return -1;
    case GUESS_GEAR:
        b[0] = (uint8_t)sim_gear();
        return positive(reply, did, b, 1);
    case GUESS_COUNT:
        b[0] = (uint8_t)sim.queries;
        return positive(reply, did, b, 1);
    default:
        return negative(reply, 0x22, 0x31);
    }
}

/* With a schedule: the speeds follow the gear, DA0C byte 1 is the gear + 4, DA0D counts, DA61 never answers. */
static int scheduled(unsigned did, uint32_t timeout, CfwCarReply *reply)
{
    static const unsigned ratio[4] = {4714, 3143, 2106, 1667};
    unsigned gear = sim_gear(), output, turbine;
    uint8_t b[4];
    switch (did) {
    case EGS_DID_SPEEDS:
        output = 600u + (now / 250u % 8u) * 50u;
        turbine = output * ratio[gear - 1u] / 1000u;
        b[0] = (uint8_t)(turbine >> 8);
        b[1] = (uint8_t)turbine;
        b[2] = (uint8_t)(output >> 8);
        b[3] = (uint8_t)output;
        return positive(reply, did, b, 4);
    case 0xDA0C:
        b[0] = 0x20;
        b[1] = (uint8_t)(gear + 4u);
        return positive(reply, did, b, 2);
    case 0xDA0D:
        b[0] = 0x00;
        b[1] = (uint8_t)sim.egs_queries;
        return positive(reply, did, b, 2);
    case 0xDA61:
        now += timeout;
        return 2;
    default:
        return -2;
    }
}

static int egs(const CfwCarStep *steps, unsigned count, uint32_t timeout, CfwCarReply *reply)
{
    const uint8_t *r = steps[0].bytes;
    unsigned did, i;
    ++sim.egs_queries;
    if (count != 1 || steps[0].size != 3 || r[0] != 0x22) ++sim.bad_steps;
    if (r[1] == (EGS_DID_POSITION >> 8) && r[2] == (EGS_DID_POSITION & 0xFFu) && sh.model.raw[GB_ENGINE].status == GB_NRC)
        ++sim.engine_nrc_seen;
    did = (unsigned)r[1] << 8 | r[2];
    if ((did >> 8) == 0xDAu && read_index(EGS_ADDRESS, did) < 0) {
        ++sim.scan_asked[did & 0xFFu];
        sim.last_scan = now;
    }
    if (in(sim.egs_silent_from, sim.egs_silent_to)) {
        ++sim.silent_reads;
        now += timeout;
        return 2;
    }
    if (sim.schedule_from) {
        int rc = scheduled(did, timeout, reply);
        if (rc != -2) return rc;
    }
    for (i = 0; i < sim.egs_count; ++i) {
        const EgsDid *e = &sim.egs[i];
        if (e->did != did) continue;
        if (e->nrc) return negative(reply, 0x22, e->nrc);
        return positive(reply, did, e->data, e->size);
    }
    return negative(reply, 0x22, 0x31);
}

/* Like the CFW service: a refused clear goes on to the next step, any other refusal ends the sequence. */
static int dde(const CfwCarStep *steps, unsigned count, uint32_t timeout, CfwCarReply *reply)
{
    static const uint8_t rpm[2] = {0x0C, 0x80}; /* 1600 rpm */
    unsigned i;
    int rc = 0;
    for (i = 0; i < count; ++i) {
        const uint8_t *r = steps[i].bytes;
        unsigned n = steps[i].size;
        reply->nrc = 0;
        if (n == 4 && r[0] == 0x2C && r[1] == 0x03 && r[2] == 0xF3 && r[3] == 0x03) {
            ++sim.clears;
            sim.defined = 0;
            reply->bytes[0] = 0x6C;
            reply->size = 1;
            rc = 0;
            continue;
        }
        if (n == 8 && r[0] == 0x2C && r[1] == 0x01 && r[2] == 0xF3 && r[3] == 0x03 && r[4] == 0x59 && r[5] == 0x55 &&
            r[6] == 0x01 && r[7] == 0x02) {
            ++sim.defines;
            if (sim.define_nrc) return negative(reply, 0x2C, sim.define_nrc);
            sim.defined = 1;
            reply->bytes[0] = 0x6C;
            reply->size = 1;
            rc = 0;
            continue;
        }
        if (n == 3 && r[0] == 0x22 && r[1] == 0x59 && r[2] == 0x55) {
            ++sim.directs;
            if (sim.direct_nrc) return negative(reply, 0x22, sim.direct_nrc);
            rc = positive(reply, 0x5955, rpm, sim.direct_short ? 1u : 2u);
            continue;
        }
        if (n == 3 && r[0] == 0x22 && r[1] == 0xF3 && r[2] == 0x03) {
            ++sim.dynamic_reads;
            if (!sim.defined) return negative(reply, 0x22, 0x31);
            rc = positive(reply, 0xF303, rpm, 2);
            continue;
        }
        if (count == 1 && n == 3 && r[0] == 0x22 && did_of(r) == DDE_DID_ACTUAL_GEAR)
            return guess(sim.dde_gear, DDE_DID_ACTUAL_GEAR, timeout, reply);
        if (count == 1 && n == 3 && r[0] == 0x22 && did_of(r) == DDE_DID_INTERNAL_GEAR)
            return guess(sim.dde_gear_int, DDE_DID_INTERNAL_GEAR, timeout, reply);
        ++sim.bad_steps;
        return negative(reply, r[0], 0x11);
    }
    return rc;
}

int cfw_car_query(unsigned ecu, const CfwCarStep *steps, unsigned count, uint32_t max_age_ms, uint32_t timeout_ms,
                  CfwCarReply *reply)
{
    int rc, i;
    (void)max_age_ms;
    ++sim.queries;
    sim.last_query = now;
    if (count == 0 || count > CFW_CAR_STEPS_MAX) ++sim.bad_steps;
    if (count == 1 && steps[0].size == 3 && (i = read_index(ecu, (unsigned)steps[0].bytes[1] << 8 | steps[0].bytes[2])) >= 0)
        ++sim.asked[i];
    if (sim.no_service) {
        memcpy(reply->bytes, "no service", 10);
        reply->size = 10;
        reply->nrc = CFW_CAR_NO_SERVICE;
        return -1;
    }
    if (in(sim.no_car_from, sim.no_car_to)) {
        now += LATENCY_MS;
        memcpy(reply->bytes, "no car", 6);
        reply->size = 6;
        reply->nrc = CFW_CAR_OPEN + 1u;
        return -1;
    }
    now += LATENCY_MS;
    if (ecu == EGS_ADDRESS) rc = egs(steps, count, timeout_ms, reply);
    else if (ecu == GB_DDE) rc = dde(steps, count, timeout_ms, reply);
    else if (ecu == HU_ADDRESS && count == 1 && steps[0].size == 3 && did_of(steps[0].bytes) == HU_DID_GEAR)
        rc = guess(sim.hu_gear, HU_DID_GEAR, timeout_ms, reply);
    else {
        ++sim.bad_steps;
        rc = 2;
    }
    run_actions();
    return rc;
}

/* ---- scenarios ---- */

static void egs_add(uint16_t did, uint8_t nrc, unsigned size, const uint8_t *data)
{
    EgsDid *e = &sim.egs[sim.egs_count++];
    e->did = did;
    e->nrc = nrc;
    e->size = (uint8_t)size;
    if (data) memcpy(e->data, data, size);
}

static void reset(uint32_t end)
{
    static const uint8_t gear[2] = {0x00, 0x04}, egs_rpm[2] = {0x06, 0x40}, speeds[4] = {0x07, 0xD0, 0x04, 0xB0},
                         two[2] = {0x00, 0x03}, temp[2] = {0x00, 0x76}, times[12] = {0, 0, 0, 60, 0, 0, 0, 30, 0, 0, 0, 10},
                         position[2] = {0x00, EGS_POS_DRIVE}, ident[3] = {0x0F, 0x14, 0xB0};
    memset(&sim, 0, sizeof sim);
    memset(&sh, 0, sizeof sh);
    memset(&job, 0, sizeof job);
    memset(&told, 0, sizeof told);
    memset(&hunt, 0, sizeof hunt);
    memset(logs, 0, sizeof logs);
    log_count = 0;
    now = 1000;
    sim.end = end;
    sim.dde_gear = GUESS_GEAR;
    egs_add(EGS_DID_POSITION, 0, 2, position);
    egs_add(EGS_DID_GEAR, 0, 2, gear);
    egs_add(EGS_DID_SPEEDS, 0, 4, speeds);
    egs_add(EGS_DID_LOCKUP, 0, 2, two);
    egs_add(EGS_DID_KICKDOWN, 0, 2, two);
    egs_add(EGS_DID_BRAKE, 0, 2, two);
    egs_add(EGS_DID_ATF, 0, 2, temp);
    egs_add(EGS_DID_OIL, 0, 2, temp);
    egs_add(EGS_DID_TIMES, 0, 12, times);
    egs_add(EGS_DID_ENGINE, 0, 2, egs_rpm);
    egs_add(UDS_DID_SGBD_INDEX, 0, 3, ident);
}

static void act(uint32_t at, int what)
{
    Action *a = &sim.actions[sim.action_count++];
    a->at = at;
    a->what = what;
    a->done = 0;
}

static EgsDid *egs_did(uint16_t did)
{
    unsigned i;
    for (i = 0; i < sim.egs_count; ++i)
        if (sim.egs[i].did == did) return &sim.egs[i];
    return 0;
}

static int logged(const char *text)
{
    unsigned i;
    for (i = 0; i < log_count; ++i)
        if (strstr(logs[i], text)) return 1;
    return 0;
}

static unsigned count_logged(const char *text)
{
    unsigned i, n = 0;
    for (i = 0; i < log_count; ++i) n += strstr(logs[i], text) != 0;
    return n;
}

static GbModel snapshot(void)
{
    GbModel m;
    reader_snapshot(&m);
    return m;
}

static void test_normal(void)
{
    GbModel m;
    int rpm = 0, turbine = 0, output = 0;
    reset(11000);
    reader_show();
    m = snapshot();
    CHECK(sim.bad_steps == 0);
    CHECK(m.link == GB_LINK_OK && m.engine_method == GB_ENGINE_DIRECT);
    CHECK(gb_engine_rpm(&m, now, &rpm) && rpm == 1600);
    CHECK(gb_speeds(&m, now, &turbine, &output) && turbine == 2000 && output == 1200);
    CHECK(m.raw[GB_TIMES].status == GB_OK && m.raw[GB_TIMES].size == 12);
    /* 10 s at one cycle per 250 ms. */
    CHECK(sim.asked[GB_POSITION] >= 38 && sim.asked[GB_POSITION] <= 41);
    CHECK(sim.asked[GB_ENGINE] == sim.asked[GB_POSITION]);
    CHECK(sim.asked[GB_KICKDOWN] * 2u + 1u >= sim.asked[GB_POSITION] && sim.asked[GB_KICKDOWN] * 2u <= sim.asked[GB_POSITION] + 1u);
    CHECK(sim.asked[GB_ATF] == 2 && sim.asked[GB_OIL] == 2);
    CHECK(sim.asked[GB_TIMES] == 1);
    CHECK(sim.defines == 0 && sim.directs == sim.asked[GB_ENGINE]);
    CHECK(logged("reader: started"));
    CHECK(logged("read: Position, 18 22 DA27, 2 bytes, every cycle"));
    CHECK(logged("read: EGS gear, 18 22 DA2E, 2 bytes, every cycle"));
    CHECK(logged("read: EGS rpm, 18 22 DA34, 2 bytes, every cycle"));
    CHECK(logged("read: EGS ident, 18 22 F150, 1 bytes, once"));
    CHECK(logged("read: CIC gear, 63 22 D031, 1 bytes, every second cycle, guess"));
    CHECK(logged("Position: 18 22DA27 -> 62DA270004"));
    CHECK(logged("Engine rpm: 12 225955 -> 6259550C80"));
    CHECK(logged("link: gearbox answering"));
    CHECK(logged("gear: DA27 0004 DA2E 0004 turbine 2000 output 1200 ratio 1.667 gear 4"));
    CHECK(count_logged("gear: DA27 ") == 1);
    /* The gear and the engine rpm of the EGS, every cycle; the identification once. */
    CHECK(m.raw[GB_EGS_GEAR].status == GB_OK && sim.asked[GB_EGS_GEAR] == sim.asked[GB_POSITION]);
    CHECK(m.raw[GB_EGS_ENGINE].status == GB_OK && sim.asked[GB_EGS_ENGINE] == sim.asked[GB_POSITION]);
    CHECK(gb_egs_rpm(&m, now, &rpm) && rpm == 1600);
    CHECK(sim.asked[GB_EGS_IDENT] == 1 && m.raw[GB_EGS_IDENT].status == GB_OK);
    CHECK(logged("EGS ident: 18 22F150 -> 62F1500F14B0"));
    /* The guesses: 5881 answers, 564F and 63 D031 are refused once and not asked again. */
    CHECK(m.raw[GB_DDE_GEAR].status == GB_OK && m.raw[GB_DDE_GEAR].data[0] == 4);
    CHECK(sim.asked[GB_DDE_GEAR] == sim.asked[GB_KICKDOWN]);
    CHECK(m.raw[GB_DDE_GEAR_INT].status == GB_OFF && m.raw[GB_DDE_GEAR_INT].nrc == 0x31);
    CHECK(sim.asked[GB_DDE_GEAR_INT] == 1 && sim.asked[GB_HU_GEAR] == 1 && m.raw[GB_HU_GEAR].status == GB_OFF);
    CHECK(logged("DDE gear int: off, NRC 31, reply 7F2231"));
    CHECK(count_logged("probe: DDE gear 04 t ") == 1);
    CHECK(logged("ratio gear 4 steady 0 pos 0004 da2e 0004"));
    /* A trace line once the ratio has held for a second; no more while nothing changes, but every 10 s. */
    CHECK(logged("pos 0004 da2e 0004 tur 2000 out 1200 r 1.667 g 4 steady 4 eng 1600 egs 1600 lu 0003 kd 0003 br 0003 "
                 "atf 0076 5881 04 564F off cic off scan idle"));
    CHECK(count_logged("trace: ") >= 2 && count_logged("trace: ") <= 3);
    CHECK(m.scan.state == SCAN_IDLE && m.scan.steady[3] >= 34 && m.scan.steady[2] == 0 && m.scan.cands == 0);
    CHECK(sim.bad_steps == 0);
    CHECK(!sh.running);
}

static void test_engine_dynamic(void)
{
    GbModel m;
    int rpm = 0;
    reset(6000);
    sim.direct_nrc = 0x31;
    reader_show();
    m = snapshot();
    CHECK(sim.bad_steps == 0);
    CHECK(m.engine_method == GB_ENGINE_DYNAMIC && m.raw[GB_ENGINE].status == GB_OK);
    CHECK(gb_engine_rpm(&m, now, &rpm) && rpm == 1600);
    CHECK(sim.directs == 1 && sim.defines == 1 && sim.clears == 1);
    CHECK(sim.dynamic_reads >= 18);
    CHECK(logged("now dynamic DID F303"));
    CHECK(logged("Engine rpm: 12 22F303 -> 62F3030C80"));
    CHECK(m.raw[GB_ENGINE].fail == 1);
}

static void test_engine_redefine(void)
{
    GbModel m;
    reset(6000);
    sim.direct_nrc = 0x12;
    act(3000, ACT_STEAL);
    act(4500, ACT_STEAL);
    reader_show();
    m = snapshot();
    CHECK(m.engine_method == GB_ENGINE_DYNAMIC && m.raw[GB_ENGINE].status == GB_OK);
    CHECK(sim.defines == 3 && sim.clears == 3);
    CHECK(sim.directs == 1);
    /* Each loss costs one refused read, answered again within the same request, never seen on screen. */
    CHECK(m.raw[GB_ENGINE].fail == 3);
    CHECK(sim.engine_nrc_seen == 0);
}

static void test_engine_define_refused(void)
{
    GbModel m;
    reset(6000);
    sim.direct_nrc = 0x31;
    sim.define_nrc = 0x31;
    reader_show();
    m = snapshot();
    CHECK(m.raw[GB_ENGINE].status == GB_OFF && m.raw[GB_ENGINE].nrc == 0x31);
    CHECK(sim.directs == 1 && sim.defines == 1);
    CHECK(sim.asked[GB_POSITION] >= 18 && m.link == GB_LINK_OK);
    /* The reply bytes tell the refused definition (2C) from a refused read (22). */
    CHECK(logged("Engine rpm: off, NRC 31, reply 7F2C31"));
}

static void test_engine_bad_reply(void)
{
    GbModel m;
    reset(3000);
    sim.direct_short = 1;
    /* The direct read is answered, but too short: the dynamic DID is tried. */
    reader_show();
    m = snapshot();
    CHECK(m.engine_method == GB_ENGINE_DYNAMIC && m.raw[GB_ENGINE].status == GB_OK);
    CHECK(sim.directs == 1 && sim.defines == 1);
    CHECK(logged("direct read refused (bad reply)"));
}

static void test_egs_refusals(void)
{
    GbModel m;
    reset(16000);
    egs_did(EGS_DID_TIMES)->nrc = 0x31;
    egs_did(EGS_DID_KICKDOWN)->nrc = 0x22;
    egs_did(EGS_DID_OIL)->nrc = 0x12;
    reader_show();
    m = snapshot();
    CHECK(m.raw[GB_TIMES].status == GB_OFF && sim.asked[GB_TIMES] == 1);
    CHECK(m.raw[GB_OIL].status == GB_OFF && sim.asked[GB_OIL] == 1);
    CHECK(m.raw[GB_KICKDOWN].status == GB_NRC && m.raw[GB_KICKDOWN].nrc == 0x22);
    CHECK(sim.asked[GB_KICKDOWN] > 20);
    CHECK(m.raw[GB_ATF].status == GB_OK && sim.asked[GB_ATF] == 3);
    CHECK(m.link == GB_LINK_OK);
    CHECK(logged("Time D/S/M: off, NRC 31"));
    CHECK(logged("Kickdown: NRC 22"));
}

static void test_egs_silent(void)
{
    GbModel m;
    int rpm = 0;
    reset(30000);
    sim.egs_silent_from = 1;
    sim.egs_silent_to = 15000;
    reader_show();
    m = snapshot();
    /* Silent: one EGS read per cycle at 1000, 3600, 7140 and 13700; answering again from 20240. */
    CHECK(m.link == GB_LINK_OK && m.raw[GB_POSITION].status == GB_OK);
    CHECK(logged("link: gearbox not answering"));
    CHECK(logged("link: gearbox answering"));
    CHECK(gb_engine_rpm(&m, now, &rpm));
    CHECK(sim.asked[GB_POSITION] >= 42 && sim.asked[GB_POSITION] <= 45);
    /* A silent lever read ends the cycle: no EGS gear or speeds read after it. */
    CHECK(sim.silent_reads == 4);
    CHECK(sim.asked[GB_POSITION] - sim.asked[GB_SPEEDS] >= 4 && sim.asked[GB_POSITION] - sim.asked[GB_SPEEDS] <= 5);
    CHECK(sim.asked[GB_EGS_GEAR] == sim.asked[GB_SPEEDS]);
}

static void test_egs_silent_backoff(void)
{
    GbModel m;
    reset(13000);
    sim.egs_silent_from = 1;
    sim.egs_silent_to = 0xFFFFFFFFu;
    reader_show();
    m = snapshot();
    CHECK(m.link == GB_LINK_SILENT);
    CHECK(m.raw[GB_POSITION].status == GB_SILENT && m.raw[GB_SPEEDS].status == GB_NOT_ASKED);
    /* 1000: no answer in 1.5 s, the DDE reads, nap 1 s; 3600: nap 2 s; 7140: nap 5 s, cut by the end. */
    CHECK(sim.egs_queries == 3);
    CHECK(sim.asked[GB_ENGINE] == 3 && m.raw[GB_ENGINE].status == GB_OK);
}

static void test_no_car(void)
{
    GbModel m;
    reset(20000);
    sim.no_car_from = 1;
    sim.no_car_to = 9000;
    reader_show();
    m = snapshot();
    CHECK(logged("link: no connection to the car (reason 81 no car)"));
    CHECK(m.link == GB_LINK_OK && m.raw[GB_POSITION].status == GB_OK);
    /* While there is no car, one request per cycle: 1000, 2020, 4040; the car is back at 9060. */
    CHECK(sim.asked[GB_SPEEDS] >= 40);
    CHECK(sim.asked[GB_POSITION] - sim.asked[GB_SPEEDS] == 3);
}

static void test_no_service(void)
{
    GbModel m;
    GbFrame f;
    GbSession s;
    reset(5000);
    sim.no_service = 1;
    reader_show();
    m = snapshot();
    CHECK(m.link == GB_LINK_NO_SERVICE && m.raw[GB_POSITION].status == GB_NO_CAR);
    CHECK(sim.queries <= 4);
    gb_session_init(&s);
    gb_frame(&m, &s, now, &f);
    CHECK(!strcmp(f.status, "Diagnosis service missing"));
}

static void test_keep_and_pause(void)
{
    reset(60000);
    act(3000, ACT_HIDE);
    reader_show();
    CHECK(logged("reader: paused"));
    CHECK(!sh.running);
    CHECK(sim.last_query >= 3000u + READER_KEEP_MS - 300u && sim.last_query < 3000u + READER_KEEP_MS);
    CHECK(now < 3000u + READER_KEEP_MS + 300u);
    /* Shown again: a new job. */
    sim.end = now + 2000;
    reader_show();
    CHECK(sim.last_query >= sim.end - 300u);
}

static void test_reopen(void)
{
    GbModel m;
    reset(12000);
    sim.direct_nrc = 0x31;
    sim.define_nrc = 0x31;
    egs_did(EGS_DID_TIMES)->nrc = 0x31;
    act(3000, ACT_HIDE);
    act(5000, ACT_SHOW);
    reader_show();
    m = snapshot();
    /* The refused reads are tried again once the screen is back, the direct engine read too. */
    CHECK(sim.asked[GB_TIMES] == 2);
    CHECK(sim.directs == 2 && sim.defines == 2);
    CHECK(m.raw[GB_TIMES].status == GB_OFF && m.raw[GB_ENGINE].status == GB_OFF);
    CHECK(sim.asked[GB_ATF] == 3);
}

static void test_guesses(void)
{
    GbModel m;
    reset(9000);
    sim.dde_gear_int = GUESS_SILENT;
    sim.hu_gear = GUESS_REFUSED;
    egs_did(EGS_DID_POSITION)->nrc = 0x31;
    act(3000, ACT_HIDE);
    act(4000, ACT_SHOW);
    reader_show();
    m = snapshot();
    CHECK(sim.bad_steps == 0);
    /* The DDE answered the engine rpm in the same cycle: 564F alone is missing, for good. */
    CHECK(m.raw[GB_DDE_GEAR_INT].status == GB_OFF && sim.asked[GB_DDE_GEAR_INT] == 1);
    CHECK(logged("DDE gear int: no answer, not asked again"));
    CHECK(m.raw[GB_ENGINE].status == GB_OK && m.raw[GB_DDE_GEAR].status == GB_OK);
    /* Refused by CFW: off without touching the link, and asked again once the screen is back. */
    CHECK(m.raw[GB_HU_GEAR].status == GB_OFF && sim.asked[GB_HU_GEAR] == 2);
    CHECK(logged("CIC gear: refused by CFW (address not allowed)"));
    CHECK(m.link == GB_LINK_OK && !logged("link: diagnosis service missing"));
    /* Without DA27 the gear of the EGS and the speeds are still read and logged. */
    CHECK(m.raw[GB_POSITION].status == GB_OFF);
    CHECK(logged("gear: DA27 off DA2E 0004 turbine 2000"));

    reset(14000);
    sim.hu_gear = GUESS_SILENT;
    sim.dde_gear = GUESS_COUNT;
    act(3000, ACT_HIDE);
    act(4000, ACT_SHOW);
    reader_show();
    m = snapshot();
    /* Nothing else is asked of address 63: its silence turns the read off for the whole process. */
    CHECK(m.raw[GB_HU_GEAR].status == GB_OFF && sim.asked[GB_HU_GEAR] == 1);
    CHECK(logged("CIC gear: no answer, not asked again"));
    CHECK(m.link == GB_LINK_OK);
    /* A guess that changes on most reads is no longer logged after MUTE_READS reads. */
    CHECK(sim.asked[GB_DDE_GEAR] > MUTE_READS);
    CHECK(count_logged("probe: DDE gear ") == MUTE_READS);
    CHECK(logged("probe: DDE gear changed on 20 of 20 reads: no longer logged"));
}

static void test_scan(void)
{
    static const uint8_t constant[2] = {0x12, 0x34};
    GbModel m;
    unsigned k, once = 1;
    reset(75000);
    sim.schedule_from = 1000;
    egs_add(0xDA0E, 0, 2, constant);
    /* The car goes away while the scan is finding: the DID it was asking is asked again later. */
    sim.no_car_from = 6000;
    sim.no_car_to = 7000;
    act(2000, ACT_SCAN_START);
    act(70000, ACT_SCAN_STOP);
    reader_show();
    m = snapshot();
    CHECK(sim.bad_steps == 0);
    CHECK(logged("scan: start, EGS DIDs DA00 to DAFF without the 10 read anyway"));
    CHECK(logged("scan: DA0C found, 2 bytes 2005"));
    CHECK(logged("scan: DA61 no answer, asked again"));
    CHECK(logged("scan: DA61 no answer twice, skipped"));
    CHECK(logged("link: no connection to the car"));
    CHECK(logged(": 3 found, 1 without answer, 0 bad, 0 not kept; NRC 31 x242"));
    CHECK(logged("scan: watching 3 DIDs"));
    CHECK(logged("scan: DA0D changed on 19 of 20 reads: no longer asked"));
    /* Each DID once while finding, but the reads asked anyway; DA61 twice; the found ones again while watching,
     * the counter DA0D until it is muted. */
    for (k = 0; k < 256u; ++k) {
        unsigned did = 0xDA00u + k;
        if (read_index(EGS_ADDRESS, did) >= 0) once &= sim.scan_asked[k] == 0;
        else if (did == 0xDA61u) once &= sim.scan_asked[k] == 2;
        else if (did == 0xDA0Du) once &= sim.scan_asked[k] == SCAN_MUTE_READS;
        else if (did == 0xDA0Cu || did == 0xDA0Eu) once &= sim.scan_asked[k] > 100;
        else once &= sim.scan_asked[k] == 1;
    }
    CHECK(once);
    /* The gear changes value in DA0C byte 1 and in the DDE gear; nothing else follows the gear. */
    CHECK(m.scan.state == SCAN_STOPPED && m.scan.found == 3 && m.scan.watched == 2 && m.scan.rounds > 100);
    CHECK(m.scan.steady[0] > 0 && m.scan.steady[1] > 0 && m.scan.steady[2] > 0 && m.scan.steady[3] > 0);
    CHECK(m.scan.steady[4] == 0);
    CHECK(m.scan.cands == 2);
    CHECK(m.scan.cand[0].ecu == EGS_ADDRESS && m.scan.cand[0].did == 0xDA0C && m.scan.cand[0].byte == 1);
    CHECK(m.scan.cand[0].gears == 0x0F && m.scan.cand[0].misses == 0 && m.scan.cand[0].returns > 0);
    CHECK(m.scan.cand[1].ecu == GB_DDE && m.scan.cand[1].did == DDE_DID_ACTUAL_GEAR && m.scan.cand[1].byte == 0);
    CHECK(m.scan.cand[1].misses == 0 && m.scan.cand[1].samples < m.scan.cand[0].samples);
    /* 5881 is read from the start; DA0C only from the scan, so 5881 is the first to show. */
    CHECK(logged("cand: 1. 12 5881 byte 0: 1=01 2=02 3=03 4=--"));
    CHECK(logged("scan: stopped after "));
    CHECK(logged("scan: final: 1. 18 DA0C byte 1: 1=05 2=06 3=07 4=08 5=-- 6=-- 7=-- 8=--  ok "));
    CHECK(logged("scan: final: 2. 12 5881 byte 0: 1=01 2=02 3=03 4=04 5=--"));
    /* A change of a found DID is logged with the gear of the speeds; a DID that never changes only when found. */
    CHECK(logged("scan: DA0C 2008 t "));
    CHECK(count_logged("scan: DA0E ") == 1);
    /* No more scan reads once stopped. */
    CHECK(sim.last_scan >= 69000u && sim.last_scan < 70600u);
    CHECK(log_count < LOG_MAX);
    /* The gear of the EGS is matched against the ratio; the engine rpm of the EGS is not a gear. */
    {
        unsigned gear = 0, engine = 0;
        for (k = 0; k < hunt.match.count; ++k) {
            gear += hunt.match.slot[k].did == EGS_DID_GEAR;
            engine += hunt.match.slot[k].did == EGS_DID_ENGINE;
        }
        CHECK(gear == 1 && engine == 0);
    }
}

/* A buffer of 2 n + 1 holds all n bytes; a shorter one holds whole bytes only. */
static void test_hex(void)
{
    static const uint8_t b[MATCH_BYTES] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    char full[2 * MATCH_BYTES + 1], part[6];
    hex(b, MATCH_BYTES, full, sizeof full);
    CHECK(!strcmp(full, "0123456789ABCDEF"));
    hex(b, MATCH_BYTES, part, sizeof part);
    CHECK(!strcmp(part, "0123"));
}

int main(void)
{
    test_hex();
    test_normal();
    test_engine_dynamic();
    test_engine_redefine();
    test_engine_define_refused();
    test_engine_bad_reply();
    test_egs_refusals();
    test_egs_silent();
    test_egs_silent_backoff();
    test_no_car();
    test_no_service();
    test_keep_and_pause();
    test_reopen();
    test_guesses();
    test_scan();
    printf("reader: %u checks, %u failed\n", checks, failures);
    return failures != 0;
}
