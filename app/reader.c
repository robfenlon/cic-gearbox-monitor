#include "reader.h"

#include <cicfw/app.h>
#include <stdio.h>
#include <string.h>

#include "egs.h"

#define TIMEOUT_MS 1500u
#define CYCLE_MS 250u           /* shortest cycle: the service is shared with other apps */
#define SLICE_MS 100u
#define LOG_CHANGES_MAX 600u    /* status changes logged per process */
#define LOG_GEAR_MAX 300u       /* gear: lines per process */
#define LOG_PROBE_MAX 600u      /* probe: lines per process */
#define LOG_TRACE_MAX 3000u     /* trace: lines per process */
#define LOG_SCAN_MAX 3000u      /* scan: lines about single DIDs, per process */
#define LOG_HEX_MAX 24u
#define TRACE_MIN_MS 1000u      /* at most one trace line a second */
#define TRACE_BEAT_MS 10000u    /* and one at least every 10 s, even without a change */
#define MUTE_READS 20u          /* a probe that changes on most of this many reads is not logged further */
#define STEADY_MS 1000u         /* the ratio stays on one gear this long before samples count */
#define PENDING_MAX 32u
#define SCAN_FIND_STEP 8u       /* scan reads per cycle while finding */
#define SCAN_WATCH_STEP 4u      /* and while watching */

enum { ASK_ANSWER, ASK_SILENT, ASK_ABORT };
enum { ECU_EGS = 1, ECU_DDE = 2, ECU_HU = 4, ECU_OTHER = 8 };
enum { CMD_NONE, CMD_START, CMD_STOP };

static const uint32_t backoff_ms[] = {1000u, 2000u, 5000u};
#define BACKOFF_STEPS (sizeof backoff_ms / sizeof backoff_ms[0])

/* Order of the reads within a cycle: what the gear needs comes first, the guesses last. */
static const uint8_t order[GB_READS] = {GB_POSITION, GB_EGS_GEAR, GB_SPEEDS, GB_LOCKUP,    GB_ENGINE,
                                        GB_EGS_ENGINE, GB_KICKDOWN, GB_BRAKE, GB_ATF,     GB_OIL,
                                        GB_TIMES,    GB_EGS_IDENT, GB_DDE_GEAR, GB_DDE_GEAR_INT, GB_HU_GEAR};

static const char *const period_name[] = {"every cycle", "every second cycle", "every 5 s", "every 60 s", "once"};
static const char *const scan_state_name[] = {"idle", "find", "watch", "stop"};

/* Shared with the app thread, under cfw_lock. */
static struct {
    GbModel model;
    int want, running;
    uint32_t hidden_ms;
    unsigned shown;             /* bumps each time the full screen appears */
    unsigned command;           /* CMD_*: from reader_scan, taken by the job */
} sh;

/* Owned by the job. */
static struct Job {
    GbModel m;
    unsigned shown, cycle, backoff;
    uint8_t asked[GB_READS];    /* asked since the full screen appeared */
    uint8_t defined;            /* the dynamic DID holds the engine rpm */
    uint8_t answered, abort_link, speeds_asked;
    uint8_t answered_ecu, silent_ecu; /* ECU_* bits, this cycle */
    char lever[40];             /* DA27 and DA2E as last logged */
    CfwCarReply reply;
} job;

/* A reply that waits for the next speed reply before it counts for the gear it was read in. */
typedef struct Pending {
    uint8_t ecu, gear, size;
    uint16_t did;
    uint8_t data[MATCH_BYTES];
} Pending;

/* The search for a gear byte. Owned by the job, kept while the app runs. */
static struct {
    int ready;
    Match match;
    unsigned fixed;             /* slots of the reads of gb_reads; the scan adds its own after these */
    Scan scan;
    uint32_t scan_ms;           /* start of the scan */
    Pending pending[PENDING_MAX];
    unsigned pendings;
    unsigned ratio_gear, stable; /* gear of the last speed reply; the same once held STEADY_MS, else 0 */
    uint32_t ratio_since;
    uint16_t steady[MATCH_GEARS];
    MatchCand cand[GB_CANDIDATES];
    unsigned cands;
} hunt;

