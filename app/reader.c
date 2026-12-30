#include "reader.h"

#include <cicfw/app.h>
#include <stdio.h>
#include <string.h>

#include "egs.h"

#define TIMEOUT_MS 1500u
#define CYCLE_MS 250u           /* shortest cycle: the service is shared with other apps */
#define SLICE_MS 100u
#define LOG_CHANGES_MAX 400u    /* status changes logged per process */
#define LOG_SELECTOR_MAX 300u   /* selector lines logged per process */
#define LOG_HEX_MAX 24u

enum { ASK_ANSWER, ASK_SILENT, ASK_ABORT };

static const uint32_t backoff_ms[] = {1000u, 2000u, 5000u};
#define BACKOFF_STEPS (sizeof backoff_ms / sizeof backoff_ms[0])

/* Order of the reads within a cycle: what the gear needs comes first. */
static const uint8_t order[GB_READS] = {GB_SELECTOR, GB_SPEEDS, GB_LOCKUP, GB_ENGINE, GB_KICKDOWN,
                                        GB_BRAKE,    GB_ATF,    GB_OIL,    GB_TIMES};

/* Shared with the app thread, under cfw_lock. */
static struct {
    GbModel model;
    int want, running;
    uint32_t hidden_ms;
    unsigned shown;             /* bumps each time the full screen appears */
} sh;

/* Owned by the job. */
static struct Job {
    GbModel m;
    unsigned shown, cycle, backoff;
    uint8_t asked[GB_READS];    /* asked since the full screen appeared */
    uint8_t defined;            /* the dynamic DID holds the engine rpm */
    uint8_t answered, silent, abort_link;
    uint8_t selector[2], have_selector;
    CfwCarReply reply;
} job;

/* For the whole process. */
static struct {
    uint8_t first[GB_READS];
    unsigned changes, selectors;
} told;

static void hex(const uint8_t *b, unsigned size, char *out, unsigned cap)
{
    unsigned i, at = 0;
    out[0] = 0;
    for (i = 0; i < size && at + 3 < cap; ++i) at += (unsigned)snprintf(out + at, cap - at, "%02X", b[i]);
}

static void publish(const struct Job *j)
{
    cfw_lock();
    sh.model = j->m;
    cfw_unlock();
}

static int due(const struct Job *j, unsigned i, uint32_t now)
{
    const GbRaw *r = &j->m.raw[i];
    if (r->status == GB_OFF) return 0;
    if (!j->asked[i]) return 1;
    switch (gb_reads[i].period) {
    case GB_ALTERNATE: return j->cycle & 1u;
    case GB_SLOW: return (uint32_t)(now - r->asked_ms) >= GB_SLOW_PERIOD_MS;
    case GB_RARE: return (uint32_t)(now - r->asked_ms) >= GB_RARE_PERIOD_MS;
    default: return 1;
    }
}

static void log_change(unsigned i, const GbRaw *r, unsigned old_status, unsigned old_nrc, const CfwCarReply *reply)
{
    char text[24], bytes[2 * LOG_HEX_MAX + 1];
    if (r->status == old_status && r->nrc == old_nrc) return;
    if (told.changes == LOG_CHANGES_MAX) {
        cfw_log("log: further changes of the reads are not logged");
        ++told.changes;
    }
    if (told.changes > LOG_CHANGES_MAX) return;
    ++told.changes;
    gb_status_text(r->status, r->nrc, text, sizeof text);
    if (r->status == GB_BAD) {
        hex(reply->bytes, reply->size < LOG_HEX_MAX ? reply->size : LOG_HEX_MAX, bytes, sizeof bytes);
        cfw_log("%s: %s, %lu bytes %s", gb_reads[i].name, text, (unsigned long)reply->size, bytes);
    } else {
        cfw_log("%s: %s", gb_reads[i].name, text);
    }
}

static void log_first(unsigned i, const uint8_t *request, unsigned size, const CfwCarReply *reply)
{
    char req[16], bytes[2 * LOG_HEX_MAX + 1];
    if (told.first[i]) return;
    told.first[i] = 1;
    hex(request, size, req, sizeof req);
    hex(reply->bytes, reply->size < LOG_HEX_MAX ? reply->size : LOG_HEX_MAX, bytes, sizeof bytes);
    cfw_log("%s: %02X %s -> %s", gb_reads[i].name, gb_reads[i].ecu & 0xFFu, req, bytes);
}

static void set_link(struct Job *j, unsigned link, const CfwCarReply *reply)
{
    static const char *const text[] = {"starting", "gearbox answering", "gearbox not answering",
                                       "no connection to the car", "diagnosis service missing"};
    if (j->m.link == link) return;
    j->m.link = (uint8_t)link;
    if (reply && link >= GB_LINK_NO_CAR)
        cfw_log("link: %s (reason %02lX %.*s)", text[link], (unsigned long)reply->nrc,
                (int)(reply->size < 80u ? reply->size : 80u), (const char *)reply->bytes);
    else
        cfw_log("link: %s", text[link]);
}

