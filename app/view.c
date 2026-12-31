#include "view.h"

#include <lvgl/lvgl.h>
#include <string.h>

#define BG 0x050608u
#define PANEL 0x15171cu
#define PANEL2 0x1d2027u
#define EDGE 0x2a2d35u
#define SEG_OFF 0x1f2229u
#define TEXT 0xf2f5fau
#define MUTED 0x7f8a99u
#define DIM 0x3a3f4au
#define ACCENT 0x4fc3ffu
#define GREEN 0x46d39au
#define AMBER 0xffb347u
#define RED 0xff5a5au
#define BLUE 0x5b8cffu

#define PANEL_H 348
#define DEGREES "\xC2\xB0"

/* Index: GB_TONE_* */
static const uint32_t tones[] = {TEXT, MUTED, DIM, ACCENT, GREEN, AMBER, RED, BLUE};

typedef struct Geo {
    int gear_w, atf_w, digit_w, digit_h, digit_t, meter, lever_x, lever_step, status_x, share_x, share_step;
    int col[6], col_w[6];
} Geo;

static const Geo geos[2] = {
    {220, 260, 104, 176, 18, 224, 16, 30, 300, 96, 84,
     {14, 156, 240, 356, 434, 488}, {140, 82, 114, 72, 52, 272}},
    {300, 420, 140, 200, 22, 264, 24, 44, 480, 120, 110,
     {20, 200, 352, 552, 662, 762}, {178, 150, 198, 108, 98, 470}},
};

static struct View {
    const Geo *g;
    int width, page, fresh, share_w;
    lv_obj_t *screen, *main, *raw, *src;
    lv_obj_t *status_dot, *status, *page_label;
    lv_obj_t *seg[7], *lever[4], *mode, *mode_text, *kickdown, *kickdown_text, *brake, *brake_text;
    lv_obj_t *meter, *atf, *atf_unit, *atf_max, *oil;
    lv_meter_indicator_t *needle;
    lv_obj_t *caption[4], *rpm[4], *bar[4];
    lv_obj_t *lockup, *lockup_text;
    lv_obj_t *share_text[3], *share_track, *share_seg[3];
    lv_obj_t *row[GB_READS][6];
    lv_obj_t *method;
    lv_obj_t *lever_line, *ratio_line, *scan_line, *steady_line, *cand[GB_CANDIDATES];
    GbFrame last;
} v;

static lv_color_t rgb(uint32_t c)
{
    return lv_color_hex(c);
}

static lv_obj_t *plain(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius)
{
    lv_obj_t *o = plain(parent, x, y, w, h);
    lv_obj_set_style_bg_color(o, rgb(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}

static lv_obj_t *panel(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *o = box(parent, x, y, w, h, PANEL, 10);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, rgb(EDGE), 0);
    lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font, uint32_t color,
                      lv_text_align_t align, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    }
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, rgb(color), 0);
    lv_label_set_text(l, s);
    return l;
}

static void build_header(void)
{
    const Geo *g = v.g;
    text(v.screen, 16, 11, 0, &lv_font_montserrat_20, TEXT, LV_TEXT_ALIGN_LEFT, "Gearbox Monitor");
    v.status_dot = box(v.screen, g->status_x, 18, 10, 10, MUTED, LV_RADIUS_CIRCLE);
    v.status = text(v.screen, g->status_x + 18, 14, v.width - g->status_x - 18 - 16 - 180 - 8, &lv_font_montserrat_14,
                    MUTED, LV_TEXT_ALIGN_LEFT, "");
    v.page_label = text(v.screen, v.width - 16 - 180, 14, 180, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_RIGHT, "");
    box(v.screen, 0, 44, v.width, 1, EDGE, 0);
}

