/* Host test of app/gearbox.c: decoding, freshness, gear, session and the texts of the screen.
 * gcc -std=gnu99 -Wall -Wextra -I<SDK>/include -Iapp tests/test_gearbox.c app/gearbox.c */
#include <stdio.h>
#include <string.h>

#include "egs.h"
#include "gearbox.h"

static unsigned checks, failures;
#define CHECK(cond) do { ++checks; if (!(cond)) { ++failures; printf("%s:%d: FAILED %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(a, b) do { ++checks; if (strcmp((a), (b))) { ++failures; printf("%s:%d: FAILED \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); } } while (0)

static GbModel m;
static GbSession s;
static GbFrame f;

static void put(unsigned read, uint32_t at, const uint8_t *b, unsigned n)
{
    GbRaw *r = &m.raw[read];
    memcpy(r->data, b, n);
    r->size = (uint8_t)n;
    r->have = 1;
    r->status = GB_OK;
    r->nrc = 0;
    r->asked_ms = r->ok_ms = at;
    ++r->ok;
}

#define PUT(read, at, ...) do { static const uint8_t b_[] = {__VA_ARGS__}; put((read), (at), b_, sizeof b_); } while (0)

static void speeds(uint32_t at, int turbine, int output)
{
    uint8_t b[4];
    b[0] = (uint8_t)((unsigned)turbine >> 8);
    b[1] = (uint8_t)turbine;
    b[2] = (uint8_t)((unsigned)output >> 8);
    b[3] = (uint8_t)output;
    put(GB_SPEEDS, at, b, 4);
}

static void engine(uint32_t at, unsigned rpm)
{
    uint8_t b[2];
    b[0] = (uint8_t)(rpm * 2u >> 8);
    b[1] = (uint8_t)(rpm * 2u);
    put(GB_ENGINE, at, b, 2);
}

static void temperature(unsigned read, uint32_t at, int celsius)
{
    unsigned v = celsius == 9999 ? 0xFFFFu : (unsigned)(celsius + EGS_TEMP_OFFSET);
    uint8_t b[2];
    b[0] = (uint8_t)(v >> 8);
    b[1] = (uint8_t)v;
    put(read, at, b, 2);
}

static void times(uint32_t at, uint32_t d, uint32_t sp, uint32_t man)
{
    uint32_t t[3];
    uint8_t b[12];
    unsigned i;
    t[0] = d; t[1] = sp; t[2] = man;
    for (i = 0; i < 3; ++i) {
        b[4 * i] = (uint8_t)(t[i] >> 24);
        b[4 * i + 1] = (uint8_t)(t[i] >> 16);
        b[4 * i + 2] = (uint8_t)(t[i] >> 8);
        b[4 * i + 3] = (uint8_t)t[i];
    }
    put(GB_TIMES, at, b, 12);
}

static void fresh_start(void)
{
    memset(&m, 0, sizeof m);
    gb_session_init(&s);
}

static void step(uint32_t now)
{
    gb_session_update(&s, &m, now);
    gb_frame(&m, &s, now, &f);
}

