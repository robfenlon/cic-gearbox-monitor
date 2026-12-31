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
    {"Selector", EGS_ADDRESS, EGS_DID_SELECTOR, 2, GB_EVERY, 0},
    {"Speeds", EGS_ADDRESS, EGS_DID_SPEEDS, 4, GB_EVERY, 0},
    {"Engine rpm", GB_DDE, ENGINE_DID, 2, GB_EVERY, 0},
    {"Lock-up", EGS_ADDRESS, EGS_DID_LOCKUP, 2, GB_EVERY, 0},
    {"Kickdown", EGS_ADDRESS, EGS_DID_KICKDOWN, 2, GB_ALTERNATE, 0},
    {"Brake", EGS_ADDRESS, EGS_DID_BRAKE, 2, GB_ALTERNATE, 0},
    {"ATF temp", EGS_ADDRESS, EGS_DID_ATF, 2, GB_SLOW, 0},
    {"Oil temp", EGS_ADDRESS, EGS_DID_OIL, 2, GB_SLOW, 0},
    {"Time D/S/M", EGS_ADDRESS, EGS_DID_TIMES, 12, GB_RARE, 0},
    {"Position", EGS_ADDRESS, EGS_DID_POSITION, 2, GB_EVERY, 0},
    {"DDE gear", GB_DDE, DDE_DID_ACTUAL_GEAR, 1, GB_ALTERNATE, 1},
    {"DDE gear int", GB_DDE, DDE_DID_INTERNAL_GEAR, 1, GB_ALTERNATE, 1},
    {"CIC gear", HU_ADDRESS, HU_DID_GEAR, 1, GB_ALTERNATE, 1},
    {"EGS ident", EGS_ADDRESS, UDS_DID_SGBD_INDEX, 1, GB_ONCE, 0},
};

/* First-generation ZF 8HP, gears 1 to 8, x 1000. The 8HP45, 8HP55, 8HP70 and 8HP90 (BMW GA8HP45Z, GA8HP70Z ...)
 * share these ratios; the second generation (8HP50, 8HP75, from 2014) does not. */
static const unsigned ratios[8] = {4714, 3143, 2106, 1667, 1285, 1000, 839, 667};

#define ENGINE_BAR_RPM 5000
#define OUTPUT_BAR_RPM 6000
#define SLIP_BAR_RPM 1000
#define ATF_SCALE_MAX 150
#define KICKDOWN_ON 50u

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