static void build_gear(lv_obj_t *parent, int x)
{
    static const char *const letters[4] = {"P", "R", "N", "D"};
    const Geo *g = v.g;
    int w = g->digit_w, h = g->digit_h, t = g->digit_t, gap = 2;
    int dx = (g->gear_w - w) / 2, dy = 40, side = (h - 3 * t) / 2 - 2 * gap, across = w - 2 * t - 2 * gap;
    int ly = dy + h + 18, mx = g->lever_x + 4 * g->lever_step + 6, mw = g->gear_w - mx - 12;
    int pw = (g->gear_w - 32 - 10) / 2, py = PANEL_H - 16 - 34, i;
    lv_obj_t *p = panel(parent, x, 0, g->gear_w, PANEL_H);

    text(p, 16, 12, 0, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, "GEAR");
    v.seg[0] = box(p, dx + t + gap, dy, across, t, SEG_OFF, t / 2);                       /* a */
    v.seg[1] = box(p, dx + w - t, dy + t + gap, t, side, SEG_OFF, t / 2);                 /* b */
    v.seg[2] = box(p, dx + w - t, dy + (h + t) / 2 + gap, t, side, SEG_OFF, t / 2);       /* c */
    v.seg[3] = box(p, dx + t + gap, dy + h - t, across, t, SEG_OFF, t / 2);               /* d */
    v.seg[4] = box(p, dx, dy + (h + t) / 2 + gap, t, side, SEG_OFF, t / 2);               /* e */
    v.seg[5] = box(p, dx, dy + t + gap, t, side, SEG_OFF, t / 2);                         /* f */
    v.seg[6] = box(p, dx + t + gap, dy + (h - t) / 2, across, t, SEG_OFF, t / 2);         /* g */

    for (i = 0; i < 4; ++i)
        v.lever[i] = text(p, g->lever_x + i * g->lever_step, ly, g->lever_step, &lv_font_montserrat_28, DIM,
                          LV_TEXT_ALIGN_CENTER, letters[i]);
    v.mode = box(p, mx, ly + 3, mw, 26, EDGE, 13);
    v.mode_text = text(v.mode, 0, 5, mw, &lv_font_montserrat_14, TEXT, LV_TEXT_ALIGN_CENTER, "");
    lv_obj_add_flag(v.mode, LV_OBJ_FLAG_HIDDEN);

    v.kickdown = box(p, 16, py, pw, 34, PANEL2, 17);
    v.kickdown_text = text(v.kickdown, 0, 9, pw, &lv_font_montserrat_14, DIM, LV_TEXT_ALIGN_CENTER, "KICKDOWN");
    v.brake = box(p, 16 + pw + 10, py, pw, 34, PANEL2, 17);
    v.brake_text = text(v.brake, 0, 9, pw, &lv_font_montserrat_14, DIM, LV_TEXT_ALIGN_CENTER, "BRAKE");
}

