/* Gearbox Monitor: full-screen view of the ZF 8HP gearbox for CFW. API: include/cicfw/app.h of the CFW SDK.
 * The app sends no rows: CFW shows "Open Gearbox Monitor", which opens the full screen. */
#include <cicfw/app.h>
#include <stdio.h>

#include "gearbox.h"
#include "reader.h"
#include "view.h"

#define PAINT_MS 100u
#define LOG_LEVER_MAX 200u

static GbModel model;
static GbSession session;
static GbFrame frame;
static int built, shown, page = VIEW_MAIN;
static uint32_t paint_ms;
static unsigned lever_source = 0xFFu, lever_doubted, lever_lines;

static void bytes_of(unsigned read, char *out, unsigned size)
{
    const GbRaw *r = &model.raw[read];
    if (r->have && r->size >= 2) snprintf(out, size, "%02X%02X", r->data[0], r->data[1]);
    else snprintf(out, size, "--");
}

/* Where the lever comes from, and each source found wrong, with what the gearbox said at the time. */
static void log_lever(uint32_t now)
{
    static const char letters[] = "PRND-";
    unsigned doubted = session.doubted & ~lever_doubted, source, lever;
    char sel[8], pos[8];
    int turbine = 0, output = 0;
    if (session.source == lever_source && !doubted) return;
    if (lever_lines >= LOG_LEVER_MAX) return;
    ++lever_lines;
    lever = gb_lever(&model, &session, now, &source);
    bytes_of(GB_SELECTOR, sel, sizeof sel);
    bytes_of(GB_POSITION, pos, sizeof pos);
    gb_speeds(&model, now, &turbine, &output);
    if (doubted)
        cfw_log("lever: %s%s%s doubted: DA2E %s DA27 %s output %d ratio gear %u; now from %s",
                doubted & GB_DOUBT_SELECTOR ? "DA2E" : "",
                doubted == (GB_DOUBT_SELECTOR | GB_DOUBT_POSITION) ? " " : "",
                doubted & GB_DOUBT_POSITION ? "DA27" : "", sel, pos, output, gb_gear_of(turbine, output),
                gb_source_name(source));
    else
        cfw_log("lever: from %s, %c (DA2E %s DA27 %s)", gb_source_name(source),
                letters[lever <= GB_LEVER_NONE ? lever : GB_LEVER_NONE], sel, pos);
    lever_source = session.source;
    lever_doubted = session.doubted;
}

/* The snapshot first, then the clock: a reply published in between must not look newer than now. */
static void paint(void)
{
    uint32_t now;
    reader_snapshot(&model);
    now = cfw_time_ms();
    gb_session_update(&session, &model, now);
    log_lever(now);
    gb_frame(&model, &session, now, &frame);
    view_apply(&frame);
    paint_ms = now;
}

static int start(void)
{
    gb_session_init(&session);
    cfw_log("Gearbox Monitor 0.2.0");
    return 0;
}

static int open_screen(CicFwUi *unused, int width, int height)
{
    (void)unused;
    if (view_build(width, height, page)) {
        cfw_log("view: %dx%d is not supported", width, height);
        return -1;
    }
    built = 1;
    return 0;
}

static void visible(int on)
{
    shown = on;
    if (!on) {
        reader_hide();
        return;
    }
    reader_show();
    if (built) paint();
}

static void turn(int to)
{
    if (page == to) return;
    page = to;
    view_page(page);
    paint();
}

/* Every key is used: without CFW components nothing else handles them. */
static int key(const CicFwKeyEventV1 *k)
{
    if (!k->pressed) return 1;
    switch (k->key) {
    case CICFW_KEY_BACK:
        cfw_hmi_fullscreen(0);
        break;
    case CICFW_KEY_CW:
        if (k->steps && page + 1 < VIEW_PAGES) turn(page + 1);
        break;
    case CICFW_KEY_CCW:
        if (k->steps && page > VIEW_MAIN) turn(page - 1);
        break;
    case CICFW_KEY_PUSH:
        if (page == VIEW_MAIN) {
            gb_session_reset_maxima(&session);
            cfw_log("session maxima reset");
            paint();
        } else if (page == VIEW_SOURCES) {
            int active = model.scan.state == SCAN_FIND || model.scan.state == SCAN_WATCH;
            reader_scan(!active);
            cfw_log("scan: %s asked", active ? "stop" : "start");
        }
        break;
    default:
        break;
    }
    return 1;
}

static void tick(uint32_t elapsed)
{
    (void)elapsed;
    if (shown && built && (uint32_t)(cfw_time_ms() - paint_ms) >= PAINT_MS) paint();
}

static const CfwApp app = {
    .abi = CFW_APP_ABI,
    .struct_size = sizeof(CfwApp),
    .flags = CFW_APP_OWN_UI,
    .contract = CICFW_UI_CONTRACT,
    .start = start,
    .open = open_screen,
    .visible = visible,
    .key = key,
    .tick = tick,
};

const CfwApp *cfw_app_query(void)
{
    return &app;
}
