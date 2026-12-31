/* Host preview of the full screen: draws app/view.c with LVGL, as the CIC does (direct mode, one full frame), for a
 * few fixed scenarios, and writes one PPM per scenario. scripts/build.sh turns them into PNG.
 * preview <width> <height> <directory> */
#include <lvgl/lvgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "egs.h"
#include "gearbox.h"
#include "view.h"

#define NOW 100000u

static lv_disp_draw_buf_t buffer;
static lv_disp_drv_t driver;
static lv_color_t *pixels;
static int width, height;

static GbModel m;
static GbSession s;
static GbFrame f;

static void flush(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *colors)
{
    (void)area; (void)colors;
    lv_disp_flush_ready(drv);
}

static void put(unsigned read, uint32_t age, const uint8_t *b, unsigned n)
{
    GbRaw *r = &m.raw[read];
    memcpy(r->data, b, n);
    r->size = (uint8_t)n;
    r->have = 1;
    r->status = GB_OK;
    r->asked_ms = r->ok_ms = NOW - age;
    r->ok += 40;
}

#define PUT(read, age, ...) do { static const uint8_t b_[] = {__VA_ARGS__}; put((read), (age), b_, sizeof b_); } while (0)

static void be16(uint8_t *b, int v)
{
    b[0] = (uint8_t)((unsigned)v >> 8);
    b[1] = (uint8_t)v;
}

static void speeds(int turbine, int output)
{
    uint8_t b[4];
    be16(b, turbine);
    be16(b + 2, output);
    put(GB_SPEEDS, 80, b, 4);
}

static void engine(int rpm)
{
    uint8_t b[2];
    be16(b, rpm * 2);
    put(GB_ENGINE, 60, b, 2);
    be16(b, rpm - 6);
    put(GB_EGS_ENGINE, 70, b, 2);
}

static void temperature(unsigned read, int celsius)
{
    uint8_t b[2];
    be16(b, celsius + EGS_TEMP_OFFSET);
    put(read, 2400, b, 2);
}

static void refuse(unsigned read, unsigned status, unsigned nrc)
{
    m.raw[read].status = (uint8_t)status;
    m.raw[read].nrc = (uint8_t)nrc;
    m.raw[read].asked_ms = NOW - 100;
    m.raw[read].fail += 3;
}

static void driving(void)
{
    memset(&m, 0, sizeof m);
    gb_session_init(&s);
    s.atf_max = 84;
    s.slip_max = 120;
    s.have_atf_max = s.have_slip_max = 1;
    m.link = GB_LINK_OK;
    PUT(GB_POSITION, 40, 0x00, EGS_POS_DRIVE);
    PUT(GB_EGS_GEAR, 60, 0x00, 0x04);
    speeds(1850, 1110);
    engine(1890);
    PUT(GB_LOCKUP, 20, 0x00, EGS_LOCKUP_CLOSED_LOW);
    PUT(GB_KICKDOWN, 300, 0x00, 0x00);
    PUT(GB_BRAKE, 300, 0x00, 0x00);
    temperature(GB_ATF, 78);
    temperature(GB_OIL, 92);
    PUT(GB_TIMES, 42000, 0x00, 0x00, 0x5D, 0xC0, 0x00, 0x00, 0x2E, 0xE0, 0x00, 0x00, 0x0F, 0xA0);
    PUT(GB_EGS_IDENT, 90000, 0x0F, 0x14, 0xB0);
    PUT(GB_DDE_GEAR, 300, 0x04);
    refuse(GB_DDE_GEAR_INT, GB_OFF, 0x31);
    refuse(GB_HU_GEAR, GB_OFF, 0);
}

static void sport(void)
{
    driving();
    PUT(GB_EGS_GEAR, 60, 0x00, 0x02);
    speeds(4100, 1300);
    engine(4180);
    PUT(GB_LOCKUP, 20, 0x00, EGS_LOCKUP_CONTROL_HIGH);
    PUT(GB_KICKDOWN, 300, 0x00, 0x64);
    temperature(GB_ATF, 112);
    PUT(GB_DDE_GEAR, 300, 0x02);
}

static void parked(void)
{
    memset(&m, 0, sizeof m);
    gb_session_init(&s);
    m.link = GB_LINK_OK;
    PUT(GB_POSITION, 40, 0x00, EGS_POS_PARK);
    PUT(GB_EGS_GEAR, 60, 0x00, 0x01);
    speeds(745, 0); /* in P the turbine turns freely with the engine */
    engine(760);
    PUT(GB_LOCKUP, 20, 0x00, EGS_LOCKUP_OPEN);
    PUT(GB_KICKDOWN, 300, 0x00, 0x00);
    PUT(GB_BRAKE, 300, 0x00, 0x01);
    temperature(GB_ATF, 9);
    temperature(GB_OIL, 11);
    refuse(GB_TIMES, GB_OFF, 0x31);
}

static void silent(void)
{
    memset(&m, 0, sizeof m);
    gb_session_init(&s);
    m.link = GB_LINK_SILENT;
    refuse(GB_POSITION, GB_SILENT, 0);
    engine(820);
    memset(&m.raw[GB_EGS_ENGINE], 0, sizeof m.raw[GB_EGS_ENGINE]);
}

