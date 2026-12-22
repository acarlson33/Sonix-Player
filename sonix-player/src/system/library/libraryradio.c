#include "libraryradio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lvgl/lvgl.h"

#include "src/system/library/library.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playlist.h"
#include "src/system/core/config.h"

#define RADIO_BATCH 50
#define RADIO_FAVORITE_MAX 5
#define RADIO_TOPUP_REMAINING 10
#define RADIO_PATH_MAX 1024

static bool radio_active;

static const char *session_paths[] = {
	"/mnt/sd_0/.local/sonix_radio_session.tsv",
	"/mnt/sd/.local/sonix_radio_session.tsv",
	"/data/sonix/.local/sonix_radio_session.tsv",
	"/tmp/sonix_radio_session.tsv",
};

static const char *session_path(void) {
	for (size_t i = 0; i < sizeof(session_paths) / sizeof(session_paths[0]); i++) {
		const char *p = session_paths[i];
		/* prefer existing .local dir; /tmp always works */
		char dir[1024];
		snprintf(dir, sizeof(dir), "%s", p);
		char *slash = strrchr(dir, '/');
		if (!slash) continue;
		*slash = '\0';
		struct stat st;
		if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) {
			return p;
		}
	}
	return "/tmp/sonix_radio_session.tsv";
}

static bool path_in_file(const char *file, const char *path) {
	if (!file || !path || !path[0]) return false;
	FILE *fp = fopen(file, "r");
	if (!fp) return false;
	char line[RADIO_PATH_MAX];
	bool found = false;
	while (fgets(line, sizeof(line), fp)) {
		size_t n = strlen(line);
		while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
		if (strcmp(line, path) == 0) { found = true; break; }
	}
	fclose(fp);
	return found;
}

static void append_path_file(const char *file, const char *path) {
	if (!file || !path || !path[0]) return;
	if (path_in_file(file, path)) return;
	FILE *fp = fopen(file, "a");
	if (!fp) return;
	fprintf(fp, "%s\n", path);
	fclose(fp);
}

void libraryradio_reset_session(void) {
	const char *p = session_path();
	unlink(p);
}

bool libraryradio_active(void) { return radio_active; }
void libraryradio_stop(void) { radio_active = false; }

static bool seen_in_list(char **list, int n, const char *path) {
	for (int i = 0; i < n; i++) {
		if (list[i] && strcmp(list[i], path) == 0) return true;
	}
	return false;
}

typedef struct {
	char *path;
} pick_row_t;

static bool pick_cb(const char *name, const char *path, const char *artist, void *user) {
	(void)name; (void)artist;
	pick_row_t *r = (pick_row_t *)user;
	if (path && path[0]) r->path = strdup(path);
	return false; /* stop after one */
}

static char *index_path_at(library_index_t *ix, int offset) {
	pick_row_t row = {0};
	if (!ix || offset < 0) return NULL;
	library_index_window(ix, offset, 1, pick_cb, &row);
	return row.path;
}

static int radio_weight(const char *path, libraryradio_mode_t mode) {
	int plays = library_play_count_for_path(path);
	bool fav = library_is_favorite_path(path);
	switch (mode) {
	case LIBRARY_RADIO_ADVENTUROUS:
		/* unheard/rare tracks get higher chance; played tracks still possible */
		return 10 + (int)(90.0 / (1.0 + (double)plays));
	case LIBRARY_RADIO_FAVORITES: {
		/* most played higher; actual favorites boosted above mere play count; unheard still possible */
		int w = 10;
		int p = plays;
		if (p > 60) p = 60;
		w += p; /* 0..60 */
		if (fav) w += 120; /* favorites outrank merely-often-played */
		return w;
	}
	case LIBRARY_RADIO_BALANCED:
	default:
		(void)fav;
		return 100;
	}
}

static int radio_wmax(libraryradio_mode_t mode) {
	switch (mode) {
	case LIBRARY_RADIO_ADVENTUROUS: return 100;
	case LIBRARY_RADIO_FAVORITES: return 190;
	default: return 100;
	}
}