static void test_decoders(void)
{
    unsigned v = 0;
    int t = 0, o = 0, rpm = 0, c = 0;
    char g = 0;
    uint32_t tm[3];
    fresh_start();
    PUT(GB_EGS_GEAR, 1000, 0x00, 0x03);
    CHECK(gb_egs_gear(&m, 1000, &g) && g == '3');
    PUT(GB_EGS_GEAR, 1000, 0x00, EGS_GEAR_REVERSE);
    CHECK(gb_egs_gear(&m, 1000, &g) && g == 'R');
    PUT(GB_EGS_GEAR, 1000, 0x00, 0x09);
    CHECK(!gb_egs_gear(&m, 1000, &g));
    PUT(GB_EGS_GEAR, 1000, 0x00, 0x00);
    CHECK(!gb_egs_gear(&m, 1000, &g));
    /* Byte 0 has only been seen as 0: anything else is not the gear. */
    PUT(GB_EGS_GEAR, 1000, 0x05, 0x03);
    CHECK(!gb_egs_gear(&m, 1000, &g));
    PUT(GB_EGS_ENGINE, 1000, 0x02, 0xA9);
    CHECK(gb_egs_rpm(&m, 1000, &rpm) && rpm == 681);
    speeds(1000, 2000, -200);
    CHECK(gb_speeds(&m, 1000, &t, &o) && t == 2000 && o == -200);
    PUT(GB_ENGINE, 1000, 0x0C, 0x80);
    CHECK(gb_engine_rpm(&m, 1000, &rpm) && rpm == 1600);
    PUT(GB_ATF, 1000, 0x00, 0x76);
    CHECK(gb_temperature(&m, GB_ATF, 1000, &c) && c == 70);
    PUT(GB_OIL, 1000, 0xFF, 0xFF);
    CHECK(!gb_temperature(&m, GB_OIL, 1000, &c));
    PUT(GB_KICKDOWN, 1000, 0x00, 0x64);
    CHECK(gb_second_byte(&m, GB_KICKDOWN, 1000, &v) && v == 100);
    times(1000, 1, 2, 0x01020304u);
    CHECK(gb_times(&m, 1000, tm) && tm[0] == 1 && tm[1] == 2 && tm[2] == 0x01020304u);
    times(1000, 0xFFFFFFFFu, 2, 3);
    CHECK(!gb_times(&m, 1000, tm));
    /* A reply shorter than the read needs is never decoded. */
    PUT(GB_SPEEDS, 1000, 0x07, 0xD0);
    CHECK(!gb_speeds(&m, 1000, &t, &o));
    PUT(GB_TIMES, 1000, 0, 0, 0, 1, 0, 0, 0, 2);
    CHECK(!gb_times(&m, 1000, tm));
    PUT(GB_POSITION, 1000, 0x00, 0x04);
    CHECK(gb_position(&m, 1000, &v) && v == 4);
    PUT(GB_POSITION, 1000, 0x04);
    CHECK(!gb_position(&m, 1000, &v));
    CHECK(gb_lever_of_position(EGS_POS_PARK) == GB_LEVER_P && gb_lever_of_position(EGS_POS_REVERSE) == GB_LEVER_R);
    CHECK(gb_lever_of_position(EGS_POS_NEUTRAL) == GB_LEVER_N && gb_lever_of_position(EGS_POS_DRIVE) == GB_LEVER_D);
    CHECK(gb_lever_of_position(0) == GB_LEVER_NONE && gb_lever_of_position(5) == GB_LEVER_NONE);
    /* Asked once: its last answer never gets old. */
    PUT(GB_EGS_IDENT, 1000, 0x0F, 0x14, 0xB8);
    CHECK(gb_fresh(&m, GB_EGS_IDENT, 1000 + GB_RARE_AGE_MS * 10u));
}

static void test_freshness(void)
{
    fresh_start();
    speeds(1000, 1000, 1000);
    CHECK(gb_fresh(&m, GB_SPEEDS, 1000 + GB_FAST_AGE_MS));
    CHECK(!gb_fresh(&m, GB_SPEEDS, 1001 + GB_FAST_AGE_MS));
    temperature(GB_ATF, 1000, 50);
    CHECK(gb_fresh(&m, GB_ATF, 1000 + GB_SLOW_AGE_MS));
    CHECK(!gb_fresh(&m, GB_ATF, 1001 + GB_SLOW_AGE_MS));
    times(1000, 1, 1, 1);
    CHECK(gb_fresh(&m, GB_TIMES, 1000 + GB_RARE_AGE_MS));
    CHECK(!gb_fresh(&m, GB_TIMES, 1001 + GB_RARE_AGE_MS));
    /* The last value stays while the ECU is silent, until it is too old; never after a refusal. */
    m.raw[GB_SPEEDS].status = GB_SILENT;
    CHECK(gb_fresh(&m, GB_SPEEDS, 2000));
    m.raw[GB_SPEEDS].status = GB_NRC;
    CHECK(!gb_fresh(&m, GB_SPEEDS, 2000));
    m.raw[GB_SPEEDS].status = GB_OFF;
    CHECK(!gb_fresh(&m, GB_SPEEDS, 2000));
    /* The clock wraps. */
    speeds(0xFFFFFF00u, 1000, 1000);
    CHECK(gb_fresh(&m, GB_SPEEDS, 0x100u));
    CHECK(!gb_fresh(&m, GB_READS, 0x100u));
    /* A reply published between the clock read and the snapshot is newer than now: fresh, not 49 days old. */
    speeds(2001, 1000, 1000);
    CHECK(gb_fresh(&m, GB_SPEEDS, 2000));
}

