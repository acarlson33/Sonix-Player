#include "morepage.h"

#include "lvgl/lvgl.h"

#include "src/gui/library/statspage.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/system/modules/module_registry.h"

lv_obj_t *morepage_screen;

#define MORE_MAX_TILES 16

static lv_obj_t *more_grid;
static gui_config_t *more_cfg;

static int build_entries(grid_entry_t *entries, int max_entries) {
	size_t count = module_registry_collect_more_tiles(entries, (size_t)max_entries);
	if ((int)count < max_entries) {
		entries[count++] = (grid_entry_t){"stats", &icon_menu_most_played, &statspage_screen, NULL};
	}
	return (int)count;
}

void morepage_refresh(gui_config_t *cfg) {
	if (cfg) more_cfg = cfg;
	if (!more_grid || !more_cfg) return;

	grid_entry_t entries[MORE_MAX_TILES];
	int count = build_entries(entries, MORE_MAX_TILES);
	gridpage_set_entries(more_grid, more_cfg, entries, count, 2, 4, true);
	lv_obj_invalidate(more_grid);
}

void morepage_init(gui_config_t *cfg) {
	grid_entry_t entries[MORE_MAX_TILES];
	int count = build_entries(entries, MORE_MAX_TILES);
	more_cfg = cfg;
	more_grid = gridpage_build(morepage_screen, cfg, entries, count, 2, 4, true);

	settingsrow_title(morepage_screen, cfg, "more");
}
