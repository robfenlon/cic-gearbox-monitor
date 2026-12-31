#include "gearbox.h"

#include <stdio.h>
#include <string.h>

#include "egs.h"

/* Engine speed of the BMW DDE7 (UDS): DID 5955, two bytes, x 0.5 rpm. From the STATUS_MOTORDREHZAHL entry of the
 * UDS DDE7 profiles of cic-live-monitor (see NOTICE.md). */
#define ENGINE_DID 0x5955u

#define DEGREES "\xC2\xB0"
#define BULLET "\xE2\x80\xA2"

const GbReadInfo gb_reads[GB_READS] = {
    {"Position", EGS_ADDRESS, EGS_DID_POSITION, 2, GB_EVERY},
    {"Speeds", EGS_ADDRESS, EGS_DID_SPEEDS, 4, GB_EVERY},
    {"Engine rpm", GB_DDE, ENGINE_DID, 2, GB_EVERY},
    {"Lock-up", EGS_ADDRESS, EGS_DID_LOCKUP, 2, GB_EVERY},
    {"Brake", EGS_ADDRESS, EGS_DID_BRAKE, 2, GB_ALTERNATE},
    {"ATF temp", EGS_ADDRESS, EGS_DID_ATF, 2, GB_SLOW},
    {"Oil temp", EGS_ADDRESS, EGS_DID_OIL, 2, GB_SLOW},
    {"EGS gear", EGS_ADDRESS, EGS_DID_GEAR, 2, GB_EVERY},
    {"EGS rpm", EGS_ADDRESS, EGS_DID_ENGINE, 2, GB_EVERY},
    {"EGS ident", EGS_ADDRESS, UDS_DID_SGBD_INDEX, 1, GB_ONCE},
};

#define ENGINE_BAR_RPM 5000
#define OUTPUT_BAR_RPM 6000
#define SLIP_BAR_RPM 1000
#define ATF_SCALE_MAX 150

static int iabs(int v)
{
    return v < 0 ? -v : v;
}

static unsigned be16(const uint8_t *d)
{
    return (unsigned)d[0] << 8 | d[1];
}

static int s16(const uint8_t *d)
{
    unsigned v = be16(d);
    return v >= 0x8000u ? (int)v - 0x10000 : (int)v;
}

/* Time since then. A time after now (a clock read before the snapshot) counts as 0, not as 49 days. */
static uint32_t since(uint32_t now, uint32_t then)
{
    uint32_t d = now - then;
    return d >= 0x80000000u ? 0 : d;
}

int gb_fresh(const GbModel *m, unsigned read, uint32_t now)
{
    const GbRaw *r;
    uint32_t age;
    if (read >= GB_READS) return 0;
    r = &m->raw[read];
    if (!r->have || r->status == GB_NRC || r->status == GB_BAD || r->status == GB_OFF) return 0;
    switch (gb_reads[read].period) {
    case GB_SLOW: age = GB_SLOW_AGE_MS; break;
    case GB_ONCE: return 1;
    default: age = GB_FAST_AGE_MS; break;
    }
    return since(now, r->ok_ms) <= age;
}

static const uint8_t *data_of(const GbModel *m, unsigned read, uint32_t now)
{
    if (!gb_fresh(m, read, now) || m->raw[read].size < gb_reads[read].size) return 0;
    return m->raw[read].data;
}

int gb_speeds(const GbModel *m, uint32_t now, int *turbine, int *output)
{
    const uint8_t *d = data_of(m, GB_SPEEDS, now);
    if (!d) return 0;
    *turbine = s16(d);
    *output = s16(d + 2);
    return 1;
}

int gb_engine_rpm(const GbModel *m, uint32_t now, int *rpm)
{
    const uint8_t *d = data_of(m, GB_ENGINE, now);
    if (!d) return 0;
    *rpm = (int)(be16(d) / 2u);
    return 1;
}

int gb_egs_gear(const GbModel *m, uint32_t now, char *gear)
{
    const uint8_t *d = data_of(m, GB_EGS_GEAR, now);
    if (!d || d[0]) return 0;
    if (d[1] >= 1u && d[1] <= 8u) *gear = (char)('0' + d[1]);
    else if (d[1] == EGS_GEAR_REVERSE) *gear = 'R';
    else return 0;
    return 1;
}