static void test_gear_of(void)
{
    static const int ratio[8] = {4714, 3143, 2106, 1667, 1285, 1000, 839, 667};
    unsigned i;
    for (i = 0; i < 8; ++i) CHECK(gb_gear_of(ratio[i], 1000) == i + 1u);
    CHECK(gb_gear_of(4855, 1000) == 1);  /* 3.0 % */
    CHECK(gb_gear_of(4857, 1000) == 0);  /* 3.04 % */
    CHECK(gb_gear_of(2600, 1000) == 0);  /* between 2 and 3: shifting */
    CHECK(gb_gear_of(-2106, -1000) == 3);
    CHECK(gb_gear_of(990, 99) == 0);     /* too slow */
    CHECK(gb_ratio_x1000(990, 99) == 0);
    CHECK(gb_ratio_x1000(2000, 1200) == 1667);
    CHECK(gb_unsupported(0x11) && gb_unsupported(0x12) && gb_unsupported(0x31));
    CHECK(!gb_unsupported(0x22) && !gb_unsupported(0x78));
}

static void test_drive_and_hold(void)
{
    fresh_start();
    PUT(GB_POSITION, 1000, 0x00, EGS_POS_DRIVE);
    speeds(1000, 2000, 1200);
    step(1000);
    CHECK(f.gear == '4' && f.gear_tone == GB_TONE_ACCENT && f.lever == GB_LEVER_D);
    CHECK_STR(f.mode, "");
    /* A shift: no ratio matches, the gear stays for GB_HOLD_MS. */
    speeds(1300, 2400, 1200);
    step(1300);
    CHECK(f.gear == '4');
    speeds(2001, 2400, 1200);
    step(2001);
    CHECK(f.gear == 'd' && f.gear_tone == GB_TONE_TEXT);
    speeds(2100, 2526, 1200);
    step(2100);
    CHECK(f.gear == '3');
    /* The same reply seen again keeps the gear while it is fresh. */
    step(3500);
    CHECK(f.gear == '3');
    /* Park forgets the gear. */
    PUT(GB_POSITION, 3600, 0x00, EGS_POS_PARK);
    step(3600);
    CHECK(f.gear == 'P' && f.lever == GB_LEVER_P && s.gear == 0);
    PUT(GB_POSITION, 3700, 0x00, EGS_POS_DRIVE);
    step(3700);
    CHECK(f.gear == 'd');
    /* Without a lever position the gear still comes from the ratio: some EGS report none that is usable. */
    speeds(9000, 2000, 1200);
    step(9000);
    CHECK(f.gear == '4' && f.gear_tone == GB_TONE_ACCENT && f.lever == GB_LEVER_NONE);
    CHECK_STR(f.mode, "");
    step(9000 + GB_FAST_AGE_MS + 1u);
    CHECK(f.gear == '-' && f.gear_tone == GB_TONE_GHOST);
    /* Replies newer than now still give the gear. */
    PUT(GB_POSITION, 9101, 0x00, EGS_POS_DRIVE);
    speeds(9101, 2000, 1200);
    step(9100);
    CHECK(f.gear == '4');
    CHECK_STR(f.row[GB_SPEEDS].age, "0.0 s");
}