/* For the whole process. */
static struct {
    uint8_t first[GB_READS], gone[GB_READS], listed;
    unsigned changes, gears, probes, traces, scans;
    uint8_t probe_size[GB_READS], probe_muted[GB_READS];
    uint8_t probe_last[GB_READS][MATCH_BYTES];
    uint16_t probe_reads[GB_READS], probe_changes[GB_READS];
    char trace[400];
    uint32_t trace_ms;
    uint8_t traced;
} told;

static void hex(const uint8_t *b, unsigned size, char *out, unsigned cap)
{
    unsigned i, at = 0;
    out[0] = 0;
    for (i = 0; i < size && at + 2 < cap; ++i) at += (unsigned)snprintf(out + at, cap - at, "%02X", b[i]);
}

/* 1 while the count of lines is below max; one line says when it is reached. */
static int capped(unsigned *count, unsigned max, const char *what)
{
    if (*count > max) return 0;
    if (*count == max) {
        cfw_log("%s: further lines are not logged", what);
        ++*count;
        return 0;
    }
    ++*count;
    return 1;
}

static unsigned ecu_bit(unsigned ecu)
{
    if (ecu == EGS_ADDRESS) return ECU_EGS;
    if (ecu == GB_DDE) return ECU_DDE;
    if (ecu == HU_ADDRESS) return ECU_HU;
    return ECU_OTHER;
}

/* Another read that is not a guess goes to the same control unit. */
static int has_other(unsigned i)
{
    unsigned k;
    for (k = 0; k < GB_READS; ++k)
        if (k != i && !gb_reads[k].probe && gb_reads[k].ecu == gb_reads[i].ecu) return 1;
    return 0;
}

static unsigned did_of(const uint8_t *b)
{
    return (unsigned)b[1] << 8 | b[2];
}

/* The search for a gear byte follows every read but the speeds it is measured by, the two engine rpms and the
 * identification. */
static int matched(unsigned i)
{
    return i != GB_SPEEDS && i != GB_ENGINE && i != GB_EGS_ENGINE && i != GB_EGS_IDENT;
}

static void scan_info(GbScanInfo *s)
{
    s->state = hunt.scan.state;
    s->next = hunt.scan.state == SCAN_FIND ? hunt.scan.next : 0;
    s->found = (uint16_t)hunt.scan.count;
    s->watched = (uint16_t)scan_watched(&hunt.scan);
    s->rounds = hunt.scan.rounds;
    memcpy(s->steady, hunt.steady, sizeof s->steady);
    s->cands = (uint8_t)hunt.cands;
    memcpy(s->cand, hunt.cand, sizeof s->cand);
}

static void publish(struct Job *j)
{
    scan_info(&j->m.scan);
    cfw_lock();
    sh.model = j->m;
    cfw_unlock();
}

static int due(const struct Job *j, unsigned i, uint32_t now)
{
    const GbRaw *r = &j->m.raw[i];
    if (r->status == GB_OFF) return 0;
    if (gb_reads[i].period == GB_ONCE) {
        if (r->have) return 0;
        return !j->asked[i] || (uint32_t)(now - r->asked_ms) >= GB_ONCE_RETRY_MS;
    }
    if (!j->asked[i]) return 1;
    switch (gb_reads[i].period) {
    case GB_ALTERNATE: return j->cycle & 1u;
    case GB_SLOW: return (uint32_t)(now - r->asked_ms) >= GB_SLOW_PERIOD_MS;
    case GB_RARE: return (uint32_t)(now - r->asked_ms) >= GB_RARE_PERIOD_MS;
    default: return 1;
    }
}