int gb_egs_rpm(const GbModel *m, uint32_t now, int *rpm)
{
    const uint8_t *d = data_of(m, GB_EGS_ENGINE, now);
    if (!d) return 0;
    *rpm = (int)be16(d);
    return 1;
}

int gb_temperature(const GbModel *m, unsigned read, uint32_t now, int *celsius)
{
    const uint8_t *d = data_of(m, read, now);
    unsigned v;
    if (!d) return 0;
    v = be16(d);
    if (v == EGS_TEMP_NONE) return 0;
    *celsius = (int)v - EGS_TEMP_OFFSET;
    return 1;
}

int gb_second_byte(const GbModel *m, unsigned read, uint32_t now, unsigned *value)
{
    const uint8_t *d = data_of(m, read, now);
    if (!d) return 0;
    *value = d[1];
    return 1;
}

int gb_position(const GbModel *m, uint32_t now, unsigned *position)
{
    const uint8_t *d = data_of(m, GB_POSITION, now);
    if (!d) return 0;
    *position = d[1];
    return 1;
}

unsigned gb_lever_of_position(unsigned position)
{
    switch (position) {
    case EGS_POS_PARK: return GB_LEVER_P;
    case EGS_POS_REVERSE: return GB_LEVER_R;
    case EGS_POS_NEUTRAL: return GB_LEVER_N;
    case EGS_POS_DRIVE: return GB_LEVER_D;
    default: return GB_LEVER_NONE;
    }
}

unsigned gb_lever(const GbModel *m, uint32_t now)
{
    unsigned v;
    return gb_position(m, now, &v) ? gb_lever_of_position(v) : GB_LEVER_NONE;
}

unsigned gb_drive_gear(const GbModel *m, uint32_t now)
{
    char g;
    if (gb_lever(m, now) != GB_LEVER_D || !gb_egs_gear(m, now, &g) || g == 'R') return 0;
    return (unsigned)(g - '0');
}

unsigned gb_ratio_x1000(int turbine, int output)
{
    unsigned t = (unsigned)iabs(turbine), o = (unsigned)iabs(output);
    if (o < (unsigned)GB_MOVING_RPM) return 0;
    return (t * 1000u + o / 2u) / o;
}

unsigned gb_unsupported(unsigned nrc)
{
    return nrc == 0x11u || nrc == 0x12u || nrc == 0x31u;
}

uint16_t gb_segments(char c)
{
    switch (c) {
    case '0': return 0x3F;
    case '1': return 0x06;
    case '2': return 0x5B;
    case '3': return 0x4F;
    case '4': return 0x66;
    case '5': return 0x6D;
    case '6': return 0x7D;
    case '7': return 0x07;
    case '8': return 0x7F;
    case '9': return 0x6F;
    case 'P': return 0x73;
    case 'r': return 0x50;
    case 'n': return 0x54;
    case 'd': return 0x5E;
    case '-': return 0x40;
    default: return 0;
    }
}

const char *gb_status_text(unsigned status, unsigned nrc, char *text, unsigned size)
{
    switch (status) {
    case GB_OK: snprintf(text, size, "OK"); break;
    case GB_NRC: snprintf(text, size, "NRC %02X", nrc & 0xFFu); break;
    case GB_SILENT: snprintf(text, size, "no answer"); break;
    case GB_BAD: snprintf(text, size, "bad reply"); break;
    case GB_OFF:
        if (nrc) snprintf(text, size, "off, NRC %02X", nrc & 0xFFu);
        else snprintf(text, size, "off");
        break;
    case GB_NO_CAR: snprintf(text, size, "no car"); break;
    default: snprintf(text, size, "--"); break;
    }
    return text;
}

void gb_duration_text(uint32_t ms, char *text, unsigned size)
{
    uint32_t sec = ms / 1000u;
    if (sec < 3600u) snprintf(text, size, "%u:%02u", (unsigned)(sec / 60u), (unsigned)(sec % 60u));
    else snprintf(text, size, "%uh%02u", (unsigned)(sec / 3600u), (unsigned)(sec / 60u % 60u));
}

/* ---- session ---- */

