/* Host test of app/reader.c: the job runs against a simulated gearbox (EGS) and engine (DDE), with a fake clock and
 * stubs of the CFW services. reader.c is included to reset its state between scenarios.
 * gcc -std=gnu99 -Wall -Wextra -I<SDK>/include -Iapp tests/test_reader.c app/gearbox.c */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "reader.c"

#define LATENCY_MS 20u
#define LOG_MAX 300

static unsigned checks, failures;
#define CHECK(cond) do { ++checks; if (!(cond)) { ++failures; printf("%s:%d: FAILED %s\n", __FILE__, __LINE__, #cond); } } while (0)

enum { ACT_HIDE, ACT_SHOW, ACT_STEAL };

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
    EgsDid egs[GB_READS];
    unsigned egs_count;
    uint32_t egs_silent_from, egs_silent_to;
    uint32_t no_car_from, no_car_to;
    int no_service;
    uint8_t direct_nrc;        /* DDE refuses 22 5955 */
    int direct_short;          /* DDE answers 22 5955 with one byte */
    uint8_t define_nrc;        /* DDE refuses 2C 01 */
    int defined;               /* F304 holds 5955 */
    Action actions[8];
    unsigned action_count;
    uint32_t end;
    /* what the reader did */
    unsigned queries, egs_queries, defines, clears, directs, dynamic_reads, bad_steps;
    unsigned engine_nrc_seen;  /* cycles that began with a refused engine read on screen */
    unsigned asked[GB_READS];
    uint32_t last_query;
} sim;

static uint32_t now;
static char logs[LOG_MAX][160];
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
        else sim.defined = 0;
    }
}

/* ---- stubs of the CFW services ---- */

