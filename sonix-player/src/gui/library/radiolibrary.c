#include "radiolibrary.h"

#include <stdio.h>

#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/toast.h"
#include "src/gui/shell/theme.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/library/libraryradio.h"
#include "src/system/playback/device_state.h"

lv_obj_t *radiolibrary_screen;

static lv_obj_t *continuous_switch;
static lv_obj_t *mode_row;
static lv_obj_t *mode_label;

static const char *mode_name(int mode) {
	switch (mode) {
	case 1: return "Adventurous";
	case 2: return "Favorites";
	default: return "Balanced";
	}
}

static void mode_refresh(void) {
	if (!mode_label) return;
	int mode = config_get_int("player", "radio_mode", 0);
	char buf[64];
	snprintf(buf, sizeof(buf), "Radio mode: %s", mode_name(mode));
	lv_label_set_text(mode_label, buf);
}

static void mode_cycle_cb(lv_event_t *e) {
	(void)e;
	int mode = config_get_int("player", "radio_mode", 0);
	mode = (mode + 1) % 3;
	config_set_int("player", "radio_mode", mode);
	config_save();
	mode_refresh();
}

static void start_radio_cb(lv_event_t *e) {
	(void)e;
	if (!libraryradio_start()) {
		toast_error("No music in library");
		return;
	}
	player_refresh_now_playing();
	switch_screen(player_screen);
}

static void reset_session_cb(lv_event_t *e) {
	(void)e;
	libraryradio_reset_session();
}

static void continuous_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("player", "endless_shuffle", lv_obj_has_state(continuous_switch, LV_STATE_CHECKED));
	config_save();
}

void radiolibrary_init(gui_config_t *cfg) {
	lv_obj_t *content = settingsrow_page(radiolibrary_screen, cfg, "music_radio");

	settingsrow_action(content, "Start Radio", start_radio_cb, NULL);
	settingsrow_action(content, "Reset radio session", reset_session_cb, NULL);
	mode_row = settingsrow_action(content, "Radio mode: Balanced", mode_cycle_cb, NULL);
	mode_label = lv_obj_get_child(mode_row, 0);
	mode_refresh();
	settingsrow_toggle(content, "musicsettings_continuous_shuffle", &continuous_switch, continuous_cb);
	if (config_get_bool("player", "endless_shuffle", false)) {
		lv_obj_add_state(continuous_switch, LV_STATE_CHECKED);
	}

	lv_obj_t *hint = lv_label_create(content);
	lv_label_set_text(hint, "Plays random tracks from your whole library (50 at a time), no repeats in this session.\n"
	                        "Balanced: even chance + up to 5 unplayed favorites mixed in.\n"
	                        "Adventurous: prefers unheard/less-played tracks.\n"
	                        "Favorites: prefers most-played and favorited tracks (still random).");
	lv_obj_set_width(hint, lv_pct(100));
	lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
	lv_obj_set_style_text_font(hint, &font_ui_20, 0);
	lv_obj_set_style_text_color(hint, theme()->text_secondary, 0);
	lv_obj_set_style_pad_hor(hint, 8, 0);
	lv_obj_set_style_pad_top(hint, 8, 0);
}

void radiolibrary_open(void) {
	switch_screen(radiolibrary_screen);
}