void gb_session_reset(GbSession *s)
{
    s->atf_max = s->slip_max = 0;
    s->have_atf_max = s->have_slip_max = 0;
    memset(s->gear_time_ms, 0, sizeof s->gear_time_ms);
    s->shifts = 0;
}

void gb_session_init(GbSession *s)
{
    memset(s, 0, sizeof *s);
    gb_session_reset(s);
}

/* Time in each gear and the shifts, from each new DA2E reply. Replies further apart than GB_GEAR_GAP_MS are not
 * joined: the reader was paused, or the gearbox did not answer in between. */
static void drive(GbSession *s, const GbModel *m, uint32_t now)
{
    const GbRaw *r = &m->raw[GB_EGS_GEAR];
    unsigned gear;
    uint32_t gap;
    if (!r->have || r->ok == s->gear_seen) return;
    s->gear_seen = r->ok;
    gear = gb_drive_gear(m, now);
    gap = since(r->ok_ms, s->drive_ms);
    if (s->drive_gear && gap <= GB_GEAR_GAP_MS) {
        s->gear_time_ms[s->drive_gear - 1u] += gap;
        if (gear && gear != s->drive_gear && s->shifts < 0xFFFFu) ++s->shifts;
    }
    s->drive_gear = (uint8_t)gear;
    s->drive_ms = r->ok_ms;
}

void gb_session_update(GbSession *s, const GbModel *m, uint32_t now)
{
    const GbRaw *speeds = &m->raw[GB_SPEEDS], *engine = &m->raw[GB_ENGINE], *atf = &m->raw[GB_ATF];
    int turbine = 0, output = 0, rpm = 0, celsius;
    int have_speeds = gb_speeds(m, now, &turbine, &output);
    int have_engine = gb_engine_rpm(m, now, &rpm);
    int new_speeds = have_speeds && speeds->ok != s->speeds_seen;
    int new_engine = have_engine && engine->ok != s->engine_seen;

    if (have_speeds) s->speeds_seen = speeds->ok;
    if (have_engine) s->engine_seen = engine->ok;

    drive(s, m, now);

    /* Slip while driving only: at a standstill in gear it is the idle speed of the engine. */
    if ((new_speeds || new_engine) && have_speeds && have_engine && iabs(output) >= GB_MOVING_RPM) {
        int slip = rpm - turbine;
        if (!s->have_slip_max || slip > s->slip_max) s->slip_max = slip;
        s->have_slip_max = 1;
    }

    if (atf->ok != s->atf_seen && gb_temperature(m, GB_ATF, now, &celsius)) {
        s->atf_seen = atf->ok;
        if (!s->have_atf_max || celsius > s->atf_max) s->atf_max = celsius;
        s->have_atf_max = 1;
    }
}

/* ---- frame ---- */

static int bar(int value, int full)
{
    value = iabs(value);
    if (value >= full) return 1000;
    return value * 1000 / full;
}

static void header(const GbModel *m, GbFrame *f)
{
    static const char *const text[] = {"Connecting", "Gearbox answering", "Gearbox not answering",
                                       "No connection to the car", "Diagnosis service missing"};
    static const uint8_t tone[] = {GB_TONE_MUTED, GB_TONE_GREEN, GB_TONE_AMBER, GB_TONE_RED, GB_TONE_RED};
    unsigned link = m->link <= GB_LINK_NO_SERVICE ? m->link : GB_LINK_START;
    snprintf(f->status, sizeof f->status, "%s", text[link]);
    f->status_tone = tone[link];
}

static void gear(const GbModel *m, uint32_t now, GbFrame *f)
{
    static const char letter[3] = {'P', 'r', 'n'};
    unsigned position, lever = gb_lever(m, now), drive = gb_drive_gear(m, now);
    f->gear = '-';
    f->gear_tone = GB_TONE_GHOST;
    f->lever = (uint8_t)lever;
    f->mode_tone = GB_TONE_MUTED;
    if (lever <= GB_LEVER_N) {
        f->gear = letter[lever];
        f->gear_tone = GB_TONE_TEXT;
    } else if (drive) {
        f->gear = (char)('0' + drive);
        f->gear_tone = GB_TONE_ACCENT;
    } else if (lever == GB_LEVER_D) {
        f->gear = 'd';
        f->gear_tone = GB_TONE_TEXT;
    }
    /* DA27 answers but gives no lever: its value. */
    if (lever == GB_LEVER_NONE && gb_position(m, now, &position))
        snprintf(f->mode, sizeof f->mode, "SEL %02X", position & 0xFFu);
}