static void test_lever_texts(void)
{
    fresh_start();
    /* DA2E with OBDb's Drive and Sport: no tag, the lever from DA27. */
    PUT(GB_POSITION, 1000, 0x00, EGS_POS_DRIVE);
    PUT(GB_EGS_GEAR, 1000, 0x05, 0x05);
    step(1000);
    CHECK(f.gear == 'd' && f.lever == GB_LEVER_D);
    CHECK_STR(f.mode, "");
    PUT(GB_POSITION, 1000, 0x00, EGS_POS_REVERSE);
    step(1000);
    CHECK(f.gear == 'r' && f.lever == GB_LEVER_R);
    PUT(GB_POSITION, 1000, 0x00, EGS_POS_NEUTRAL);
    step(1000);
    CHECK(f.gear == 'n' && f.lever == GB_LEVER_N);
    PUT(GB_POSITION, 1000, 0x00, 0x0A);
    step(1000);
    CHECK(f.gear == '-' && f.lever == GB_LEVER_NONE && f.gear_tone == GB_TONE_GHOST);
    CHECK_STR(f.mode, "SEL 0A");
    CHECK(f.mode_tone == GB_TONE_MUTED);
    fresh_start();
    step(1000);
    CHECK(f.gear == '-' && f.lever == GB_LEVER_NONE);
    CHECK_STR(f.mode, "");
    CHECK(gb_segments('P') && gb_segments('d') && !gb_segments('x'));
}

static void test_lever_sources(void)
{
    unsigned source = 99;
    fresh_start();
    CHECK(gb_lever(&m, &s, 1000, &source) == GB_LEVER_NONE && source == GB_SOURCE_NONE);
    PUT(GB_POSITION, 1000, 0x00, EGS_POS_DRIVE);
    CHECK(gb_lever(&m, &s, 1000, &source) == GB_LEVER_D && source == GB_SOURCE_POSITION);
    step(1000);
    CHECK_STR(f.lever_line, "Lever from DA27");
    /* DA2E is the gear of the EGS, never the lever: 00 01 would be P by OBDb's coding. */
    m.raw[GB_POSITION].status = GB_OFF;
    PUT(GB_EGS_GEAR, 1000, 0x00, 0x01);
    CHECK(gb_lever(&m, &s, 1000, &source) == GB_LEVER_NONE && source == GB_SOURCE_NONE);
    step(1000);
    CHECK(f.gear == '-' && f.lever == GB_LEVER_NONE);
    CHECK_STR(f.mode, "");
    CHECK_STR(f.lever_line, "Lever from none");
    CHECK(!strcmp(gb_source_name(GB_SOURCE_POSITION), "DA27") && !strcmp(gb_source_name(GB_SOURCE_NONE), "none"));
}

/* One cycle: the lever read and a speed reply, close together. */
static void cycle(uint32_t at, unsigned position, int turbine, int output)
{
    uint8_t p[2];
    p[0] = 0;
    p[1] = (uint8_t)position;
    put(GB_POSITION, at, p, 2);
    speeds(at + 80u, turbine, output);
    step(at + 100u);
}

