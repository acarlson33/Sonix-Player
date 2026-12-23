# Perf rework plan

Notes for next-version perf work on HiBy R1 / R3 Pro II (slow CPU, limited RAM, LVGL UI, SQLite library). Focus is measurable UI responsiveness and idle/background cost.

## Four candidates

1. **Library/medialist rework (highest ROI)**
   - `sonix-player/src/system/library/library.c` (~8.8k LOC) + `src/gui/library/medialist.c` (~5.5k) are the hot core. Any synchronous SQLite query/sort/filter on the UI thread will show up as scroll/open lag on this hardware.
   - Rework target: paged DB cursor/windowed list (fetch N rows around viewport), async query worker, stable row IDs, and cached counts. Keep UI rendering dumb.
   - Gain: faster Music/Playlists/Artists/Albums/Search opens and smoother scrolling on big libraries. Risk: medium (behavioral regressions), but contained.

2. **Cover art pipeline (big, visible)**
   - `src/gui/nowplaying/coverloader.c` + art decode paths. Make all decode/resize/file I/O off-UI, single request queue with dedupe/cancel by screen, small RAM cache keyed by track/album+size, and reuse already-decoded sizes.
   - Gain: less jank when entering lists/now-playing, fewer repeated decodes. Risk: low-medium.

3. **Library scan/indexer**
   - `src/gui/library/libraryscan.c` and scan code in `library.c`. Batch DB writes in transactions, throttle progress/UI updates, incremental scan (mtime/size) instead of full rescans where possible.
   - Gain: much less “device feels busy” during scan/import. Risk: medium (DB correctness).

4. **Background wakeup/timer discipline (smaller but easy)**
   - Audit timers/pollers (`usleep`/periodic timers in services/UI) for fixed frequent wakeups when idle; move to event-driven where possible.
   - Gain: better idle battery/heat/responsiveness. Risk: low if done per-service.

Recommended "go ham" target: **#1 library/medialist paging + async DB**.

## Deep dive: #1 Library/medialist paging + async DB

### Why this is the top target

- Music browsing is the main UI path. It touches almost every list: tracks, albums, artists, album artists, genres, years, playlists, favourites, most played, history, search, audiobook views.
- The code size/complexity is concentrated here (`library.c` + `medialist.c`), which usually means behavior and perf bugs also concentrate here.
- Device constraint: single-core-ish feel in practice; blocking UI thread causes visible scroll hitching and delayed input.

### Current architecture (audit)

#### Data/store layer (`sonix-player/src/system/library/library.c`)

- Global SQLite handle/state: `db`, `db_file`, `db_lock` (`pthread_mutex_t`), generation counters, scan flags (`scan_db_failed`, `db_damaged` etc.).
- DB access is serialized with `db_lock` (many call sites lock around prepare/step/finalize).
- Public list API includes:
  - legacy/full iteration: `library_list()`, `library_for_each()`, `library_for_each_ordered()`
  - index/window API: `library_index_open()`, `library_index_count()`, `library_index_stale()`, `library_index_buckets()`, `library_index_window()`, `library_index_clone()`, `library_index_find_path/name()`
  - playlist page/rows APIs: `library_playlist_page()`, `library_playlist_rows()`
  - lookup helpers: track title/album/artist/audio, album info/places, etc.
- `library_index_open(...)` builds an index for a list query:
  - computes count SQL + rows SQL (`rowid, sortkey` or name column depending on list)
  - takes `db_lock`, validates `db`
  - stores domain/generation
  - executes query and builds in-memory row index (rowids; also supports buckets/sortkey behavior)
  - logs slow builds (`>250ms`) as `"library: list of %d rows built in %u ms"`
  - returns opaque `library_index_t` (caller owns/close/clone semantics)
- `library_index_window(ix, offset, count, cb, user)`:
  - bounds-checks against `ix->count`
  - builds row-by-id SQL for the list kind/value
  - takes `db_lock`
  - checks DB still open and generation not stale (`ix->generation != generation[ix->domain]`) -> returns 0 if stale
  - prepares one statement and loops rows: `sqlite3_reset` + bind rowid + step + callback
  - runs on caller thread (currently UI path via medialist)
- Staleness/generation is used to avoid reading rows from a replaced/rescanned DB/index.

#### UI list layer (`sonix-player/src/gui/library/medialist.c`)

- 3 panel objects (`panel_names`, `panel_tracks`, `panel_artist_albums`) with separate screens.
- Supports two data modes:
  - query-backed index mode (`p->ix` + `window_cover()/row_at()`)
  - direct in-memory entries mode (`p->from_paths` / `p->entries` with `load_row_cb` growing arrays up to `MAX_ENTRIES`)
- `row_at()`:
  - for `from_paths`: reads from in-memory `entries[]`
  - for index mode: ensures row is inside cached window (`window_cover()`), then returns `window[row - window_first]`
- `window_cover()`:
  - computes desired window around requested index (ROW_POOL/WINDOW_ROWS based)
  - calls `library_index_window()` and fills window rows via callback
  - updates `window_first/window_count`
