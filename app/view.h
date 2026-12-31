/* Full screen of Gearbox Monitor (LVGL). It shows a GbFrame and calls no CFW service. */
#ifndef GEARBOX_VIEW_H
#define GEARBOX_VIEW_H

#include "gearbox.h"

#define VIEW_MAIN 0
#define VIEW_RAW 1
#define VIEW_SOURCES 2
#define VIEW_PAGES 3

int view_build(int width, int height, int page); /* creates and loads the screen; 0 = done */
void view_page(int page);
int view_current_page(void);
void view_apply(const GbFrame *f);

#endif