static void test_doubt(void)
{
    unsigned source;
    /* DA27 reads P while the car moves in 4th: doubted on the third reply in a row; the gear then comes from the
     * ratio alone. */
    fresh_start();
    cycle(1000, EGS_POS_PARK, 2000, 1200);
    cycle(1200, EGS_POS_PARK, 2000, 1200);
    CHECK(f.gear == 'P' && s.against == 2 && !s.doubted);
    /* A reply that does not contradict starts the count again. */
    cycle(1400, EGS_POS_PARK, 0, 0);
    CHECK(s.against == 0 && f.gear == 'P');
    cycle(1600, EGS_POS_PARK, 2000, 1200);
    cycle(1800, EGS_POS_PARK, 2000, 1200);
    CHECK(!s.doubted);
    cycle(2000, EGS_POS_PARK, 2000, 1200);
    CHECK(s.doubted == GB_DOUBT_POSITION && s.source == GB_SOURCE_NONE);
    CHECK(f.gear == '4' && f.lever == GB_LEVER_NONE);
    CHECK_STR(f.mode, "SEL ?");
    CHECK_STR(f.lever_line, "Lever from none, doubted: DA27");
    /* Doubted for the rest of the session, whatever it reads. */
    cycle(2200, EGS_POS_DRIVE, 2000, 1200);
    CHECK(gb_lever(&m, &s, 2300, &source) == GB_LEVER_NONE && source == GB_SOURCE_NONE);
    CHECK_STR(f.mode, "SEL ?");

    /* Speeds in the same state again do not count: only new replies do. */
    fresh_start();
    cycle(1000, EGS_POS_PARK, 2000, 1200);
    step(1150);
    step(1200);
    CHECK(s.against == 1);

    /* Replies more than a second apart may come from either side of a lever move. */
    fresh_start();
    PUT(GB_POSITION, 1000, 0x00, EGS_POS_PARK);
    speeds(2001, 2000, 1200);
    step(2001);
    speeds(2002, 2000, 1200);
    step(2002);
    speeds(2003, 2000, 1200);
    step(2003);
    CHECK(!s.doubted && f.gear == 'P');

    /* R in a forward gear; a true reverse ratio is no contradiction. P under GB_DOUBT_RPM neither. */
    fresh_start();
    cycle(1000, EGS_POS_REVERSE, 3295, -1000);
    cycle(1200, EGS_POS_REVERSE, 3295, -1000);
    cycle(1400, EGS_POS_REVERSE, 3295, -1000);
    cycle(1600, EGS_POS_PARK, 2000, GB_DOUBT_RPM - 1);
    cycle(1800, EGS_POS_PARK, 2000, GB_DOUBT_RPM - 1);
    cycle(2000, EGS_POS_PARK, 2000, GB_DOUBT_RPM - 1);
    CHECK(!s.doubted);
    cycle(2200, EGS_POS_REVERSE, 3143, 1000);
    cycle(2400, EGS_POS_REVERSE, 3143, 1000);
    cycle(2600, EGS_POS_REVERSE, 3143, 1000);
    CHECK(s.doubted == GB_DOUBT_POSITION && f.lever == GB_LEVER_NONE && f.gear == '2');
}