static void build_atf(lv_obj_t *parent, int x)
{
    static const struct { int from, to; uint32_t color; } zones[4] = {
        {0, 40, BLUE}, {40, 100, GREEN}, {100, 120, AMBER}, {120, 150, RED}};
    const Geo *g = v.g;
    int m = g->meter, mx = (g->atf_w - m) / 2, my = 34, cy = my + m / 2, i;
    lv_obj_t *p = panel(parent, x, 0, g->atf_w, PANEL_H), *o;
    lv_meter_scale_t *scale;

    text(p, 16, 12, 0, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, "ATF TEMPERATURE");
    o = v.meter = lv_meter_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, mx, my);
    lv_obj_set_size(o, m, m);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    /* The zone arcs sit in the padding, outside the ticks. */
    lv_obj_set_style_pad_left(o, 10, LV_PART_MAIN);
    lv_obj_set_style_pad_right(o, 10, LV_PART_MAIN);
    lv_obj_set_style_pad_top(o, 10, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(o, 10, LV_PART_MAIN);
    lv_obj_set_style_text_font(o, &lv_font_montserrat_14, LV_PART_TICKS);
    lv_obj_set_style_text_color(o, rgb(MUTED), LV_PART_TICKS);
    lv_obj_set_style_width(o, 16, LV_PART_INDICATOR);
    lv_obj_set_style_height(o, 16, LV_PART_INDICATOR);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(o, rgb(EDGE), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_INDICATOR);
    scale = lv_meter_add_scale(o);
    lv_meter_set_scale_ticks(o, scale, 16, 2, 8, rgb(DIM));
    lv_meter_set_scale_major_ticks(o, scale, 3, 3, 14, rgb(MUTED), 12);
    lv_meter_set_scale_range(o, scale, 0, 150, 270, 135);
    for (i = 0; i < 4; ++i) {
        lv_meter_indicator_t *arc = lv_meter_add_arc(o, scale, 6, rgb(zones[i].color), 10);
        lv_meter_set_indicator_start_value(o, arc, zones[i].from);
        lv_meter_set_indicator_end_value(o, arc, zones[i].to);
    }
    v.needle = lv_meter_add_needle_line(o, scale, 4, rgb(TEXT), -28);
    v.needle->opa = LV_OPA_TRANSP; /* no needle without a temperature: a needle at 0 would read as 0 degrees */
    lv_meter_set_indicator_value(o, v.needle, 0);

    v.atf = text(p, mx, cy + m / 9, m, &lv_font_montserrat_40, MUTED, LV_TEXT_ALIGN_CENTER, "--");
    v.atf_unit = text(p, mx, cy + m / 9 + 44, m, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_CENTER, DEGREES "C");
    v.atf_max = text(p, 8, my + m + 12, g->atf_w / 2 - 8, &lv_font_montserrat_20, MUTED, LV_TEXT_ALIGN_CENTER, "");
    v.oil = text(p, g->atf_w / 2, my + m + 12, g->atf_w / 2 - 8, &lv_font_montserrat_20, MUTED, LV_TEXT_ALIGN_CENTER, "");
}

