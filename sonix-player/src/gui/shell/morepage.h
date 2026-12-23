#ifndef GUI_MOREPAGE_H
#define GUI_MOREPAGE_H

#include "gui.h"
#include "lvgl/lvgl.h"

/*
 * The "More" page, reached from the control centre: the things that do not
 * belong under Music or Wireless. A 2x3 grid of pages and actions, the same
 * shape as the other grids, with a title row.
 */

extern lv_obj_t *morepage_screen;

void morepage_init(gui_config_t *cfg);
void morepage_refresh(gui_config_t *cfg);

#endif /* GUI_MOREPAGE_H */