/* A read as a short field of the log: its data in hex, or n31, sil, bad, off, nc, --. */
static void brief(const struct Job *j, unsigned i, char *out, unsigned cap)
{
    const GbRaw *r = &j->m.raw[i];
    unsigned need = gb_reads[i].size;
    switch (r->status) {
    case GB_OK: hex(r->data, r->size < need ? r->size : need, out, cap); break;
    case GB_NRC: snprintf(out, cap, "n%02X", r->nrc & 0xFFu); break;
    case GB_SILENT: snprintf(out, cap, "sil"); break;
    case GB_BAD: snprintf(out, cap, "bad"); break;
    case GB_OFF: snprintf(out, cap, "off"); break;
    case GB_NO_CAR: snprintf(out, cap, "nc"); break;
    default: snprintf(out, cap, "--"); break;
    }
}

static void lever_text(const struct Job *j, char *out, unsigned cap)
{
    char pos[12], gear[12];
    brief(j, GB_POSITION, pos, sizeof pos);
    brief(j, GB_EGS_GEAR, gear, sizeof gear);
    snprintf(out, cap, "pos %s da2e %s", pos, gear);
}

static void log_list(void)
{
    unsigned i;
    if (told.listed) return;
    told.listed = 1;
    for (i = 0; i < GB_READS; ++i)
        cfw_log("read: %s, %02X 22 %04X, %u bytes, %s%s", gb_reads[i].name, gb_reads[i].ecu & 0xFFu,
                gb_reads[i].did & 0xFFFFu, gb_reads[i].size & 0xFFu, period_name[gb_reads[i].period],
                gb_reads[i].probe ? ", guess" : "");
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
    } else if (r->nrc && reply->size) {
        /* 7F and the service refused: for the engine rpm, 2C is the definition and 22 the read. */
        hex(reply->bytes, reply->size < LOG_HEX_MAX ? reply->size : LOG_HEX_MAX, bytes, sizeof bytes);
        cfw_log("%s: %s, reply %s", gb_reads[i].name, text, bytes);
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

/* A guess changed value: logged with the gear of the speeds and the lever, until it changes on most reads. */
static void log_probe(const struct Job *j, unsigned i, uint32_t now)
{
    const GbRaw *r = &j->m.raw[i];
    unsigned n = r->size < MATCH_BYTES ? r->size : MATCH_BYTES;
    char data[2 * MATCH_BYTES + 1], lever[40];
    if (told.probe_muted[i]) return;
    if (told.probe_reads[i] < 0xFFFFu) ++told.probe_reads[i];
    if (told.probe_size[i] == n && !memcmp(told.probe_last[i], r->data, n)) return;
    if (told.probe_changes[i] < 0xFFFFu) ++told.probe_changes[i];
    memcpy(told.probe_last[i], r->data, n);
    told.probe_size[i] = (uint8_t)n;
    if (told.probe_reads[i] >= MUTE_READS && (uint32_t)told.probe_changes[i] * 2u > told.probe_reads[i]) {
        told.probe_muted[i] = 1;
        cfw_log("probe: %s changed on %u of %u reads: no longer logged", gb_reads[i].name,
                (unsigned)told.probe_changes[i], (unsigned)told.probe_reads[i]);
        return;
    }
    if (!capped(&told.probes, LOG_PROBE_MAX, "probe")) return;
    hex(r->data, n, data, sizeof data);
    lever_text(j, lever, sizeof lever);
    cfw_log("probe: %s %s t %lu ratio gear %u steady %u %s", gb_reads[i].name, data, (unsigned long)now,
            hunt.ratio_gear, hunt.stable, lever);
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

/* ---- gear byte search ---- */

static int same_cand(const MatchCand *a, const MatchCand *b)
{
    return a->ecu == b->ecu && a->did == b->did && a->byte == b->byte && a->gears == b->gears &&
           (a->returns > 0) == (b->returns > 0);
}

static void log_cands(const char *prefix)
{
    char text[100];
    unsigned i;
    if (!hunt.cands) {
        cfw_log("%s: no byte follows the gear", prefix);
        return;
    }
    for (i = 0; i < hunt.cands; ++i) {
        gb_candidate_text(&hunt.cand[i], text, sizeof text);
        cfw_log("%s: %u. %s", prefix, i + 1u, text);
    }
}

static void candidates(void)
{
    MatchCand best[GB_CANDIDATES];
    unsigned n, i;
    int same;
    memset(best, 0, sizeof best);
    n = match_best(&hunt.match, best, GB_CANDIDATES);
    same = n == hunt.cands;
    for (i = 0; same && i < n; ++i) same = same_cand(&best[i], &hunt.cand[i]);
    memcpy(hunt.cand, best, sizeof best);
    hunt.cands = n;
    if (!same && capped(&told.scans, LOG_SCAN_MAX, "scan")) log_cands("cand");
}

static void queue(unsigned ecu, unsigned did, const uint8_t *data, unsigned size)
{
    Pending *p;
    if (!hunt.stable || !size || hunt.pendings >= PENDING_MAX) return;
    p = &hunt.pending[hunt.pendings++];
    p->ecu = (uint8_t)ecu;
    p->did = (uint16_t)did;
    p->gear = (uint8_t)hunt.stable;
    p->size = (uint8_t)(size < MATCH_BYTES ? size : MATCH_BYTES);
    memcpy(p->data, data, p->size);
}

/* A speed reply, or none (ok 0). The replies read since the last one count for its gear when the gear held. */
static void speeds_done(struct Job *j, int ok, uint32_t now)
{
    unsigned gear, i, committed = 0;
    int turbine, output;
    if (!ok || !gb_speeds(&j->m, now, &turbine, &output)) {
        hunt.pendings = 0;
        hunt.ratio_gear = hunt.stable = 0;
        return;
    }
    gear = gb_gear_of(turbine, output);
    if (gear != hunt.ratio_gear) {
        hunt.ratio_gear = gear;
        hunt.ratio_since = now;
    }
    hunt.stable = gear && (uint32_t)(now - hunt.ratio_since) >= STEADY_MS ? gear : 0;
    for (i = 0; i < hunt.pendings; ++i) {
        const Pending *p = &hunt.pending[i];
        if (!hunt.stable || (unsigned)p->gear != hunt.stable) continue;
        match_sample(&hunt.match, p->ecu, p->did, p->gear, p->data, p->size);
        ++committed;
    }
    hunt.pendings = 0;
    if (hunt.stable && hunt.steady[hunt.stable - 1u] < 0xFFFFu) ++hunt.steady[hunt.stable - 1u];
    if (committed) candidates();
}

/* ---- reads ---- */

/* One read, with at most one more try for the engine rpm when its method changes. */
static int ask(struct Job *j, unsigned i)
{
    const GbReadInfo *info = &gb_reads[i];
    GbRaw *r = &j->m.raw[i];
    CfwCarReply *reply = &j->reply;
    unsigned old_status = r->status, old_nrc = r->nrc, tries, bit = ecu_bit(info->ecu);
    int outcome = ASK_ANSWER, fresh = 0;
    uint32_t now = 0;

    for (tries = 0; tries < 2; ++tries) {
        uint8_t direct[3], clear[4], define[8], read[3];
        CfwCarStep steps[CFW_CAR_STEPS_MAX];
        const uint8_t *request = direct;
        unsigned count = 0, expect = info->did, dynamic = i == GB_ENGINE && j->m.engine_method == GB_ENGINE_DYNAMIC;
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
            j->answered_ecu = (uint8_t)(j->answered_ecu | bit);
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
                fresh = 1;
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
            j->answered_ecu = (uint8_t)(j->answered_ecu | bit);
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
            if (info->probe && ((j->answered_ecu & bit) || !has_other(i))) {
                /* The control unit is there, or nothing else is asked of it: this read only is missing. */
                r->status = GB_OFF;
                r->nrc = 0;
                told.gone[i] = 1;
                cfw_log("%s: no answer, not asked again", info->name);
            } else {
                r->status = GB_SILENT;
                if (dynamic) j->defined = 0; /* the DDE may have restarted: its dynamic DIDs are gone */
                outcome = ASK_SILENT;
            }
        } else {
            ++r->fail;
            if (dynamic) j->defined = 0;
            if (info->probe && reply->nrc == CFW_CAR_NO_SERVICE) {
                r->status = GB_OFF;
                r->nrc = 0;
                cfw_log("%s: refused by CFW (%.*s)", info->name, (int)(reply->size < 80u ? reply->size : 80u),
                        (const char *)reply->bytes);
            } else if (reply->nrc == CFW_CAR_NO_SERVICE || reply->nrc >= CFW_CAR_OPEN) {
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
    if (fresh) {
        if (matched(i)) queue(info->ecu, info->did, r->data, r->size);
        if (info->probe) log_probe(j, i, now);
    }
    if (i == GB_SPEEDS) {
        j->speeds_asked = 1;
        speeds_done(j, fresh, now);
    }
    publish(j);
    return outcome;
}

/* The lever and the gear of the EGS, with the ratio, each time either changes. */
static void log_lever(struct Job *j, uint32_t now)
{
    char pos[12], gear[12], key[sizeof j->lever];
    int turbine, output;
    brief(j, GB_POSITION, pos, sizeof pos);
    brief(j, GB_EGS_GEAR, gear, sizeof gear);
    snprintf(key, sizeof key, "%s %s", pos, gear);
    if (!strcmp(key, j->lever)) return;
    memcpy(j->lever, key, sizeof key);
    if (!capped(&told.gears, LOG_GEAR_MAX, "gear")) return;
    if (gb_speeds(&j->m, now, &turbine, &output)) {
        unsigned ratio = gb_ratio_x1000(turbine, output);
        cfw_log("gear: DA27 %s DA2E %s turbine %d output %d ratio %u.%03u gear %u", pos, gear, turbine, output,
                ratio / 1000u, ratio % 1000u, gb_gear_of(turbine, output));
    } else {
        cfw_log("gear: DA27 %s DA2E %s no speeds", pos, gear);
    }
}

/* Everything the gear depends on, once a second when it changes and every 10 s when it does not. */
static void trace(const struct Job *j, uint32_t now)
{
    static const char *const links[] = {"start", "ok", "silent", "nocar", "noservice"};
    char lever[40], speeds[32], ratio[24], engine[12], egs[12], lockup[12], kickdown[12], brake[12], atf[12],
        g1[12], g2[12], cic[12], body[sizeof told.trace];
    int turbine, output, rpm;
    if (told.traced && (uint32_t)(now - told.trace_ms) < TRACE_MIN_MS) return;
    lever_text(j, lever, sizeof lever);
    if (gb_speeds(&j->m, now, &turbine, &output)) {
        unsigned r = gb_ratio_x1000(turbine, output);
        snprintf(speeds, sizeof speeds, "tur %d out %d", turbine, output);
        if (r) snprintf(ratio, sizeof ratio, "r %u.%03u g %u", r / 1000u, r % 1000u, gb_gear_of(turbine, output));
        else snprintf(ratio, sizeof ratio, "r -- g 0");
    } else {
        char raw[12];
        brief(j, GB_SPEEDS, raw, sizeof raw);
        snprintf(speeds, sizeof speeds, "spd %s", raw);
        snprintf(ratio, sizeof ratio, "r -- g 0");
    }
    if (gb_engine_rpm(&j->m, now, &rpm)) snprintf(engine, sizeof engine, "%d", rpm);
    else brief(j, GB_ENGINE, engine, sizeof engine);
    if (gb_egs_rpm(&j->m, now, &rpm)) snprintf(egs, sizeof egs, "%d", rpm);
    else brief(j, GB_EGS_ENGINE, egs, sizeof egs);
    brief(j, GB_LOCKUP, lockup, sizeof lockup);
    brief(j, GB_KICKDOWN, kickdown, sizeof kickdown);
    brief(j, GB_BRAKE, brake, sizeof brake);
    brief(j, GB_ATF, atf, sizeof atf);
    brief(j, GB_DDE_GEAR, g1, sizeof g1);
    brief(j, GB_DDE_GEAR_INT, g2, sizeof g2);
    brief(j, GB_HU_GEAR, cic, sizeof cic);
    snprintf(body, sizeof body,
             "link %s %s %s %s steady %u eng %s egs %s lu %s kd %s br %s atf %s 5881 %s 564F %s cic %s scan %s",
             links[j->m.link <= GB_LINK_NO_SERVICE ? j->m.link : 0], lever, speeds, ratio, hunt.stable, engine,
             egs, lockup, kickdown, brake, atf, g1, g2, cic, scan_state_name[hunt.scan.state & 3u]);
    if (told.traced && !strcmp(body, told.trace) && (uint32_t)(now - told.trace_ms) < TRACE_BEAT_MS) return;
    memcpy(told.trace, body, sizeof body);
    told.trace_ms = now;
    told.traced = 1;
    if (capped(&told.traces, LOG_TRACE_MAX, "trace")) cfw_log("trace: t %lu %s", (unsigned long)now, body);
}

/* ---- EGS scan ---- */

static void log_find_done(uint32_t now)
{
    char list[160];
    unsigned at = 0, k;
    list[0] = 0;
    for (k = 0; k < 256u && at + 12u < sizeof list; ++k)
        if (hunt.scan.nrc[k])
            at += (unsigned)snprintf(list + at, sizeof list - at, " %02X x%u", k, (unsigned)hunt.scan.nrc[k]);
    cfw_log("scan: find done in %lu s: %u found, %u without answer, %u bad, %u not kept; NRC%s",
            (unsigned long)((now - hunt.scan_ms) / 1000u), hunt.scan.count, (unsigned)hunt.scan.silent,
            (unsigned)hunt.scan.bad, (unsigned)hunt.scan.full, at ? list : " none");
    if (hunt.scan.state == SCAN_WATCH) cfw_log("scan: watching %u DIDs", hunt.scan.count);
    else cfw_log("scan: nothing found, stopped");
}

static void log_stop(uint32_t now)
{
    char steady[80];
    unsigned at = 0, g;
    steady[0] = 0;
    for (g = 0; g < MATCH_GEARS; ++g)
        at += (unsigned)snprintf(steady + at, sizeof steady - at, " %u:%u", g + 1u, (unsigned)hunt.steady[g]);
    cfw_log("scan: stopped after %lu s, %u rounds, %u DIDs found, %u watched; steady cycles by gear%s",
            (unsigned long)((now - hunt.scan_ms) / 1000u), (unsigned)hunt.scan.rounds, hunt.scan.count,
            scan_watched(&hunt.scan), steady);
    log_cands("scan: final");
}

static void log_scan(const struct Job *j, unsigned did, unsigned flags, unsigned result, const uint8_t *data,
                     unsigned size, uint32_t now)
{
    char bytes[2 * LOG_HEX_MAX + 1], lever[40];
    const ScanDid *d;
    if (!flags && result != SCAN_BAD) return;
    if (!capped(&told.scans, LOG_SCAN_MAX, "scan")) return;
    hex(data, size < LOG_HEX_MAX ? size : LOG_HEX_MAX, bytes, sizeof bytes);
    if (result == SCAN_BAD) {
        cfw_log("scan: %04X bad reply, %u bytes %s", did, size, bytes);
    } else if (flags & SCAN_FOUND) {
        cfw_log("scan: %04X found, %u bytes %s", did, size, bytes);
    } else if (flags & SCAN_FULL) {
        cfw_log("scan: %04X answered, no room to keep it", did);
    } else if (flags & SCAN_RETRY) {
        cfw_log("scan: %04X no answer, asked again", did);
    } else if (flags & SCAN_SKIPPED) {
        cfw_log("scan: %04X no answer twice, skipped", did);
    } else if (flags & SCAN_MUTED) {
        d = scan_find(&hunt.scan, did);
        cfw_log("scan: %04X changed on %u of %u reads: no longer asked", did, d ? (unsigned)d->changes : 0u,
                d ? (unsigned)d->reads : 0u);
    } else if (flags & SCAN_CHANGED) {
        lever_text(j, lever, sizeof lever);
        cfw_log("scan: %04X %s t %lu ratio gear %u steady %u %s", did, bytes, (unsigned long)now, hunt.ratio_gear,
                hunt.stable, lever);
    }
}

static void command(unsigned cmd)
{
    uint32_t now = cfw_time_ms();
    int active = hunt.scan.state == SCAN_FIND || hunt.scan.state == SCAN_WATCH;
    if (cmd == CMD_START) {
        match_keep(&hunt.match, hunt.fixed);
        scan_start(&hunt.scan);
        hunt.scan_ms = now;
        hunt.pendings = 0;
        candidates();
        cfw_log("scan: start, EGS DIDs %04X to %04X without the %u read anyway", SCAN_FIRST, SCAN_LAST,
                hunt.scan.excludes);
    } else if (cmd == CMD_STOP && active) {
        scan_stop(&hunt.scan);
        log_stop(now);
    }
}

/* Scan reads of this cycle. ASK_ABORT when the connection to the car is gone. */
static int scan_step(struct Job *j)
{
    CfwCarReply *reply = &j->reply;
    unsigned n, asks = hunt.scan.state == SCAN_FIND ? SCAN_FIND_STEP : SCAN_WATCH_STEP;
    for (n = 0; n < asks; ++n) {
        uint8_t request[3];
        CfwCarStep step;
        const uint8_t *data = reply->bytes + 3;
        unsigned did, before = hunt.scan.state, result, nrc = 0, size = 0, flags;
        uint32_t now;
        int rc;
        if (cfw_job_cancelled()) return ASK_ANSWER;
        if (!scan_next(&hunt.scan, &did)) {
            if (before == SCAN_FIND) log_find_done(cfw_time_ms());
            break;
        }
        request[0] = 0x22;
        request[1] = (uint8_t)(did >> 8);
        request[2] = (uint8_t)did;
        step.bytes = request;
        step.size = sizeof request;
        reply->size = reply->nrc = 0;
        rc = cfw_car_query(EGS_ADDRESS, &step, 1, 0, TIMEOUT_MS, reply);
        now = cfw_time_ms();
        if (rc == 0) {
            if (reply->size >= 4u && reply->bytes[0] == 0x62 && did_of(reply->bytes) == did) {
                result = SCAN_ANSWER;
                size = reply->size - 3u;
            } else {
                result = SCAN_BAD;
                data = reply->bytes;
                size = reply->size;
            }
        } else if (rc == 1) {
            result = SCAN_REFUSED;
            nrc = reply->nrc;
        } else if (rc == 2) {
            result = SCAN_SILENT;
        } else if (reply->nrc == CFW_CAR_NO_SERVICE || reply->nrc >= CFW_CAR_OPEN) {
            if (hunt.scan.state == SCAN_FIND) hunt.scan.next = (uint16_t)did; /* asked again later */
            j->abort_link = reply->nrc == CFW_CAR_NO_SERVICE ? GB_LINK_NO_SERVICE : GB_LINK_NO_CAR;
            return ASK_ABORT;
        } else {
            result = SCAN_SILENT; /* a MOST error or a lost connection */
        }
        flags = scan_result(&hunt.scan, did, result, nrc, data, size);
        if (result == SCAN_ANSWER) queue(EGS_ADDRESS, did, data, size);
        log_scan(j, did, flags, result, data, size, now);
        if (result == SCAN_SILENT) break;
    }
    return ASK_ANSWER;
}

/* 1 when the gearbox answered. */
static int cycle(struct Job *j)
{
    unsigned n, link;
    uint32_t now;
    ++j->cycle;
    j->answered = j->abort_link = j->speeds_asked = 0;
    j->answered_ecu = j->silent_ecu = 0;
    for (n = 0; n < GB_READS; ++n) {
        unsigned i = order[n], bit = ecu_bit(gb_reads[i].ecu);
        int outcome;
        if (cfw_job_cancelled()) return 0;
        if (j->silent_ecu & bit) continue;
        if (!due(j, i, cfw_time_ms())) continue;
        outcome = ask(j, i);
        if (outcome == ASK_ABORT) break;
        if (outcome == ASK_SILENT) j->silent_ecu = (uint8_t)(j->silent_ecu | bit);
    }
    if (!j->speeds_asked) speeds_done(j, 0, cfw_time_ms());
    if (!j->abort_link && j->answered && !(j->silent_ecu & ECU_EGS) &&
        (hunt.scan.state == SCAN_FIND || hunt.scan.state == SCAN_WATCH))
        scan_step(j);
    if (j->answered) link = GB_LINK_OK;
    else if (j->abort_link) link = j->abort_link;
    else if (j->silent_ecu & ECU_EGS) link = GB_LINK_SILENT;
    else link = j->m.link;
    set_link(j, link, j->abort_link ? &j->reply : 0);
    now = cfw_time_ms();
    log_lever(j, now);
    trace(j, now);
    publish(j);
    return link == GB_LINK_OK;
}

/* Sleeps ms, or less when the app ends, the full screen appears again or a scan command arrives. */
static void nap(const struct Job *j, uint32_t ms)
{
    uint32_t start = cfw_time_ms();
    for (;;) {
        uint32_t spent = cfw_time_ms() - start;
        unsigned shown, cmd;
        if (spent >= ms || cfw_job_cancelled()) return;
        cfw_lock();
        shown = sh.shown;
        cmd = sh.command;
        cfw_unlock();
        if (shown != j->shown || cmd != CMD_NONE) return;
        cfw_sleep_ms(ms - spent < SLICE_MS ? ms - spent : SLICE_MS);
    }
}

/* The full screen appeared: refused reads are tried again, the rare ones are due. */
static void reopen(struct Job *j, unsigned shown)
{
    unsigned i;
    j->shown = shown;
    for (i = 0; i < GB_READS; ++i) {
        if (j->m.raw[i].status == GB_OFF && !told.gone[i]) j->m.raw[i].status = GB_NOT_ASKED;
        j->asked[i] = 0;
    }
    j->m.engine_method = GB_ENGINE_DIRECT;
    j->defined = 0;
    j->backoff = 0;
    j->lever[0] = 0;
    hunt.pendings = 0;
    hunt.ratio_gear = hunt.stable = 0;
    publish(j);
}

static void hunt_init(void)
{
    unsigned i;
    if (hunt.ready) return;
    match_reset(&hunt.match);
    scan_init(&hunt.scan);
    for (i = 0; i < GB_READS; ++i) {
        const GbReadInfo *info = &gb_reads[i];
        if (info->ecu == EGS_ADDRESS && info->did >= SCAN_FIRST && info->did <= SCAN_LAST)
            scan_exclude(&hunt.scan, info->did);
        if (matched(i)) match_add(&hunt.match, info->ecu, info->did);
    }
    hunt.fixed = hunt.match.count;
    hunt.ready = 1;
}

static void work(void *arg)
{
    struct Job *j = &job;
    (void)arg;
    memset(j, 0, sizeof *j);
    hunt_init();
    cfw_lock();
    j->m = sh.model;
    j->shown = sh.shown - 1u;
    cfw_unlock();
    cfw_log("reader: started");
    log_list();
    while (!cfw_job_cancelled()) {
        unsigned shown, cmd;
        uint32_t start, spent;
        int go;
        cfw_lock();
        start = cfw_time_ms(); /* under the lock: hidden_ms is never later than start */
        go = sh.want || (uint32_t)(start - sh.hidden_ms) < READER_KEEP_MS;
        if (!go) sh.running = 0;
        shown = sh.shown;
        cmd = sh.command;
        sh.command = CMD_NONE;
        cfw_unlock();
        if (!go) {
            cfw_log("reader: paused");
            return;
        }
        if (shown != j->shown) reopen(j, shown);
        if (cmd != CMD_NONE) {
            command(cmd);
            publish(j);
        }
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

void reader_scan(int on)
{
    cfw_lock();
    sh.command = on ? CMD_START : CMD_STOP;
    cfw_unlock();
}