static void build_rpm(lv_obj_t *parent, int x, int w)
{
    static const char *const names[4] = {"ENGINE", "TURBINE", "OUTPUT", "SLIP"};
    static const uint32_t colors[4] = {ACCENT, ACCENT, GREEN, AMBER};
    lv_obj_t *p = panel(parent, x, 0, w, PANEL_H);
    int i;

    text(p, 16, 12, 0, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, "SPEEDS, RPM");
    for (i = 0; i < 4; ++i) {
        int y = 36 + i * 62;
        lv_obj_t *b;
        v.caption[i] = text(p, 16, y + 12, w - 32 - 112, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, names[i]);
        v.rpm[i] = text(p, w - 16 - 110, y, 110, &lv_font_montserrat_28, DIM, LV_TEXT_ALIGN_RIGHT, "--");
        b = v.bar[i] = lv_bar_create(p);
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b, 16, y + 40);
        lv_obj_set_size(b, w - 32, 8);
        lv_bar_set_range(b, 0, 1000);
        lv_obj_set_style_bg_color(b, rgb(SEG_OFF), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(b, 4, LV_PART_MAIN);
        lv_obj_set_style_bg_color(b, rgb(colors[i]), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_radius(b, 4, LV_PART_INDICATOR);
        lv_bar_set_value(b, 0, LV_ANIM_OFF);
    }
    text(p, 16, 290, 0, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, "CONVERTER LOCK-UP");
    v.lockup = box(p, 16, 308, w - 32, 30, PANEL2, 15);
    v.lockup_text = text(v.lockup, 0, 7, w - 32, &lv_font_montserrat_14, DIM, LV_TEXT_ALIGN_CENTER, "--");
}

static void build_shares(lv_obj_t *parent)
{
    static const uint32_t colors[3] = {ACCENT, AMBER, BLUE};
    const Geo *g = v.g;
    int w = v.width - 32, bx = g->share_x + 3 * g->share_step + 8, i;
    lv_obj_t *p = panel(parent, 16, PANEL_H + 12, w, 56);

    text(p, 16, 20, 0, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, "TIME IN");
    for (i = 0; i < 3; ++i)
        v.share_text[i] = text(p, g->share_x + i * g->share_step, 15, g->share_step, &lv_font_montserrat_20, MUTED,
                               LV_TEXT_ALIGN_LEFT, "");
    v.share_w = w - bx - 16;
    v.share_track = box(p, bx, 20, v.share_w, 14, SEG_OFF, 2);
    for (i = 0; i < 3; ++i) {
        v.share_seg[i] = box(v.share_track, 0, 0, 1, 14, colors[i], 0);
        lv_obj_add_flag(v.share_seg[i], LV_OBJ_FLAG_HIDDEN);
    }
}

/* A page with the reads from to to - 1 as rows; returns its panel. */
static lv_obj_t *build_table(lv_obj_t **page, unsigned from, unsigned to)
{
    static const char *const heads[6] = {"READ", "REQUEST", "STATUS", "OK/FAIL", "AGE", "LAST REPLY, DATA BYTES"};
    const Geo *g = v.g;
    lv_obj_t *p;
    unsigned i;
    int c;

    *page = plain(v.screen, 0, 52, v.width, 428);
    p = panel(*page, 16, 0, v.width - 32, 416);
    for (c = 0; c < 6; ++c)
        text(p, g->col[c], 10, g->col_w[c], &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, heads[c]);
    box(p, 10, 32, v.width - 54, 1, EDGE, 0);
    for (i = from; i < to; ++i) {
        int y = 40 + (int)(i - from) * 33;
        v.row[i][0] = text(p, g->col[0], y, g->col_w[0], &lv_font_montserrat_20, TEXT, LV_TEXT_ALIGN_LEFT,
                           gb_reads[i].name);
        for (c = 1; c < 6; ++c)
            v.row[i][c] = text(p, g->col[c], c == 2 ? y : y + 4, g->col_w[c],
                               c == 2 ? &lv_font_montserrat_20 : &lv_font_montserrat_14, c == 5 ? TEXT : MUTED,
                               LV_TEXT_ALIGN_LEFT, "");
    }
    return p;
}

static void build_raw(void)
{
    lv_obj_t *p = build_table(&v.raw, 0, GB_MAIN_READS);
    int x = v.g->col[0], w = v.width - 64;
    v.method = text(p, x, 346, w, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, "");
    text(p, x, 372, w, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT,
         "Turn: page    Push on page 1: reset maxima    Back: close");
}

static void build_sources(void)
{
    lv_obj_t *p = build_table(&v.src, GB_MAIN_READS, GB_READS);
    int x = v.g->col[0], w = v.width - 64, y = 40 + (GB_READS - GB_MAIN_READS) * 33 + 2;
    unsigned i;
    box(p, 10, y, v.width - 54, 1, EDGE, 0);
    v.lever_line = text(p, x, y + 6, w * 2 / 5 - 8, &lv_font_montserrat_14, TEXT, LV_TEXT_ALIGN_LEFT, "");
    v.ratio_line = text(p, x + w * 2 / 5, y + 6, w - w * 2 / 5, &lv_font_montserrat_14, TEXT, LV_TEXT_ALIGN_LEFT, "");
    v.scan_line = text(p, x, y + 26, w, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, "");
    v.steady_line = text(p, x, y + 46, w, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, "");
    for (i = 0; i < GB_CANDIDATES; ++i)
        v.cand[i] = text(p, x, y + 68 + (int)i * 20, w, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT, "");
    text(p, x, 372, w, &lv_font_montserrat_14, MUTED, LV_TEXT_ALIGN_LEFT,
         "Turn: page    Push: start or stop the EGS scan    Back: close");
}

int view_build(int width, int height, int page)
{
    lv_obj_t *s;
    int rpm_w;
    if (width < 800 || height < 480) return -1;
    memset(&v, 0, sizeof v);
    v.g = &geos[width >= 1280];
    v.width = width >= 1280 ? 1280 : 800;
    s = v.screen = lv_obj_create(NULL);
    lv_obj_remove_style_all(s);
    lv_obj_set_style_bg_color(s, rgb(BG), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0); /* LVGL draws straight into the frame */
    lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);

    build_header();
    v.main = plain(s, 0, 52, v.width, 428);
    rpm_w = v.width - 64 - v.g->gear_w - v.g->atf_w;
    build_gear(v.main, 16);
    build_atf(v.main, 32 + v.g->gear_w);
    build_rpm(v.main, 48 + v.g->gear_w + v.g->atf_w, rpm_w);
    build_shares(v.main);
    build_raw();
    build_sources();

    v.fresh = 1;
    view_page(page);
    lv_scr_load(s);
    return 0;
}

