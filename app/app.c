/* Gearbox Monitor: full-screen view of the ZF 8HP gearbox for CFW. API: include/cicfw/app.h of the CFW SDK.
 * The app sends no rows: CFW shows "Open Gearbox Monitor", which opens the full screen. */
#include <cicfw/app.h>
#include <stdio.h>

#include "gearbox.h"
#include "reader.h"
#include "view.h"

#define PAINT_MS 100u
#define FOLLOW_MS (READER_KEEP_MS + 10000u) /* the reader may end a cycle after READER_KEEP_MS */

static GbModel model;
static GbSession session;
static GbFrame frame;
static int built, shown, page = VIEW_MAIN;
static uint32_t update_ms, hidden_ms;

/* The snapshot first, then the clock: a reply published in between must not look newer than now. */
static uint32_t update(void)
{
    uint32_t now;
    reader_snapshot(&model);
    now = cfw_time_ms();
    gb_session_update(&session, &model, now);
    update_ms = now;
    return now;
}

static void paint(void)
{
    uint32_t now = update();
    gb_frame(&model, &session, now, &frame);
    view_apply(&frame);
}

static void log_journey(void)
{
    char text[GB_GEARS * 12u], dur[8];
    unsigned at = 0, g;
    for (g = 0; g < GB_GEARS && at < sizeof text; ++g) {
        gb_duration_text(session.gear_time_ms[g], dur, sizeof dur);
        at += (unsigned)snprintf(text + at, sizeof text - at, " %u=%s", g + 1u, dur);
    }
    cfw_log("journey: %u shifts, time in gear%s", (unsigned)session.shifts, text);
}

static int start(void)
{
    gb_session_init(&session);
    cfw_log("Gearbox Monitor 0.3.0");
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
        hidden_ms = cfw_time_ms();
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
            log_journey();
            gb_session_reset(&session);
            cfw_log("journey and maxima reset");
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
    uint32_t now = cfw_time_ms();
    (void)elapsed;
    if ((uint32_t)(now - update_ms) < PAINT_MS) return;
    if (shown && built) paint();
    /* The reader goes on a while after the screen is left: so does the time in gear. */
    else if (!shown && (uint32_t)(now - hidden_ms) < FOLLOW_MS) update();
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