static uint8_t brake(const GbModel *m, uint32_t now)
{
    unsigned v;
    if (!gb_second_byte(m, GB_BRAKE, now, &v)) return GB_PILL_UNKNOWN;
    return v ? GB_PILL_ON : GB_PILL_OFF;
}

static void temperatures(const GbModel *m, const GbSession *s, uint32_t now, GbFrame *f)
{
    int c;
    if (gb_temperature(m, GB_ATF, now, &c)) {
        snprintf(f->atf, sizeof f->atf, "%d", c);
        f->atf_needle = c < 0 ? 0 : c > ATF_SCALE_MAX ? ATF_SCALE_MAX : c;
        f->atf_valid = 1;
        f->atf_tone = c < 40 ? GB_TONE_BLUE : c < 100 ? GB_TONE_GREEN : c < 120 ? GB_TONE_AMBER : GB_TONE_RED;
    } else {
        snprintf(f->atf, sizeof f->atf, "--");
        f->atf_tone = GB_TONE_MUTED;
    }
    if (s->have_atf_max) snprintf(f->atf_max, sizeof f->atf_max, "MAX %d " DEGREES "C", s->atf_max);
    else snprintf(f->atf_max, sizeof f->atf_max, "MAX --");
    if (gb_temperature(m, GB_OIL, now, &c)) snprintf(f->oil, sizeof f->oil, "OIL %d " DEGREES "C", c);
    else snprintf(f->oil, sizeof f->oil, "OIL --");
}

static void speeds(const GbModel *m, const GbSession *s, uint32_t now, GbFrame *f)
{
    int engine, turbine, output, i;
    int have_engine = gb_engine_rpm(m, now, &engine);
    int have_speeds = gb_speeds(m, now, &turbine, &output);
    for (i = 0; i < 4; ++i) snprintf(f->rpm[i], sizeof f->rpm[i], "--");
    if (have_engine) {
        snprintf(f->rpm[0], sizeof f->rpm[0], "%d", engine);
        f->bar[0] = bar(engine, ENGINE_BAR_RPM);
        f->rpm_valid[0] = 1;
    }
    if (have_speeds) {
        snprintf(f->rpm[1], sizeof f->rpm[1], "%d", turbine);
        f->bar[1] = bar(turbine, ENGINE_BAR_RPM);
        snprintf(f->rpm[2], sizeof f->rpm[2], "%d", output);
        f->bar[2] = bar(output, OUTPUT_BAR_RPM);
        f->rpm_valid[1] = f->rpm_valid[2] = 1;
    }
    if (have_engine && have_speeds) {
        snprintf(f->rpm[3], sizeof f->rpm[3], "%d", engine - turbine);
        f->bar[3] = bar(engine - turbine, SLIP_BAR_RPM);
        f->rpm_valid[3] = 1;
    }
    if (s->have_slip_max) snprintf(f->slip_caption, sizeof f->slip_caption, "SLIP " BULLET " MAX %d", s->slip_max);
    else snprintf(f->slip_caption, sizeof f->slip_caption, "SLIP");
}

static void lockup(const GbModel *m, uint32_t now, GbFrame *f)
{
    unsigned v;
    const char *text = 0;
    uint8_t tone = GB_TONE_MUTED;
    if (!gb_second_byte(m, GB_LOCKUP, now, &v)) {
        snprintf(f->lockup, sizeof f->lockup, "--");
        f->lockup_tone = GB_TONE_GHOST;
        return;
    }
    switch (v) {
    case EGS_LOCKUP_OPEN: text = "OPEN"; break;
    case EGS_LOCKUP_CONTROL_LOW: text = "CONTROLLED LOW"; tone = GB_TONE_AMBER; break;
    case EGS_LOCKUP_CONTROL_HIGH: text = "CONTROLLED HIGH"; tone = GB_TONE_AMBER; break;
    case EGS_LOCKUP_CLOSED_LOW: text = "LOCKED LOW"; tone = GB_TONE_GREEN; break;
    case EGS_LOCKUP_CLOSED_HIGH: text = "LOCKED HIGH"; tone = GB_TONE_GREEN; break;
    case EGS_LOCKUP_OPENING: text = "OPENING"; tone = GB_TONE_AMBER; break;
    default: break;
    }
    if (text) snprintf(f->lockup, sizeof f->lockup, "%s", text);
    else snprintf(f->lockup, sizeof f->lockup, "STATE %02X", v & 0xFFu);
    f->lockup_tone = tone;
}