static void test_sources_page(void)
{
    static const char *const empty = "";
    MatchCand c;
    char small[20];
    fresh_start();
    step(1000);
    CHECK_STR(f.lever_line, "Lever from none");
    CHECK_STR(f.ratio_line, "Ratio --, no speeds");
    CHECK_STR(f.scan_line, "EGS scan: off");
    CHECK_STR(f.steady_line, "Steady cycles by gear: 1:0 2:0 3:0 4:0 5:0 6:0 7:0 8:0");
    CHECK_STR(f.cand[0], "No byte follows the gear yet");
    CHECK_STR(f.cand[1], empty);
    CHECK(f.scan_tone == GB_TONE_MUTED && f.cand_tone[0] == GB_TONE_MUTED);
    speeds(1000, 2000, 1200);
    step(1000);
    CHECK_STR(f.ratio_line, "Ratio 1.667 = gear 4, output 1200 rpm");
    speeds(1000, 2600, 1000);
    step(1000);
    CHECK_STR(f.ratio_line, "Ratio 2.600, no gear, output 1000 rpm");
    speeds(1000, 800, -50);
    step(1000);
    CHECK_STR(f.ratio_line, "Ratio --, output -50 rpm");
    /* The gear of the EGS, while DA2E is fresh. */
    speeds(1000, 2000, 1200);
    PUT(GB_EGS_GEAR, 1000, 0x00, 0x04);
    step(1000);
    CHECK_STR(f.ratio_line, "Ratio 1.667 = gear 4, EGS gear 4, output 1200 rpm");
    speeds(1000, 2600, 1000);
    step(1000);
    CHECK_STR(f.ratio_line, "Ratio 2.600, no gear, EGS gear 4, output 1000 rpm");
    PUT(GB_EGS_GEAR, 1000, 0x00, EGS_GEAR_REVERSE);
    speeds(1000, 800, -50);
    step(1000);
    CHECK_STR(f.ratio_line, "Ratio --, EGS gear R, output -50 rpm");
    PUT(GB_EGS_GEAR, 1000, 0x01, 0x09);
    m.raw[GB_SPEEDS].status = GB_OFF;
    step(1000);
    CHECK_STR(f.ratio_line, "Ratio --, no speeds, DA2E 0109");
    step(1001 + GB_FAST_AGE_MS);
    CHECK_STR(f.ratio_line, "Ratio --, no speeds");

    m.scan.state = SCAN_FIND;
    m.scan.next = 0xDA40;
    m.scan.found = 2;
    step(1000);
    CHECK_STR(f.scan_line, "EGS scan: finding, at DA40, 2 found");
    CHECK(f.scan_tone == GB_TONE_AMBER);
    m.scan.state = SCAN_WATCH;
    m.scan.found = 12;
    m.scan.watched = 9;
    m.scan.rounds = 4;
    m.scan.steady[0] = 31;
    m.scan.steady[3] = 120;
    step(1000);
    CHECK_STR(f.scan_line, "EGS scan: watching 9 of 12 DIDs, round 4");
    CHECK(f.scan_tone == GB_TONE_GREEN);
    CHECK_STR(f.steady_line, "Steady cycles by gear: 1:31 2:0 3:0 4:120 5:0 6:0 7:0 8:0");
    m.scan.state = SCAN_STOPPED;
    step(1000);
    CHECK_STR(f.scan_line, "EGS scan: stopped, 12 DIDs, 4 rounds");

    memset(&c, 0, sizeof c);
    c.ecu = 0x18;
    c.did = 0xDA0C;
    c.byte = 1;
    c.gears = 0x0B;
    c.value[0] = 5;
    c.value[1] = 6;
    c.value[3] = 8;
    c.value[2] = 0x77; /* not seen: not shown */
    c.samples = 140;
    c.misses = 2;
    c.returns = 3;
    m.scan.cand[0] = c;
    c.ecu = 0x12;
    c.did = 0x5881;
    c.byte = 0;
    m.scan.cand[1] = c;
    m.scan.cands = 2;
    step(1000);
    CHECK_STR(f.cand[0], "1. 18 DA0C byte 1: 1=05 2=06 3=-- 4=08 5=-- 6=-- 7=-- 8=--  ok 138/140, 3 returns");
    CHECK_STR(f.cand[1], "2. 12 5881 byte 0: 1=05 2=06 3=-- 4=08 5=-- 6=-- 7=-- 8=--  ok 138/140, 3 returns");
    CHECK_STR(f.cand[2], empty);
    CHECK(f.cand_tone[0] == GB_TONE_ACCENT && f.cand_tone[1] == GB_TONE_TEXT && f.cand_tone[2] == GB_TONE_MUTED);
    /* The widest values still fit. */
    c.gears = 0xFF;
    c.samples = 0xFFFF;
    c.misses = 0;
    c.returns = 255;
    m.scan.cand[2] = c;
    m.scan.cands = 3;
    step(1000);
    CHECK_STR(f.cand[2], "3. 12 5881 byte 0: 1=05 2=06 3=77 4=08 5=00 6=00 7=00 8=00  ok 65535/65535, 255 returns");
    /* A short buffer gets the start of the text. */
    gb_candidate_text(&c, small, sizeof small);
    CHECK_STR(small, "12 5881 byte 0: 1=0");
}

static void test_slip(void)
{
    fresh_start();
    engine(1000, 2100);
    speeds(1000, 2000, 1200);
    step(1000);
    CHECK_STR(f.rpm[0], "2100");
    CHECK_STR(f.rpm[1], "2000");
    CHECK_STR(f.rpm[2], "1200");
    CHECK_STR(f.rpm[3], "100");
    CHECK(f.bar[0] == 420 && f.bar[2] == 200 && f.bar[3] == 100);
    CHECK_STR(f.slip_caption, "SLIP \xE2\x80\xA2 MAX 100");
    /* Standing in gear: the slip is shown but is not a maximum. */
    engine(1100, 1500);
    speeds(1100, 0, 0);
    step(1100);
    CHECK_STR(f.rpm[3], "1500");
    CHECK(s.slip_max == 100);
    engine(1200, 6000);
    speeds(1200, 2000, 1200);
    step(1200);
    CHECK(f.bar[0] == 1000 && s.slip_max == 4000);
    gb_session_reset_maxima(&s);
    step(1200);
    CHECK_STR(f.slip_caption, "SLIP");
    /* Without the engine there is no slip. */
    m.raw[GB_ENGINE].status = GB_OFF;
    step(1300);
    CHECK_STR(f.rpm[0], "--");
    CHECK_STR(f.rpm[3], "--");
    CHECK(!f.rpm_valid[3] && f.rpm_valid[1]);
}