- `window_update()` / scrolling (`scroll_cb`) drive visible-row binding and can trigger DB window reads when moving outside cached window.
- `medialist_open()` chooses panel by kind/filter, validates library open (`library_is_open()`), manages panel step-back history, sets panel state/signature, and loads/rebinds list.
- Additional UI features coupled into list state: sorting (name/date/year), reorder mode for playlists, selection mode, album/artist headers, A-Z index strip, play menu, track options, now-playing marker refresh.

#### Threading/ownership observations

- DB access is mutex-protected but synchronous. UI thread can block on `db_lock` when scan/other DB work is active.
- `library_index_window()` does per-row query work while holding `db_lock` for the whole window fetch loop (simple/safe, but increases contention).
- Index open does full query/index build up front (O(n) rowids) under DB lock; window fetch is O(window) but still synchronous.
- `from_paths`/entries mode keeps full arrays in memory for some flows (simple but duplicates data and has `MAX_ENTRIES` cap).

### What "done" should look like (target design)

- **UI thread never blocks on SQLite** for normal list open/scroll/search refresh.
- **Single source of truth** for list rows: query/index handle + paged window cache (no parallel full-array path unless explicitly tiny/static).
- **Stable row identity** for playback queue/current-track mapping and selection/reorder.
- **Cancel/replace** in-flight page loads when user scrolls/jumps/opens another list.
- **Bounded memory**: fixed-size row windows + small metadata caches.

### Proposed architecture (incremental)

#### 1) DB worker API (narrow)

Add an async request layer around existing library index operations:

- `library_index_open_async(spec, cb)` -> returns request/token
- `library_index_window_async(ix, offset, count, cb)`
- `library_cancel(req)` / generation token per panel
- worker thread owns SQLite calls; UI receives results via `gui_post()` callback

Keep existing sync API during migration; port screens one by one.

#### 2) Windowed list model in medialist

- Keep row pool rendering, but make window fetch async.
- State per panel: `requested_window`, `loaded_window`, `loading`, `request_id`, `stale`.
- On scroll/open: request nearest window; show placeholders/skeleton rows until loaded.
- Deduplicate requests (same offset/count/spec) and drop stale responses.

#### 3) Data model cleanup

- Prefer index mode for all DB-backed lists; reduce/retire `from_paths` full duplication where possible.
- Keep playlist reorder/write operations explicit and transactional (already present in parts) but off-UI when possible.
- Cache cheap metadata needed for row binding (title/artist/path/flags) only for current windows.

#### 4) Playback/selection correctness rules

- Queue start from list uses stable row IDs/index clone, not copied full path arrays.
- "Go to current"/playmark refresh uses rowid/path lookup via index helpers, not full scans.
- Selection/reorder operations must resolve against current generation and fail safely on stale index.

### Audit checklist (before coding)

- [ ] Map every medialist entry point (`medialist_open*`, playlist/favorites/history/most played/search) to data source (index vs from_paths).
- [ ] Count/trace all UI-thread calls into `library_*` that may touch SQLite.
- [ ] Measure current list-open and scroll behavior on device (big library): open time, scroll hitch, DB lock contention during scan.
- [ ] Identify `library_index_open()` hot queries and missing indexes (EXPLAIN QUERY PLAN on representative DB).
- [ ] Confirm row identity used by queue/playback/reorder/selection for each list kind.
- [ ] Confirm generation/stale handling covers scan completion, USB export/unmount, DB reopen.
- [ ] Define max window size / row cache budget for R1/R3 Pro II RAM.

### Implementation plan (safe slices)

1. **Instrumentation only**: log timings for index_open/window_fetch/row_bind on device build; no behavior change.
2. **Async window fetch** for one panel type (tracks list) behind existing index API.
3. **Port remaining panels** (names/albums/artists/genres/years/playlists/favorites/history/most played).
4. **Move index_open off UI thread** (bigger change; handle stale/open-cancel).
5. **Remove/limit full-array paths** (`from_paths`/MAX_ENTRIES) where safe.
6. **Re-measure** and tune window size/cache.

### Risks / gotchas

- Stale index after scan/DB close/reopen can return wrong rows unless generation checks are strict (already partially handled).
- Reorder mode and selection must not use stale row indices after async refresh.
- A-Z bucket/letter mapping depends on sortkey/collation behavior; keep behavior identical.
- Holding `db_lock` across whole window loops is simple but hurts scan/UI concurrency; moving to worker helps, but lock scope still matters.
- Large playlists/favorites imported from M3U can still pressure memory if full arrays remain.

### Suggested first audit commands/reads (next session)

- `sonix-player/src/system/library/library.h` (API contract)
- `sonix-player/src/system/library/library.c` (`library_index_open`, `library_index_window`, generation/lock/scan functions)
- `sonix-player/src/gui/library/medialist.c` (`medialist_open`, `row_at`, `window_cover`, `window_update`, load paths)
- `sonix-player/src/gui/library/libraryscan.c` (scan/update interaction)
- runtime logs for `library: list of %d rows built in %u ms` and UI stall observations on device