static void gear_times(const GbModel *m, const GbSession *s, uint32_t now, GbFrame *f)
{
    unsigned i, current = gb_drive_gear(m, now);
    for (i = 0; i < GB_GEARS; ++i) {
        gb_duration_text(s->gear_time_ms[i], f->gear_time[i], sizeof f->gear_time[i]);
        f->gear_time_tone[i] = i + 1u == current ? GB_TONE_ACCENT : s->gear_time_ms[i] ? GB_TONE_TEXT : GB_TONE_GHOST;
    }
    snprintf(f->shifts, sizeof f->shifts, "%u", (unsigned)s->shifts);
}

static void hex(const uint8_t *b, unsigned size, char *out)
{
    static const char digit[] = "0123456789ABCDEF";
    unsigned i, at = 0;
    if (size > GB_HEX_SHOWN) size = GB_HEX_SHOWN;
    for (i = 0; i < size; ++i) {
        if (i) out[at++] = ' ';
        out[at++] = digit[b[i] >> 4];
        out[at++] = digit[b[i] & 15u];
    }
    out[at] = 0;
}

static void rows(const GbModel *m, uint32_t now, GbFrame *f)
{
    static const uint8_t tone[] = {GB_TONE_GHOST, GB_TONE_GREEN, GB_TONE_AMBER, GB_TONE_AMBER, GB_TONE_RED,
                                   GB_TONE_MUTED, GB_TONE_RED};
    unsigned i;
    for (i = 0; i < GB_READS; ++i) {
        const GbRaw *r = &m->raw[i];
        GbRowText *row = &f->row[i];
        unsigned did = gb_reads[i].did;
        if (i == GB_ENGINE && m->engine_method == GB_ENGINE_DYNAMIC) did = GB_DYNAMIC_DID;
        snprintf(row->request, sizeof row->request, "%02X: 22 %04X", gb_reads[i].ecu & 0xFFu, did & 0xFFFFu);
        gb_status_text(r->status, r->nrc, row->status, sizeof row->status);
        row->tone = r->status <= GB_NO_CAR ? tone[r->status] : GB_TONE_MUTED;
        snprintf(row->counts, sizeof row->counts, "%u/%u", (unsigned)r->ok, (unsigned)r->fail);
        if (r->have) {
            uint32_t age = since(now, r->ok_ms);
            if (age < 10000u) snprintf(row->age, sizeof row->age, "%u.%u s", (unsigned)(age / 1000u),
                                       (unsigned)(age % 1000u / 100u));
            else if (age < 1000000u) snprintf(row->age, sizeof row->age, "%u s", (unsigned)(age / 1000u));
            else snprintf(row->age, sizeof row->age, ">999 s");
            hex(r->data, r->size, row->data);
        } else {
            snprintf(row->age, sizeof row->age, "--");
        }
    }
    if (m->engine_method == GB_ENGINE_DYNAMIC)
        snprintf(f->method, sizeof f->method, "Engine rpm: dynamic DID %04X = DID %04X", GB_DYNAMIC_DID, ENGINE_DID);
    else
        snprintf(f->method, sizeof f->method, "Engine rpm: direct read of DID %04X", ENGINE_DID);
}

void gb_candidate_text(const MatchCand *c, char *text, unsigned size)
{
    unsigned g, at;
    at = (unsigned)snprintf(text, size, "%02X %04X byte %u:", c->ecu & 0xFFu, c->did & 0xFFFFu, c->byte & 0xFFu);
    for (g = 0; g < MATCH_GEARS && at < size; ++g) {
        if (c->gears >> g & 1u) at += (unsigned)snprintf(text + at, size - at, " %u=%02X", g + 1u, c->value[g] & 0xFFu);
        else at += (unsigned)snprintf(text + at, size - at, " %u=--", g + 1u);
    }
    if (at < size)
        snprintf(text + at, size - at, "  ok %u/%u, %u returns", (unsigned)(c->samples - c->misses),
                 (unsigned)c->samples, (unsigned)c->returns);
}

