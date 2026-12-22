#ifndef LIBRARYRADIO_H
#define LIBRARYRADIO_H

#include <stdbool.h>

typedef enum {
	LIBRARY_RADIO_BALANCED = 0,
	LIBRARY_RADIO_ADVENTUROUS = 1,
	LIBRARY_RADIO_FAVORITES = 2,
} libraryradio_mode_t;

/* Whole-library radio shuffle: fills queue in batches, avoids repeats within a session. */
void libraryradio_reset_session(void);
bool libraryradio_start(void);
bool libraryradio_active(void);
void libraryradio_note_track(const char *path);
void libraryradio_maybe_topup(void);
void libraryradio_stop(void);

#endif /* LIBRARYRADIO_H */