static void raw(void)
{
    driving();
    m.engine_method = GB_ENGINE_DYNAMIC;
    refuse(GB_TIMES, GB_OFF, 0x31);
    refuse(GB_KICKDOWN, GB_NRC, 0x22);
    refuse(GB_BRAKE, GB_SILENT, 0);
    /* widest texts: an hour of reads, an old reply */
    m.raw[GB_SPEEDS].ok = 14400;
    m.raw[GB_SPEEDS].fail = 112;
    m.raw[GB_OIL].ok_ms = NOW - 2000000u;
}

static void candidate(unsigned i, unsigned ecu, unsigned did, unsigned byte, const uint8_t *value, unsigned samples,
                      unsigned misses, unsigned returns)
{
    MatchCand *c = &m.scan.cand[i];
    unsigned g;
    c->ecu = (uint8_t)ecu;
    c->did = (uint16_t)did;
    c->byte = (uint8_t)byte;
    for (g = 0; g < MATCH_GEARS; ++g)
        if (value[g] != 0xFF) {
            c->gears |= (uint8_t)(1u << g);
            c->value[g] = value[g];
        }
    c->samples = (uint16_t)samples;
    c->misses = (uint16_t)misses;
    c->returns = (uint8_t)returns;
    if (m.scan.cands <= i) m.scan.cands = (uint8_t)(i + 1u);
}

/* Page 3 while watching after a find, with a doubted DA27 and the widest candidate texts. */
static void sources(void)
{
    static const uint8_t egs[MATCH_GEARS] = {0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0xFF, 0xFF},
                         dde[MATCH_GEARS] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0xFF, 0xFF},
                         odd[MATCH_GEARS] = {0x31, 0x52, 0x73, 0x94, 0xB5, 0xD6, 0xFF, 0xFF};
    static const uint16_t steady[MATCH_GEARS] = {118, 204, 356, 412, 288, 97, 0, 0};
    driving();
    s.doubted = GB_DOUBT_POSITION;
    m.scan.state = SCAN_WATCH;
    m.scan.found = 12;
    m.scan.watched = 9;
    m.scan.rounds = 1874;
    memcpy(m.scan.steady, steady, sizeof steady);
    candidate(0, 0x18, 0xDA0C, 1, egs, 1475, 0, 31);
    candidate(1, 0x12, DDE_DID_ACTUAL_GEAR, 0, dde, 737, 0, 29);
    candidate(2, 0x18, 0xDA4B, 3, odd, 1475, 9, 12);
}

static int write_ppm(const char *dir, const char *name)
{
    char path[512];
    FILE *out;
    int x, y;
    snprintf(path, sizeof path, "%s/%s-%dx%d.ppm", dir, name, width, height);
    out = fopen(path, "wb");
    if (!out) return -1;
    fprintf(out, "P6\n%d %d\n255\n", width, height);
    for (y = 0; y < height; ++y)
        for (x = 0; x < width; ++x) {
            lv_color_t c = pixels[(size_t)y * (size_t)width + (size_t)x];
            unsigned char rgb[3];
            rgb[0] = c.ch.red;
            rgb[1] = c.ch.green;
            rgb[2] = c.ch.blue;
            fwrite(rgb, 1, 3, out);
        }
    return fclose(out) ? -1 : 0;
}

static int shot(const char *dir, const char *name, void (*scene)(void), int page)
{
    int i;
    scene();
    gb_session_update(&s, &m, NOW);
    gb_frame(&m, &s, NOW, &f);
    if (view_current_page() != page) view_page(page);
    view_apply(&f);
    for (i = 0; i < 10; ++i) {
        lv_tick_inc(20);
        lv_timer_handler();
    }
    return write_ppm(dir, name);
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "preview <width> <height> <directory>\n");
        return 2;
    }
    width = atoi(argv[1]);
    height = atoi(argv[2]);
    if (width < 800 || height < 480 || width > 4096 || height > 2160) return 2;
    pixels = (lv_color_t *)calloc((size_t)width * (size_t)height, sizeof *pixels);
    if (!pixels) return 3;
    lv_init();
    lv_disp_draw_buf_init(&buffer, pixels, 0, (uint32_t)width * (uint32_t)height);
    lv_disp_drv_init(&driver);
    driver.hor_res = (lv_coord_t)width;
    driver.ver_res = (lv_coord_t)height;
    driver.draw_buf = &buffer;
    driver.flush_cb = flush;
    driver.direct_mode = 1;
    if (!lv_disp_drv_register(&driver)) return 3;
    if (view_build(width, height, VIEW_MAIN)) return 3;
    if (shot(argv[3], "driving", driving, VIEW_MAIN) || shot(argv[3], "sport", sport, VIEW_MAIN) ||
        shot(argv[3], "parked", parked, VIEW_MAIN) || shot(argv[3], "silent", silent, VIEW_MAIN) ||
        shot(argv[3], "raw", raw, VIEW_RAW) || shot(argv[3], "sources", sources, VIEW_SOURCES))
        return 4;
    return 0;
}