static void test_temperatures(void)
{
    fresh_start();
    step(1000);
    CHECK_STR(f.atf, "--");
    CHECK_STR(f.atf_max, "MAX --");
    CHECK_STR(f.oil, "OIL --");
    CHECK(!f.atf_valid);
    temperature(GB_ATF, 1000, 70);
    temperature(GB_OIL, 1000, 82);
    step(1000);
    CHECK_STR(f.atf, "70");
    CHECK(f.atf_needle == 70 && f.atf_valid && f.atf_tone == GB_TONE_GREEN);
    CHECK_STR(f.atf_max, "MAX 70 \xC2\xB0" "C");
    CHECK_STR(f.oil, "OIL 82 \xC2\xB0" "C");
    temperature(GB_ATF, 2000, -28);
    step(2000);
    CHECK(f.atf_needle == 0 && f.atf_tone == GB_TONE_BLUE);
    CHECK_STR(f.atf, "-28");
    CHECK_STR(f.atf_max, "MAX 70 \xC2\xB0" "C");
    temperature(GB_ATF, 3000, 152);
    step(3000);
    CHECK(f.atf_needle == 150 && f.atf_tone == GB_TONE_RED);
    CHECK_STR(f.atf_max, "MAX 152 \xC2\xB0" "C");
    temperature(GB_ATF, 4000, 110);
    step(4000);
    CHECK(f.atf_tone == GB_TONE_AMBER);
    temperature(GB_ATF, 5000, 9999);
    step(5000);
    CHECK_STR(f.atf, "--");
    CHECK(!f.atf_valid && f.atf_needle == 0);
    gb_session_reset_maxima(&s);
    step(5000);
    CHECK_STR(f.atf_max, "MAX --");
}

static void test_pills_and_lockup(void)
{
    fresh_start();
    step(1000);
    CHECK(f.kickdown == GB_PILL_UNKNOWN && f.brake == GB_PILL_UNKNOWN);
    CHECK_STR(f.lockup, "--");
    PUT(GB_KICKDOWN, 1000, 0x00, 49);
    PUT(GB_BRAKE, 1000, 0x00, 0x00);
    PUT(GB_LOCKUP, 1000, 0x00, EGS_LOCKUP_CLOSED_LOW);
    step(1000);
    CHECK(f.kickdown == GB_PILL_OFF && f.brake == GB_PILL_OFF);
    CHECK_STR(f.lockup, "LOCKED LOW");
    CHECK(f.lockup_tone == GB_TONE_GREEN);
    PUT(GB_KICKDOWN, 1000, 0x00, 50);
    PUT(GB_BRAKE, 1000, 0x00, 0x01);
    PUT(GB_LOCKUP, 1000, 0x00, EGS_LOCKUP_CONTROL_LOW);
    step(1000);
    CHECK(f.kickdown == GB_PILL_ON && f.brake == GB_PILL_ON);
    CHECK_STR(f.lockup, "CONTROLLED LOW");
    CHECK(f.lockup_tone == GB_TONE_AMBER);
    PUT(GB_LOCKUP, 1000, 0x00, 0x20);
    step(1000);
    CHECK_STR(f.lockup, "STATE 20");
}

static void test_shares(void)
{
    fresh_start();
    step(1000);
    CHECK(!f.share_valid);
    CHECK_STR(f.share_text[0], "D --");
    times(1000, 600, 300, 100);
    step(1000);
    CHECK(f.share_valid && f.share[0] == 600 && f.share[1] == 300 && f.share[2] == 100);
    CHECK_STR(f.share_text[0], "D 60%");
    CHECK_STR(f.share_text[1], "S 30%");
    CHECK_STR(f.share_text[2], "M 10%");
    times(1000, 0x80000000u, 0x40000000u, 0x40000000u);
    step(1000);
    CHECK(f.share[0] == 500 && f.share[1] == 250 && f.share[2] == 250);
    times(1000, 0, 0, 0);
    step(1000);
    CHECK(!f.share_valid);
    CHECK_STR(f.share_text[2], "M --");
}