static unsigned did_of(const uint8_t *b)
{
    return (unsigned)b[1] << 8 | b[2];
}

/* One read, with at most one more try for the engine rpm when its method changes. */
static int ask(struct Job *j, unsigned i)
{
    const GbReadInfo *info = &gb_reads[i];
    GbRaw *r = &j->m.raw[i];
    CfwCarReply *reply = &j->reply;
    unsigned old_status = r->status, old_nrc = r->nrc, tries;
    int outcome = ASK_ANSWER;

    for (tries = 0; tries < 2; ++tries) {
        uint8_t direct[3], clear[4], define[8], read[3];
        CfwCarStep steps[CFW_CAR_STEPS_MAX];
        const uint8_t *request = direct;
        unsigned count = 0, expect = info->did, dynamic = i == GB_ENGINE && j->m.engine_method == GB_ENGINE_DYNAMIC;
        uint32_t now;
        int rc, retry = 0;

        direct[0] = 0x22;
        direct[1] = (uint8_t)(info->did >> 8);
        direct[2] = (uint8_t)info->did;
        if (dynamic) {
            expect = GB_DYNAMIC_DID;
            clear[0] = define[0] = 0x2C;
            clear[1] = 0x03;
            define[1] = 0x01;
            clear[2] = define[2] = read[1] = (uint8_t)(GB_DYNAMIC_DID >> 8);
            clear[3] = define[3] = read[2] = (uint8_t)GB_DYNAMIC_DID;
            define[4] = direct[1];
            define[5] = direct[2];
            define[6] = 0x01; /* from the first data byte */
            define[7] = 0x02; /* two bytes */
            read[0] = 0x22;
            if (!j->defined) {
                steps[count].bytes = clear;
                steps[count++].size = sizeof clear;
                steps[count].bytes = define;
                steps[count++].size = sizeof define;
            }
            request = read;
        }
        steps[count].bytes = request;
        steps[count++].size = 3;

        reply->size = reply->nrc = 0;
        rc = cfw_car_query(info->ecu, steps, count, 0, TIMEOUT_MS, reply);
        now = cfw_time_ms();
        r->asked_ms = now;
        j->asked[i] = 1;

        if (rc == 0) {
            if (reply->size >= 3u + info->size && reply->bytes[0] == 0x62 && did_of(reply->bytes) == expect) {
                unsigned size = reply->size - 3u;
                if (size > GB_DATA_MAX) size = GB_DATA_MAX;
                memcpy(r->data, reply->bytes + 3, size);
                r->size = (uint8_t)size;
                r->have = 1;
                r->ok_ms = now;
                ++r->ok;
                r->status = GB_OK;
                r->nrc = 0;
                if (dynamic) j->defined = 1;
                log_first(i, request, 3, reply);
            } else {
                ++r->fail;
                r->status = GB_BAD;
                r->nrc = 0;
                if (dynamic) j->defined = 0;
                else if (i == GB_ENGINE) retry = 1;
            }
            if (info->ecu == EGS_ADDRESS) j->answered = 1;
        } else if (rc == 1) {
            ++r->fail;
            r->nrc = (uint8_t)reply->nrc;
            r->status = gb_unsupported(reply->nrc) ? GB_OFF : GB_NRC;
            if (i == GB_ENGINE) {
                if (!dynamic && gb_unsupported(reply->nrc)) {
                    retry = 1;
                } else if (dynamic && j->defined && reply->nrc == 0x31u) {
                    j->defined = 0; /* lost, or redefined by another client */
                    r->status = GB_NRC;
                    retry = 1;
                } else if (dynamic && !j->defined) {
                    r->status = GB_OFF; /* the definition itself was refused */
                }
            }
            if (info->ecu == EGS_ADDRESS) j->answered = 1;
        } else if (rc == 2) {
            ++r->fail;
            r->status = GB_SILENT;
            if (dynamic) j->defined = 0; /* the DDE may have restarted: its dynamic DIDs are gone */
            outcome = ASK_SILENT;
        } else {
            ++r->fail;
            if (dynamic) j->defined = 0;
            if (reply->nrc == CFW_CAR_NO_SERVICE || reply->nrc >= CFW_CAR_OPEN) {
                r->status = GB_NO_CAR;
                j->abort_link = reply->nrc == CFW_CAR_NO_SERVICE ? GB_LINK_NO_SERVICE : GB_LINK_NO_CAR;
                outcome = ASK_ABORT;
            } else {
                r->status = GB_SILENT; /* a MOST error or a lost connection: this request only */
            }
        }

        if (retry && tries == 0 && !dynamic) {
            j->m.engine_method = GB_ENGINE_DYNAMIC;
            j->defined = 0;
            cfw_log("Engine rpm: direct read refused (%s), now dynamic DID %04X",
                    r->status == GB_BAD ? "bad reply" : "NRC", GB_DYNAMIC_DID);
            continue;
        }
        if (retry && tries == 0) continue;
        break;
    }
    log_change(i, r, old_status, old_nrc, reply);
    publish(j);
    return outcome;
}