void view_page(int page)
{
    static const char *const labels[VIEW_PAGES] = {"1/3", "RAW READS   2/3", "GEAR SOURCES   3/3"};
    lv_obj_t *pages[VIEW_PAGES];
    int i;
    v.page = page >= 0 && page < VIEW_PAGES ? page : VIEW_MAIN;
    if (!v.screen) return;
    v.fresh = 1;
    pages[VIEW_MAIN] = v.main;
    pages[VIEW_RAW] = v.raw;
    pages[VIEW_SOURCES] = v.src;
    for (i = 0; i < VIEW_PAGES; ++i)
        if (i != v.page) lv_obj_add_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(pages[v.page], LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(v.page_label, labels[v.page]);
}

int view_current_page(void)
{
    return v.page;
}

#define CHANGED(field) (v.fresh || memcmp(&f->field, &v.last.field, sizeof f->field))
#define TEXT_CHANGED(field) (v.fresh || strcmp(f->field, v.last.field))

static void set_text(lv_obj_t *label, const char *s, uint32_t color)
{
    lv_label_set_text(label, s);
    lv_obj_set_style_text_color(label, rgb(color), 0);
}

static void set_pill(lv_obj_t *pill, lv_obj_t *label, unsigned state, uint32_t on)
{
    lv_obj_set_style_bg_color(pill, rgb(state == GB_PILL_ON ? on : PANEL2), 0);
    lv_obj_set_style_text_color(label, rgb(state == GB_PILL_ON ? BG : state == GB_PILL_OFF ? MUTED : DIM), 0);
}

static void apply_main(const GbFrame *f)
{
    unsigned i;
    if (CHANGED(gear) || CHANGED(gear_tone)) {
        uint16_t lit = gb_segments(f->gear);
        for (i = 0; i < 7; ++i)
            lv_obj_set_style_bg_color(v.seg[i], rgb(lit >> i & 1u ? tones[f->gear_tone] : SEG_OFF), 0);
    }
    if (CHANGED(lever))
        for (i = 0; i < 4; ++i) lv_obj_set_style_text_color(v.lever[i], rgb(i == f->lever ? ACCENT : DIM), 0);
    if (TEXT_CHANGED(mode) || CHANGED(mode_tone)) {
        if (!f->mode[0]) {
            lv_obj_add_flag(v.mode, LV_OBJ_FLAG_HIDDEN);
        } else {
            int muted = f->mode_tone == GB_TONE_MUTED;
            lv_obj_set_style_bg_color(v.mode, rgb(muted ? EDGE : tones[f->mode_tone]), 0);
            set_text(v.mode_text, f->mode, muted ? TEXT : BG);
            lv_obj_clear_flag(v.mode, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (CHANGED(kickdown)) set_pill(v.kickdown, v.kickdown_text, f->kickdown, AMBER);
    if (CHANGED(brake)) set_pill(v.brake, v.brake_text, f->brake, RED);

    if (TEXT_CHANGED(atf) || CHANGED(atf_tone)) {
        set_text(v.atf, f->atf, tones[f->atf_tone]);
        lv_obj_set_style_text_color(v.atf_unit, rgb(f->atf_valid ? MUTED : DIM), 0);
    }
    if (CHANGED(atf_needle) || CHANGED(atf_valid)) {
        v.needle->opa = f->atf_valid ? LV_OPA_COVER : LV_OPA_TRANSP;
        lv_meter_set_indicator_value(v.meter, v.needle, f->atf_needle);
        lv_obj_invalidate(v.meter);
    }
    if (TEXT_CHANGED(atf_max)) set_text(v.atf_max, f->atf_max, MUTED);
    if (TEXT_CHANGED(oil)) set_text(v.oil, f->oil, MUTED);

    for (i = 0; i < 4; ++i) {
        if (TEXT_CHANGED(rpm[i]) || CHANGED(rpm_valid[i])) set_text(v.rpm[i], f->rpm[i], f->rpm_valid[i] ? TEXT : DIM);
        if (CHANGED(bar[i])) lv_bar_set_value(v.bar[i], f->bar[i], LV_ANIM_OFF);
    }
    if (TEXT_CHANGED(slip_caption)) lv_label_set_text(v.caption[3], f->slip_caption);
    if (TEXT_CHANGED(lockup) || CHANGED(lockup_tone)) set_text(v.lockup_text, f->lockup, tones[f->lockup_tone]);

    if (CHANGED(share) || CHANGED(share_valid)) {
        int x = 0;
        for (i = 0; i < 3; ++i) {
            int w = f->share_valid ? (int)f->share[i] * v.share_w / 1000 : 0;
            if (f->share_valid && i == 2) w = v.share_w - x;
            if (w <= 0) {
                lv_obj_add_flag(v.share_seg[i], LV_OBJ_FLAG_HIDDEN);
                continue;
            }
            lv_obj_set_pos(v.share_seg[i], x, 0);
            lv_obj_set_width(v.share_seg[i], w);
            lv_obj_clear_flag(v.share_seg[i], LV_OBJ_FLAG_HIDDEN);
            x += w;
        }
    }
    for (i = 0; i < 3; ++i)
        if (TEXT_CHANGED(share_text[i]) || CHANGED(share_valid))
            set_text(v.share_text[i], f->share_text[i], f->share_valid ? TEXT : DIM);
}

static void apply_rows(const GbFrame *f, unsigned from, unsigned to)
{
    unsigned i;
    for (i = from; i < to; ++i) {
        const GbRowText *r = &f->row[i], *was = &v.last.row[i];
        if (v.fresh || strcmp(r->request, was->request)) lv_label_set_text(v.row[i][1], r->request);
        if (v.fresh || strcmp(r->status, was->status) || r->tone != was->tone)
            set_text(v.row[i][2], r->status, tones[r->tone]);
        if (v.fresh || strcmp(r->counts, was->counts)) lv_label_set_text(v.row[i][3], r->counts);
        if (v.fresh || strcmp(r->age, was->age)) lv_label_set_text(v.row[i][4], r->age);
        if (v.fresh || strcmp(r->data, was->data)) lv_label_set_text(v.row[i][5], r->data);
    }
}

static void apply_raw(const GbFrame *f)
{
    apply_rows(f, 0, GB_MAIN_READS);
    if (TEXT_CHANGED(method)) lv_label_set_text(v.method, f->method);
}

static void apply_sources(const GbFrame *f)
{
    unsigned i;
    apply_rows(f, GB_MAIN_READS, GB_READS);
    if (TEXT_CHANGED(lever_line)) lv_label_set_text(v.lever_line, f->lever_line);
    if (TEXT_CHANGED(ratio_line)) lv_label_set_text(v.ratio_line, f->ratio_line);
    if (TEXT_CHANGED(scan_line) || CHANGED(scan_tone)) set_text(v.scan_line, f->scan_line, tones[f->scan_tone]);
    if (TEXT_CHANGED(steady_line)) lv_label_set_text(v.steady_line, f->steady_line);
    for (i = 0; i < GB_CANDIDATES; ++i)
        if (TEXT_CHANGED(cand[i]) || CHANGED(cand_tone[i])) set_text(v.cand[i], f->cand[i], tones[f->cand_tone[i]]);
}

void view_apply(const GbFrame *f)
{
    if (!v.screen) return;
    if (TEXT_CHANGED(status) || CHANGED(status_tone)) {
        set_text(v.status, f->status, tones[f->status_tone]);
        lv_obj_set_style_bg_color(v.status_dot, rgb(tones[f->status_tone]), 0);
    }
    /* Only the page on screen; view_page makes the next frame complete. */
    if (v.page == VIEW_RAW) apply_raw(f);
    else if (v.page == VIEW_SOURCES) apply_sources(f);
    else apply_main(f);
    v.last = *f;
    v.fresh = 0;
}