static bool accept_candidate(const char *path, libraryradio_mode_t mode) {
	if (mode == LIBRARY_RADIO_BALANCED) return true;
	int w = radio_weight(path, mode);
	int max = radio_wmax(mode);
	if (w >= max) return true;
	int roll = (int)lv_rand(0, (uint32_t)max);
	return roll < w;
}

static int collect_unseen_random(library_index_t *ix, char **out, int want, int cap,
				 char **exclude, int exclude_n, const char *session, libraryradio_mode_t mode) {
	if (!ix || want <= 0) return 0;
	int count = library_index_count(ix);
	if (count <= 0) return 0;
	int tries = want * 60;
	if (tries < 200) tries = 200;
	int got = 0;
	for (int t = 0; t < tries && got < want && (exclude_n + got) < cap; t++) {
		int idx = (int)lv_rand(0, (uint32_t)(count - 1));
		char *p = index_path_at(ix, idx);
		if (!p) continue;
		if (seen_in_list(out, got, p) || seen_in_list(exclude, exclude_n, p) || path_in_file(session, p)) {
			free(p);
			continue;
		}
		if (!accept_candidate(p, mode)) {
			free(p);
			continue;
		}
		out[got++] = p;
	}
	/* fallback: linear scan to fill remaining (small libraries / many seen) */
	if (got < want) {
		for (int i = 0; i < count && got < want && (exclude_n + got) < cap; i++) {
			char *p = index_path_at(ix, i);
			if (!p) continue;
			if (seen_in_list(out, got, p) || seen_in_list(exclude, exclude_n, p) || path_in_file(session, p)) {
				free(p);
				continue;
			}
			out[got++] = p;
		}
	}
	return got;
}

static void free_paths(char **arr, int n) {
	for (int i = 0; i < n; i++) free(arr[i]);
}