static void log_selector(struct Job *j, uint32_t now)
{
    const GbRaw *s = &j->m.raw[GB_SELECTOR];
    int turbine, output;
    if (s->status != GB_OK || s->size < 2) return;
    if (j->have_selector && !memcmp(j->selector, s->data, 2)) return;
    memcpy(j->selector, s->data, 2);
    j->have_selector = 1;
    if (told.selectors >= LOG_SELECTOR_MAX) return;
    ++told.selectors;
    if (gb_speeds(&j->m, now, &turbine, &output)) {
        unsigned ratio = gb_ratio_x1000(turbine, output);
        cfw_log("sel: %02X %02X turbine %d output %d ratio %u.%03u gear %u", s->data[0], s->data[1], turbine, output,
                ratio / 1000u, ratio % 1000u, gb_gear_of(turbine, output));
    } else {
        cfw_log("sel: %02X %02X no speeds", s->data[0], s->data[1]);
    }
}

/* 1 when the gearbox answered. */
static int cycle(struct Job *j)
{
    unsigned n, link;
    int egs_silent = 0;
    ++j->cycle;
    j->answered = j->silent = j->abort_link = 0;
    for (n = 0; n < GB_READS; ++n) {
        unsigned i = order[n];
        int outcome;
        if (cfw_job_cancelled()) return 0;
        if (!due(j, i, cfw_time_ms())) continue;
        if (gb_reads[i].ecu == EGS_ADDRESS && egs_silent) continue;
        outcome = ask(j, i);
        if (outcome == ASK_ABORT) break;
        if (outcome == ASK_SILENT && gb_reads[i].ecu == EGS_ADDRESS) egs_silent = 1;
    }
    if (j->answered) link = GB_LINK_OK;
    else if (j->abort_link) link = j->abort_link;
    else if (egs_silent) link = GB_LINK_SILENT;
    else link = j->m.link;
    set_link(j, link, j->abort_link ? &j->reply : 0);
    log_selector(j, cfw_time_ms());
    publish(j);
    return link == GB_LINK_OK;
}

/* Sleeps ms, or less when the app ends or the full screen appears again. */
static void nap(const struct Job *j, uint32_t ms)
{
    uint32_t start = cfw_time_ms();
    for (;;) {
        uint32_t spent = cfw_time_ms() - start;
        unsigned shown;
        if (spent >= ms || cfw_job_cancelled()) return;
        cfw_lock();
        shown = sh.shown;
        cfw_unlock();
        if (shown != j->shown) return;
        cfw_sleep_ms(ms - spent < SLICE_MS ? ms - spent : SLICE_MS);
    }
}

/* The full screen appeared: refused reads are tried again, the rare ones are due. */
static void reopen(struct Job *j, unsigned shown)
{
    unsigned i;
    j->shown = shown;
    for (i = 0; i < GB_READS; ++i) {
        if (j->m.raw[i].status == GB_OFF) j->m.raw[i].status = GB_NOT_ASKED;
        j->asked[i] = 0;
    }
    j->m.engine_method = GB_ENGINE_DIRECT;
    j->defined = 0;
    j->backoff = 0;
    j->have_selector = 0;
    publish(j);
}

static void work(void *arg)
{
    struct Job *j = &job;
    (void)arg;
    memset(j, 0, sizeof *j);
    cfw_lock();
    j->m = sh.model;
    j->shown = sh.shown - 1u;
    cfw_unlock();
    cfw_log("reader: started");
    while (!cfw_job_cancelled()) {
        unsigned shown;
        uint32_t start, spent;
        int go;
        cfw_lock();
        start = cfw_time_ms(); /* under the lock: hidden_ms is never later than start */
        go = sh.want || (uint32_t)(start - sh.hidden_ms) < READER_KEEP_MS;
        if (!go) sh.running = 0;
        shown = sh.shown;
        cfw_unlock();
        if (!go) {
            cfw_log("reader: paused");
            return;
        }
        if (shown != j->shown) reopen(j, shown);
        if (cycle(j)) {
            j->backoff = 0;
            spent = cfw_time_ms() - start;
            if (spent < CYCLE_MS) nap(j, CYCLE_MS - spent);
        } else {
            nap(j, backoff_ms[j->backoff < BACKOFF_STEPS ? j->backoff : BACKOFF_STEPS - 1u]);
            if (j->backoff < BACKOFF_STEPS) ++j->backoff;
        }
    }
    cfw_lock();
    sh.running = 0;
    cfw_unlock();
}

void reader_show(void)
{
    int start;
    cfw_lock();
    sh.want = 1;
    ++sh.shown;
    start = !sh.running;
    if (start) sh.running = 1;
    cfw_unlock();
    if (start && cfw_job(work, 0, 0)) {
        cfw_lock();
        sh.running = 0;
        cfw_unlock();
        cfw_log("reader: the job could not start");
    }
}

void reader_hide(void)
{
    cfw_lock();
    sh.want = 0;
    sh.hidden_ms = cfw_time_ms();
    cfw_unlock();
}

void reader_snapshot(GbModel *out)
{
    cfw_lock();
    *out = sh.model;
    cfw_unlock();
}
