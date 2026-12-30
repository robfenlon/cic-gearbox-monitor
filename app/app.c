/* Gearbox Monitor: full-screen view of the ZF 8HP gearbox for CFW. API: include/cicfw/app.h of the CFW SDK.
 * The app sends no rows: CFW shows "Open Gearbox Monitor", which opens the full screen. */
#include <cicfw/app.h>

#include "gearbox.h"
#include "reader.h"
#include "view.h"

#define PAINT_MS 100u

static GbModel model;
static GbSession session;
static GbFrame frame;
static int built, shown, page = VIEW_MAIN;
static uint32_t paint_ms;

/* The snapshot first, then the clock: a reply published in between must not look newer than now. */
static void paint(void)
{
    uint32_t now;
    reader_snapshot(&model);
    now = cfw_time_ms();
    gb_session_update(&session, &model, now);
    gb_frame(&model, &session, now, &frame);
    view_apply(&frame);
    paint_ms = now;
}

static int start(void)
{
    gb_session_init(&session);
    cfw_log("Gearbox Monitor 0.1.0");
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
        if (k->steps) turn(VIEW_RAW);
        break;
    case CICFW_KEY_CCW:
        if (k->steps) turn(VIEW_MAIN);
        break;
    case CICFW_KEY_PUSH:
        if (page == VIEW_MAIN) {
            gb_session_reset_maxima(&session);
            cfw_log("session maxima reset");
            paint();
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
