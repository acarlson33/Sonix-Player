#ifndef RADIOLIBRARY_H
#define RADIOLIBRARY_H

#include "src/gui/shell/gui.h"
#include "lvgl/lvgl.h"

extern lv_obj_t *radiolibrary_screen;

void radiolibrary_init(gui_config_t *cfg);
void radiolibrary_open(void);

#endif /* RADIOLIBRARY_H */