bool libraryradio_start(void) {
	library_index_t *ix = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
	if (!ix) return false;
	int total = library_index_count(ix);
	if (total <= 0) { library_index_close(ix); return false; }

	libraryradio_reset_session();
	const char *session = session_path();
	libraryradio_mode_t mode = (libraryradio_mode_t)config_get_int("player", "radio_mode", LIBRARY_RADIO_BALANCED);

	char *picks[RADIO_BATCH];
	memset(picks, 0, sizeof(picks));
	int got = collect_unseen_random(ix, picks, RADIO_BATCH, RADIO_BATCH, NULL, 0, session, mode);
	library_index_close(ix);
	if (got <= 0) return false;

	/* Balanced mode: fixed small favorites injection. Favorites mode uses weighting (no cap). */
	if (mode == LIBRARY_RADIO_BALANCED) {
		library_index_t *fav = library_index_open(LIBRARY_LIST_FAVOURITES, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
		if (fav) {
			char *favp[RADIO_FAVORITE_MAX];
			memset(favp, 0, sizeof(favp));
			int fav_n = collect_unseen_random(fav, favp, RADIO_FAVORITE_MAX, RADIO_FAVORITE_MAX, picks, got, session, mode);
			library_index_close(fav);
			for (int i = 0; i < fav_n && got < RADIO_BATCH; i++) {
				if (seen_in_list(picks, got, favp[i])) { free(favp[i]); favp[i] = NULL; continue; }
				int pos = (got > 0) ? (int)lv_rand(0, (uint32_t)got) : 0;
				memmove(&picks[pos + 1], &picks[pos], (size_t)(got - pos) * sizeof(picks[0]));
				picks[pos] = favp[i];
				got++;
				favp[i] = NULL;
			}
			for (int i = 0; i < fav_n; i++) { if (favp[i]) free(favp[i]); }
		}
	}

	const char *paths[RADIO_BATCH];
	for (int i = 0; i < got; i++) paths[i] = picks[i];
	playlist_set_mode(PLAYBACK_MODE_NORMAL);
	device_state_play_list(paths, got, 0);
	radio_active = true;

	/* mark the starting track as seen now */
	char cur[RADIO_PATH_MAX];
	if (playlist_current_path(cur, sizeof(cur))) append_path_file(session, cur);

	free_paths(picks, got);
	return true;
}

void libraryradio_note_track(const char *path) {
	if (!radio_active || !path || !path[0]) return;
	append_path_file(session_path(), path);
}

void libraryradio_maybe_topup(void) {
	if (!radio_active) return;
	int count = playlist_count();
	int cur = playlist_current_index();
	if (count <= 0 || cur < 0) return;
	int remaining = count - cur - 1;
	if (remaining > RADIO_TOPUP_REMAINING) return;

	library_index_t *ix = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
	if (!ix) return;
	const char *session = session_path();
	libraryradio_mode_t mode = (libraryradio_mode_t)config_get_int("player", "radio_mode", LIBRARY_RADIO_BALANCED);

	/* collect current queue paths to avoid duplicates */
	int existing_n = count;
	char **existing = (char **)calloc((size_t)existing_n + RADIO_BATCH, sizeof(char *));
	if (!existing) { library_index_close(ix); return; }
	for (int i = 0; i < count; i++) {
		char buf[RADIO_PATH_MAX];
		if (playlist_path_at(i, buf, sizeof(buf))) existing[i] = strdup(buf);
	}

	char *picks[RADIO_BATCH];
	memset(picks, 0, sizeof(picks));
	int got = collect_unseen_random(ix, picks, RADIO_BATCH, RADIO_BATCH, existing, existing_n, session, mode);
	library_index_close(ix);
	if (got <= 0) {
		/* no unseen tracks left; if continuous shuffle is on, reset session and try once */
		if (config_get_bool("player", "endless_shuffle", false)) {
			libraryradio_reset_session();
			session = session_path();
			ix = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
			if (ix) {
				got = collect_unseen_random(ix, picks, RADIO_BATCH, RADIO_BATCH, existing, existing_n, session, mode);
				library_index_close(ix);
			}
		}
		if (got <= 0) {
			for (int i = 0; i < existing_n; i++) free(existing[i]);
			free(existing);
			return;
		}
	}

	/* Balanced mode: fixed small favorites injection. Favorites mode uses weighting (no cap). */
	if (mode == LIBRARY_RADIO_BALANCED) {
		library_index_t *fav = library_index_open(LIBRARY_LIST_FAVOURITES, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
		if (fav) {
			char *favp[RADIO_FAVORITE_MAX];
			memset(favp, 0, sizeof(favp));
			int fav_n = collect_unseen_random(fav, favp, RADIO_FAVORITE_MAX, RADIO_FAVORITE_MAX, picks, got, session, mode);
			library_index_close(fav);
			for (int i = 0; i < fav_n && got < RADIO_BATCH; i++) {
				if (seen_in_list(picks, got, favp[i]) || seen_in_list(existing, existing_n, favp[i])) { free(favp[i]); favp[i] = NULL; continue; }
				int pos = (got > 0) ? (int)lv_rand(0, (uint32_t)got) : 0;
				memmove(&picks[pos + 1], &picks[pos], (size_t)(got - pos) * sizeof(picks[0]));
				picks[pos] = favp[i];
				got++;
				favp[i] = NULL;
			}
			for (int i = 0; i < fav_n; i++) { if (favp[i]) free(favp[i]); }
		}
	}

	/* rebuild queue: remaining from current onward + new picks */
	int keep_from = cur;
	int keep_n = count - keep_from;
	int new_count = keep_n + got;
	const char **paths = (const char **)calloc((size_t)new_count, sizeof(char *));
	if (!paths) {
		for (int i = 0; i < existing_n; i++) free(existing[i]);
		free(existing);
		free_paths(picks, got);
		return;
	}
	int w = 0;
	for (int i = keep_from; i < count; i++) {
		if (existing[i]) paths[w++] = existing[i];
	}
	for (int i = 0; i < got; i++) paths[w++] = picks[i];
	playlist_load_paths(paths, w, 0);
	radio_active = true;

	free(paths);
	for (int i = 0; i < existing_n; i++) free(existing[i]);
	free(existing);
	free_paths(picks, got);
}