static uint32_t be32(const uint8_t *d)
{
    return (uint32_t)d[0] << 24 | (uint32_t)d[1] << 16 | (uint32_t)d[2] << 8 | d[3];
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
    case GB_RARE: age = GB_RARE_AGE_MS; break;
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

int gb_selector(const GbModel *m, uint32_t now, unsigned *selector, unsigned *mode)
{
    const uint8_t *d = data_of(m, GB_SELECTOR, now);
    if (!d) return 0;
    *selector = d[0];
    *mode = d[1];
    return 1;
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

int gb_times(const GbModel *m, uint32_t now, uint32_t times[3])
{
    const uint8_t *d = data_of(m, GB_TIMES, now);
    unsigned i;
    if (!d || be32(d) == 0xFFFFFFFFu) return 0;
    for (i = 0; i < 3; ++i) times[i] = be32(d + 4 * i);
    return 1;
}

int gb_position(const GbModel *m, uint32_t now, unsigned *position)
{
    const uint8_t *d = data_of(m, GB_POSITION, now);
    if (!d) return 0;
    *position = d[1];
    return 1;
}

unsigned gb_lever_of_selector(unsigned selector)
{
    if (selector == EGS_SEL_PARK) return GB_LEVER_P;
    if (selector == EGS_SEL_REVERSE) return GB_LEVER_R;
    if (selector == EGS_SEL_NEUTRAL) return GB_LEVER_N;
    return gb_is_drive(selector) ? GB_LEVER_D : GB_LEVER_NONE;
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

/* The lever by one source, GB_LEVER_NONE when it has no fresh known value. */
static unsigned lever_by(const GbModel *m, unsigned source, uint32_t now)
{
    unsigned v, mode;
    if (source == GB_SOURCE_POSITION && gb_position(m, now, &v)) return gb_lever_of_position(v);
    if (source == GB_SOURCE_SELECTOR && gb_selector(m, now, &v, &mode)) return gb_lever_of_selector(v);
    return GB_LEVER_NONE;
}

static const uint8_t lever_sources[2] = {GB_SOURCE_POSITION, GB_SOURCE_SELECTOR};

unsigned gb_lever(const GbModel *m, const GbSession *s, uint32_t now, unsigned *source)
{
    unsigned i;
    for (i = 0; i < 2; ++i) {
        unsigned lever;
        if (s->doubted & 1u << lever_sources[i]) continue;
        lever = lever_by(m, lever_sources[i], now);
        if (lever != GB_LEVER_NONE) {
            *source = lever_sources[i];
            return lever;
        }
    }
    *source = GB_SOURCE_NONE;
    return GB_LEVER_NONE;
}

const char *gb_source_name(unsigned source)
{
    if (source == GB_SOURCE_POSITION) return "DA27";
    if (source == GB_SOURCE_SELECTOR) return "DA2E";
    return "none";
}

int gb_is_drive(unsigned selector)
{
    return (selector >= EGS_SEL_DRIVE_FIRST && selector <= EGS_SEL_DRIVE_LAST) || selector == EGS_SEL_DRIVE_ALSO;
}

unsigned gb_ratio_x1000(int turbine, int output)
{
    unsigned t = (unsigned)iabs(turbine), o = (unsigned)iabs(output);
    if (o < (unsigned)GB_MOVING_RPM) return 0;
    return (t * 1000u + o / 2u) / o;
}

unsigned gb_gear_of(int turbine, int output)
{
    unsigned r = gb_ratio_x1000(turbine, output), i;
    if (!r) return 0;
    for (i = 0; i < 8; ++i) {
        unsigned diff = r > ratios[i] ? r - ratios[i] : ratios[i] - r;
        /* The ratios are at least 19 % apart: only one can be within 3 %. */
        if (diff * 100u <= ratios[i] * 3u) return i + 1u;
    }
    return 0;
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

/* ---- session ---- */

void gb_session_reset_maxima(GbSession *s)
{
    s->atf_max = s->slip_max = 0;
    s->have_atf_max = s->have_slip_max = 0;
}

void gb_session_init(GbSession *s)
{
    memset(s, 0, sizeof *s);
    gb_session_reset_maxima(s);
}

/* P while the output shaft turns, or R in a forward gear, cannot be true. A source that says so on
 * GB_DOUBT_REPLIES speed replies in a row is not used again in this session. */
static void doubt(GbSession *s, const GbModel *m, uint32_t now, int turbine, int output)
{
    static const uint8_t reads[2] = {GB_POSITION, GB_SELECTOR};
    unsigned i;
    for (i = 0; i < 2; ++i) {
        unsigned src = lever_sources[i], lever = lever_by(m, src, now);
        uint32_t apart = m->raw[reads[i]].ok_ms - m->raw[GB_SPEEDS].ok_ms;
        int against = 0;
        if (s->doubted & 1u << src) continue;
        if (apart >= 0x80000000u) apart = 0u - apart;
        if (lever != GB_LEVER_NONE && apart <= GB_SAME_CYCLE_MS && iabs(output) >= GB_DOUBT_RPM)
            against = lever == GB_LEVER_P || (lever == GB_LEVER_R && gb_gear_of(turbine, output));
        s->against[src] = against ? (uint8_t)(s->against[src] + 1u) : 0;
        if (s->against[src] >= GB_DOUBT_REPLIES) s->doubted = (uint8_t)(s->doubted | 1u << src);
    }
}

void gb_session_update(GbSession *s, const GbModel *m, uint32_t now)
{
    const GbRaw *speeds = &m->raw[GB_SPEEDS], *engine = &m->raw[GB_ENGINE], *atf = &m->raw[GB_ATF];
    unsigned source, lever;
    int turbine = 0, output = 0, rpm = 0, celsius;
    int have_speeds = gb_speeds(m, now, &turbine, &output);
    int have_engine = gb_engine_rpm(m, now, &rpm);
    int new_speeds = have_speeds && speeds->ok != s->speeds_seen;
    int new_engine = have_engine && engine->ok != s->engine_seen;

    if (have_speeds) s->speeds_seen = speeds->ok;
    if (have_engine) s->engine_seen = engine->ok;

    if (new_speeds) doubt(s, m, now, turbine, output);
    lever = gb_lever(m, s, now, &source);
    s->source = (uint8_t)source;
    /* The gear comes from the ratio in D, and also without a lever position: some EGS report none that is usable. */
    if (lever == GB_LEVER_P || lever == GB_LEVER_R || lever == GB_LEVER_N) {
        s->gear = 0;
    } else if (new_speeds) {
        unsigned gear = gb_gear_of(turbine, output);
        if (gear) {
            s->gear = (uint8_t)gear;
            s->gear_ms = speeds->ok_ms;
        }
    }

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

static void gear(const GbModel *m, const GbSession *s, uint32_t now, GbFrame *f)
{
    static const char letter[3] = {'P', 'r', 'n'};
    const GbRaw *speeds = &m->raw[GB_SPEEDS];
    unsigned source, selector = 0, mode = 0, position;
    unsigned lever = gb_lever(m, s, now, &source);
    int trusted = !(s->doubted & GB_DOUBT_SELECTOR) && gb_selector(m, now, &selector, &mode);
    int latest = s->gear_ms == speeds->ok_ms && gb_fresh(m, GB_SPEEDS, now);
    f->gear = '-';
    f->gear_tone = GB_TONE_GHOST;
    f->lever = (uint8_t)lever;
    f->mode_tone = GB_TONE_MUTED;
    if (lever <= GB_LEVER_N) {
        f->gear = letter[lever];
        f->gear_tone = GB_TONE_TEXT;
    } else if (s->gear && (latest || since(now, s->gear_ms) <= GB_HOLD_MS)) {
        f->gear = (char)('0' + s->gear);
        f->gear_tone = GB_TONE_ACCENT;
    } else if (lever == GB_LEVER_D) {
        f->gear = 'd';
        f->gear_tone = GB_TONE_TEXT;
    }
    /* The mode byte of DA2E only while DA2E itself reads Drive and has not been doubted. */
    if (trusted && gb_is_drive(selector)) {
        if (mode == EGS_MODE_SPORT) {
            snprintf(f->mode, sizeof f->mode, "SPORT");
            f->mode_tone = GB_TONE_AMBER;
        } else if (mode != EGS_MODE_DRIVE) {
            snprintf(f->mode, sizeof f->mode, "MODE %02X", mode & 0xFFu);
        }
    } else if (lever == GB_LEVER_NONE) {
        if (trusted) snprintf(f->mode, sizeof f->mode, "SEL %02X", selector & 0xFFu);
        else if (gb_selector(m, now, &selector, &mode) || gb_position(m, now, &position))
            snprintf(f->mode, sizeof f->mode, "SEL ?");
    }
}

static uint8_t pill(const GbModel *m, unsigned read, uint32_t now, unsigned on_from)
{
    unsigned v;
    if (!gb_second_byte(m, read, now, &v)) return GB_PILL_UNKNOWN;
    return v >= on_from ? GB_PILL_ON : GB_PILL_OFF;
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

static void shares(const GbModel *m, uint32_t now, GbFrame *f)
{
    static const char letter[3] = {'D', 'S', 'M'};
    uint32_t t[3], sum;
    unsigned i;
    int valid = gb_times(m, now, t);
    if (valid) {
        /* Keep x 1000 within 32 bits. */
        while (t[0] > 0x3FFFFFu || t[1] > 0x3FFFFFu || t[2] > 0x3FFFFFu)
            for (i = 0; i < 3; ++i) t[i] >>= 1;
        sum = t[0] + t[1] + t[2];
        valid = sum != 0;
        for (i = 0; valid && i < 3; ++i) f->share[i] = (uint16_t)((t[i] * 1000u + sum / 2u) / sum);
    }
    f->share_valid = (uint8_t)valid;
    for (i = 0; i < 3; ++i) {
        if (valid) snprintf(f->share_text[i], sizeof f->share_text[i], "%c %u%%", letter[i], (f->share[i] + 5u) / 10u);
        else snprintf(f->share_text[i], sizeof f->share_text[i], "%c --", letter[i]);
    }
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
        snprintf(f->method, sizeof f->method, "Engine rpm: dynamic DID F304 = DID 5955");
    else
        snprintf(f->method, sizeof f->method, "Engine rpm: direct read of DID 5955");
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

static void sources(const GbModel *m, const GbSession *s, uint32_t now, GbFrame *f)
{
    const GbScanInfo *scan = &m->scan;
    unsigned source, ratio, g, at, i;
    int turbine, output;
    gb_lever(m, s, now, &source);
    at = (unsigned)snprintf(f->lever_line, sizeof f->lever_line, "Lever from %s", gb_source_name(source));
    if (s->doubted)
        snprintf(f->lever_line + at, sizeof f->lever_line - at, ", doubted: %s%s%s",
                 s->doubted & GB_DOUBT_POSITION ? "DA27" : "",
                 (s->doubted & GB_DOUBT_POSITION) && (s->doubted & GB_DOUBT_SELECTOR) ? " " : "",
                 s->doubted & GB_DOUBT_SELECTOR ? "DA2E" : "");
    if (!gb_speeds(m, now, &turbine, &output)) {
        snprintf(f->ratio_line, sizeof f->ratio_line, "Ratio --, no speeds");
    } else if (!(ratio = gb_ratio_x1000(turbine, output))) {
        snprintf(f->ratio_line, sizeof f->ratio_line, "Ratio --, output %d rpm", output);
    } else if ((g = gb_gear_of(turbine, output)) != 0) {
        snprintf(f->ratio_line, sizeof f->ratio_line, "Ratio %u.%03u = gear %u, output %d rpm", ratio / 1000u,
                 ratio % 1000u, g, output);
    } else {
        snprintf(f->ratio_line, sizeof f->ratio_line, "Ratio %u.%03u, no gear, output %d rpm", ratio / 1000u,
                 ratio % 1000u, output);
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
    gear(m, s, now, f);
    f->kickdown = pill(m, GB_KICKDOWN, now, KICKDOWN_ON);
    f->brake = pill(m, GB_BRAKE, now, 1u);
    temperatures(m, s, now, f);
    speeds(m, s, now, f);
    lockup(m, now, f);
    shares(m, now, f);
    rows(m, now, f);
    sources(m, s, now, f);
}