/* ", EGS gear 2", ", DA2E 0109" for a value without meaning, or nothing while DA2E is not fresh. */
static void egs_gear_text(const GbModel *m, uint32_t now, char *text, unsigned size)
{
    const uint8_t *d = data_of(m, GB_EGS_GEAR, now);
    char g;
    text[0] = 0;
    if (gb_egs_gear(m, now, &g)) snprintf(text, size, ", EGS gear %c", g);
    else if (d) snprintf(text, size, ", DA2E %02X%02X", d[0], d[1]);
}

static void sources(const GbModel *m, uint32_t now, GbFrame *f)
{
    const GbScanInfo *scan = &m->scan;
    unsigned ratio, g, at, i;
    int turbine, output;
    char egs[16];
    snprintf(f->lever_line, sizeof f->lever_line, "Lever from %s",
             gb_lever(m, now) == GB_LEVER_NONE ? "none" : "DA27");
    egs_gear_text(m, now, egs, sizeof egs);
    if (!gb_speeds(m, now, &turbine, &output)) {
        snprintf(f->ratio_line, sizeof f->ratio_line, "Ratio --, no speeds%s", egs);
    } else if (!(ratio = gb_ratio_x1000(turbine, output))) {
        snprintf(f->ratio_line, sizeof f->ratio_line, "Ratio --%s, output %d rpm", egs, output);
    } else {
        snprintf(f->ratio_line, sizeof f->ratio_line, "Ratio %u.%03u%s, output %d rpm", ratio / 1000u,
                 ratio % 1000u, egs, output);
    }

    f->scan_tone = GB_TONE_MUTED;
    switch (scan->state) {
    case SCAN_FIND:
        snprintf(f->scan_line, sizeof f->scan_line, "EGS scan: finding, at %04X, %u found", scan->next & 0xFFFFu,
                 (unsigned)scan->found);
        f->scan_tone = GB_TONE_AMBER;
        break;
    case SCAN_WATCH:
        snprintf(f->scan_line, sizeof f->scan_line, "EGS scan: watching %u of %u DIDs, round %u",
                 (unsigned)scan->watched, (unsigned)scan->found, (unsigned)scan->rounds);
        f->scan_tone = GB_TONE_GREEN;
        break;
    case SCAN_STOPPED:
        snprintf(f->scan_line, sizeof f->scan_line, "EGS scan: stopped, %u DIDs, %u rounds", (unsigned)scan->found,
                 (unsigned)scan->rounds);
        break;
    default:
        snprintf(f->scan_line, sizeof f->scan_line, "EGS scan: off");
        break;
    }
    at = (unsigned)snprintf(f->steady_line, sizeof f->steady_line, "Steady cycles by gear:");
    for (g = 0; g < MATCH_GEARS && at < sizeof f->steady_line; ++g)
        at += (unsigned)snprintf(f->steady_line + at, sizeof f->steady_line - at, " %u:%u", g + 1u,
                                 (unsigned)scan->steady[g]);
    for (i = 0; i < GB_CANDIDATES; ++i) {
        f->cand_tone[i] = GB_TONE_MUTED;
        if (i < scan->cands) {
            snprintf(f->cand[i], sizeof f->cand[i], "%u. ", i + 1u);
            gb_candidate_text(&scan->cand[i], f->cand[i] + 3, sizeof f->cand[i] - 3u);
            f->cand_tone[i] = i == 0 ? GB_TONE_ACCENT : GB_TONE_TEXT;
        } else if (i == 0) {
            snprintf(f->cand[i], sizeof f->cand[i], "No byte follows the gear yet");
        }
    }
}

void gb_frame(const GbModel *m, const GbSession *s, uint32_t now, GbFrame *f)
{
    memset(f, 0, sizeof *f);
    header(m, f);
    gear(m, now, f);
    f->brake = brake(m, now);
    temperatures(m, s, now, f);
    speeds(m, s, now, f);
    lockup(m, now, f);
    gear_times(m, s, now, f);
    rows(m, now, f);
    sources(m, now, f);
}