static void test_rows_and_header(void)
{
    static const char *const status[] = {"Connecting", "Gearbox answering", "Gearbox not answering",
                                         "No connection to the car", "Diagnosis service missing"};
    unsigned i;
    fresh_start();
    for (i = 0; i <= GB_LINK_NO_SERVICE; ++i) {
        m.link = (uint8_t)i;
        step(1000);
        CHECK_STR(f.status, status[i]);
    }
    CHECK(f.status_tone == GB_TONE_RED);
    m.link = 200;
    step(1000);
    CHECK_STR(f.status, "Connecting");

    PUT(GB_EGS_GEAR, 1000, 0x00, 0x03);
    step(3500);
    CHECK_STR(f.row[GB_EGS_GEAR].request, "18: 22 DA2E");
    CHECK_STR(f.row[GB_EGS_GEAR].status, "OK");
    CHECK_STR(f.row[GB_EGS_GEAR].counts, "1/0");
    CHECK_STR(f.row[GB_EGS_GEAR].age, "2.5 s");
    CHECK_STR(f.row[GB_EGS_GEAR].data, "00 03");
    CHECK(f.row[GB_EGS_GEAR].tone == GB_TONE_GREEN);
    step(13000);
    CHECK_STR(f.row[GB_EGS_GEAR].age, "12 s");
    step(2001000);
    CHECK_STR(f.row[GB_EGS_GEAR].age, ">999 s");
    CHECK_STR(f.row[GB_SPEEDS].age, "--");
    CHECK_STR(f.row[GB_SPEEDS].status, "--");

    PUT(GB_TIMES, 1000, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16);
    step(1000);
    CHECK_STR(f.row[GB_TIMES].data, "01 02 03 04 05 06 07 08 09 0A 0B 0C");

    m.raw[GB_TIMES].status = GB_OFF;
    m.raw[GB_TIMES].nrc = 0x31;
    m.raw[GB_KICKDOWN].status = GB_NRC;
    m.raw[GB_KICKDOWN].nrc = 0x22;
    m.raw[GB_BRAKE].status = GB_SILENT;
    m.raw[GB_LOCKUP].status = GB_BAD;
    m.raw[GB_ATF].status = GB_NO_CAR;
    step(1000);
    CHECK_STR(f.row[GB_TIMES].status, "off, NRC 31");
    CHECK_STR(f.row[GB_KICKDOWN].status, "NRC 22");
    CHECK_STR(f.row[GB_BRAKE].status, "no answer");
    CHECK_STR(f.row[GB_LOCKUP].status, "bad reply");
    CHECK_STR(f.row[GB_ATF].status, "no car");

    CHECK_STR(f.row[GB_ENGINE].request, "12: 22 5955");
    CHECK_STR(f.row[GB_HU_GEAR].request, "63: 22 D031");
    CHECK_STR(f.row[GB_DDE_GEAR_INT].request, "12: 22 564F");
    CHECK_STR(f.row[GB_POSITION].request, "18: 22 DA27");
    CHECK_STR(f.row[GB_EGS_ENGINE].request, "18: 22 DA34");
    CHECK_STR(f.method, "Engine rpm: direct read of DID 5955");
    m.engine_method = GB_ENGINE_DYNAMIC;
    step(1000);
    CHECK_STR(f.row[GB_ENGINE].request, "12: 22 F303");
    CHECK_STR(f.method, "Engine rpm: dynamic DID F303 = DID 5955");
}

int main(void)
{
    test_decoders();
    test_freshness();
    test_gear_of();
    test_drive_and_hold();
    test_lever_texts();
    test_lever_sources();
    test_doubt();
    test_sources_page();
    test_slip();
    test_temperatures();
    test_pills_and_lockup();
    test_shares();
    test_rows_and_header();
    printf("gearbox: %u checks, %u failed\n", checks, failures);
    return failures != 0;
}