void cfw_log(const char *format, ...)
{
    va_list ap;
    if (log_count == LOG_MAX) return;
    va_start(ap, format);
    vsnprintf(logs[log_count++], sizeof logs[0], format, ap);
    va_end(ap);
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

static int egs(const CfwCarStep *steps, unsigned count, uint32_t timeout, CfwCarReply *reply)
{
    const uint8_t *r = steps[0].bytes;
    unsigned did, i;
    ++sim.egs_queries;
    if (count != 1 || steps[0].size != 3 || r[0] != 0x22) ++sim.bad_steps;
    if (r[1] == (EGS_DID_SELECTOR >> 8) && r[2] == (EGS_DID_SELECTOR & 0xFFu) && sh.model.raw[GB_ENGINE].status == GB_NRC)
        ++sim.engine_nrc_seen;
    if (in(sim.egs_silent_from, sim.egs_silent_to)) {
        now += timeout;
        return 2;
    }
    did = (unsigned)r[1] << 8 | r[2];
    for (i = 0; i < sim.egs_count; ++i) {
        const EgsDid *e = &sim.egs[i];
        if (e->did != did) continue;
        if (e->nrc) return negative(reply, 0x22, e->nrc);
        return positive(reply, did, e->data, e->size);
    }
    return negative(reply, 0x22, 0x31);
}

/* Like the CFW service: a refused clear goes on to the next step, any other refusal ends the sequence. */
static int dde(const CfwCarStep *steps, unsigned count, CfwCarReply *reply)
{
    static const uint8_t rpm[2] = {0x0C, 0x80}; /* 1600 rpm */
    unsigned i;
    int rc = 0;
    for (i = 0; i < count; ++i) {
        const uint8_t *r = steps[i].bytes;
        unsigned n = steps[i].size;
        reply->nrc = 0;
        if (n == 4 && r[0] == 0x2C && r[1] == 0x03 && r[2] == 0xF3 && r[3] == 0x04) {
            ++sim.clears;
            sim.defined = 0;
            reply->bytes[0] = 0x6C;
            reply->size = 1;
            rc = 0;
            continue;
        }
        if (n == 8 && r[0] == 0x2C && r[1] == 0x01 && r[2] == 0xF3 && r[3] == 0x04 && r[4] == 0x59 && r[5] == 0x55 &&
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
        if (n == 3 && r[0] == 0x22 && r[1] == 0xF3 && r[2] == 0x04) {
            ++sim.dynamic_reads;
            if (!sim.defined) return negative(reply, 0x22, 0x31);
            rc = positive(reply, 0xF304, rpm, 2);
            continue;
        }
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
    else if (ecu == GB_DDE) rc = dde(steps, count, reply);
    else rc = 2;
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
    static const uint8_t selector[2] = {0x05, 0x03}, speeds[4] = {0x07, 0xD0, 0x04, 0xB0}, two[2] = {0x00, 0x03},
                         temp[2] = {0x00, 0x76}, times[12] = {0, 0, 0, 60, 0, 0, 0, 30, 0, 0, 0, 10};
    memset(&sim, 0, sizeof sim);
    memset(&sh, 0, sizeof sh);
    memset(&job, 0, sizeof job);
    memset(&told, 0, sizeof told);
    memset(logs, 0, sizeof logs);
    log_count = 0;
    now = 1000;
    sim.end = end;
    egs_add(EGS_DID_SELECTOR, 0, 2, selector);
    egs_add(EGS_DID_SPEEDS, 0, 4, speeds);
    egs_add(EGS_DID_LOCKUP, 0, 2, two);
    egs_add(EGS_DID_KICKDOWN, 0, 2, two);
    egs_add(EGS_DID_BRAKE, 0, 2, two);
    egs_add(EGS_DID_ATF, 0, 2, temp);
    egs_add(EGS_DID_OIL, 0, 2, temp);
    egs_add(EGS_DID_TIMES, 0, 12, times);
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
    CHECK(sim.asked[GB_SELECTOR] >= 38 && sim.asked[GB_SELECTOR] <= 41);
    CHECK(sim.asked[GB_ENGINE] == sim.asked[GB_SELECTOR]);
    CHECK(sim.asked[GB_KICKDOWN] * 2u + 1u >= sim.asked[GB_SELECTOR] && sim.asked[GB_KICKDOWN] * 2u <= sim.asked[GB_SELECTOR] + 1u);
    CHECK(sim.asked[GB_ATF] == 2 && sim.asked[GB_OIL] == 2);
    CHECK(sim.asked[GB_TIMES] == 1);
    CHECK(sim.defines == 0 && sim.directs == sim.asked[GB_ENGINE]);
    CHECK(logged("reader: started"));
    CHECK(logged("Selector: 18 22DA2E -> 62DA2E0503"));
    CHECK(logged("Engine rpm: 12 225955 -> 6259550C80"));
    CHECK(logged("link: gearbox answering"));
    CHECK(logged("sel: 05 03 turbine 2000 output 1200 ratio 1.667 gear 4"));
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
    CHECK(logged("now dynamic DID F304"));
    CHECK(logged("Engine rpm: 12 22F304 -> 62F3040C80"));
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
    CHECK(sim.asked[GB_SELECTOR] >= 18 && m.link == GB_LINK_OK);
    CHECK(logged("Engine rpm: off, NRC 31"));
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
    /* Silent: one EGS read per cycle at 1000, 3540, 7080 and 13620; answering again from 20160. */
    CHECK(m.link == GB_LINK_OK && m.raw[GB_SELECTOR].status == GB_OK);
    CHECK(logged("link: gearbox not answering"));
    CHECK(logged("link: gearbox answering"));
    CHECK(gb_engine_rpm(&m, now, &rpm));
    CHECK(sim.asked[GB_SELECTOR] >= 42 && sim.asked[GB_SELECTOR] <= 45);
    CHECK(sim.asked[GB_SELECTOR] - sim.asked[GB_SPEEDS] == 4);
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
    CHECK(m.raw[GB_SELECTOR].status == GB_SILENT && m.raw[GB_SPEEDS].status == GB_NOT_ASKED);
    /* 1000: no answer in 1.5 s, engine, nap 1 s; 3540: nap 2 s; 7080: nap 5 s, cut by the end. */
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
    CHECK(m.link == GB_LINK_OK && m.raw[GB_SELECTOR].status == GB_OK);
    /* While there is no car, one request per cycle: 1000, 2020, 4040; the car is back at 9060. */
    CHECK(sim.asked[GB_SPEEDS] >= 40);
    CHECK(sim.asked[GB_SELECTOR] - sim.asked[GB_SPEEDS] == 3);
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
    CHECK(m.link == GB_LINK_NO_SERVICE && m.raw[GB_SELECTOR].status == GB_NO_CAR);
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

int main(void)
{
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
    printf("reader: %u checks, %u failed\n", checks, failures);
    return failures != 0;
}
