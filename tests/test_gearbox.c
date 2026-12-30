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
    unsigned sel = 0, mode = 0, v = 0;
    int t = 0, o = 0, rpm = 0, c = 0;
    uint32_t tm[3];
    fresh_start();
    PUT(GB_SELECTOR, 1000, 0x05, 0x03);
    CHECK(gb_selector(&m, 1000, &sel, &mode) && sel == 5 && mode == 3);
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
    CHECK(gb_is_drive(3) && gb_is_drive(9) && gb_is_drive(16));
    CHECK(!gb_is_drive(2) && !gb_is_drive(10) && !gb_is_drive(15));
    CHECK(gb_unsupported(0x11) && gb_unsupported(0x12) && gb_unsupported(0x31));
    CHECK(!gb_unsupported(0x22) && !gb_unsupported(0x78));
}

static void test_drive_and_hold(void)
{
    fresh_start();
    PUT(GB_SELECTOR, 1000, 0x05, EGS_MODE_DRIVE);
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
    PUT(GB_SELECTOR, 3600, 0x00, EGS_MODE_DRIVE);
    step(3600);
    CHECK(f.gear == 'P' && f.lever == GB_LEVER_P && s.gear == 0);
    PUT(GB_SELECTOR, 3700, 0x05, EGS_MODE_DRIVE);
    step(3700);
    CHECK(f.gear == 'd');
    /* No gear without a fresh selector, whatever the speeds say. */
    speeds(9000, 2000, 1200);
    step(9000);
    CHECK(f.gear == '-' && f.gear_tone == GB_TONE_GHOST && f.lever == GB_LEVER_NONE);
    /* Replies newer than now still give the gear. */
    PUT(GB_SELECTOR, 9101, 0x05, EGS_MODE_DRIVE);
    speeds(9101, 2000, 1200);
    step(9100);
    CHECK(f.gear == '4');
    CHECK_STR(f.row[GB_SPEEDS].age, "0.0 s");
}

static void test_selector_texts(void)
{
    fresh_start();
    PUT(GB_SELECTOR, 1000, 0x05, EGS_MODE_SPORT);
    step(1000);
    CHECK(f.gear == 'd' && f.mode_tone == GB_TONE_AMBER);
    CHECK_STR(f.mode, "SPORT");
    PUT(GB_SELECTOR, 1000, 0x10, 0x07);
    step(1000);
    CHECK(f.lever == GB_LEVER_D);
    CHECK_STR(f.mode, "MODE 07");
    PUT(GB_SELECTOR, 1000, 0x01, 0x00);
    step(1000);
    CHECK(f.gear == 'r' && f.lever == GB_LEVER_R);
    CHECK_STR(f.mode, "");
    PUT(GB_SELECTOR, 1000, 0x02, 0x00);
    step(1000);
    CHECK(f.gear == 'n' && f.lever == GB_LEVER_N);
    PUT(GB_SELECTOR, 1000, 0x0A, 0x00);
    step(1000);
    CHECK(f.gear == '-' && f.lever == GB_LEVER_NONE && f.gear_tone == GB_TONE_GHOST);
    CHECK_STR(f.mode, "SEL 0A");
    fresh_start();
    step(1000);
    CHECK(f.gear == '-' && f.lever == GB_LEVER_NONE);
    CHECK(gb_segments('P') && gb_segments('d') && !gb_segments('x'));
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

    PUT(GB_SELECTOR, 1000, 0x05, 0x03);
    step(3500);
    CHECK_STR(f.row[GB_SELECTOR].request, "18: 22 DA2E");
    CHECK_STR(f.row[GB_SELECTOR].status, "OK");
    CHECK_STR(f.row[GB_SELECTOR].counts, "1/0");
    CHECK_STR(f.row[GB_SELECTOR].age, "2.5 s");
    CHECK_STR(f.row[GB_SELECTOR].data, "05 03");
    CHECK(f.row[GB_SELECTOR].tone == GB_TONE_GREEN);
    step(13000);
    CHECK_STR(f.row[GB_SELECTOR].age, "12 s");
    step(2001000);
    CHECK_STR(f.row[GB_SELECTOR].age, ">999 s");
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
    CHECK_STR(f.method, "Engine rpm: direct read of DID 5955");
    m.engine_method = GB_ENGINE_DYNAMIC;
    step(1000);
    CHECK_STR(f.row[GB_ENGINE].request, "12: 22 F304");
    CHECK_STR(f.method, "Engine rpm: dynamic DID F304 = DID 5955");
}

int main(void)
{
    test_decoders();
    test_freshness();
    test_gear_of();
    test_drive_and_hold();
    test_selector_texts();
    test_slip();
    test_temperatures();
    test_pills_and_lockup();
    test_shares();
    test_rows_and_header();
    printf("gearbox: %u checks, %u failed\n", checks, failures);
    return failures != 0;
}
