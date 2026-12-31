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

## Final audit (2026-04-16, pre-implementation)

Scope: #1 only (library/medialist paging + async DB). No code changed.

### Data paths / list kinds (medialist)

- `medialist_open()` (`medialist.c`) handles DB-backed lists: tracks/albums/artists/album artists/genres/years/favorites/most played/playlists. It builds a signature, picks panel (`panel_names`/`panel_tracks`/`panel_artist_albums`), then synchronously calls `library_index_open(kind, filter, filter_value, order, desc)` and `library_index_count()`.
- Playlists are DB-backed index lists (`LIBRARY_LIST_PLAYLIST`, filter value = playlist name), not `from_paths`.
- `from_paths` is only the explicit path-array mode (`medialist_open_paths()`); used by `statspage.c` for a 1-item track jump. `from_paths` skips DB index open/window/stale refresh.
- `medialisthistory.c` is a separate screen (not `medialist.c`) and uses its own history path; not part of this slice except as a later follow-up candidate.

### UI-thread DB calls / contention points

- `library_index_open()` (`library.c`) takes `db_lock` for the whole build: sets generation/domain, bumps SQLite cache (`-2048`), runs COUNT + SELECT rowid/sortkey/name query, allocates rowid array, fills rows+buckets, restores cache (`-256`), releases DB memory, unlocks. Logs when >250ms. Called from UI thread on open and stale refresh.
- `library_index_window()` takes `db_lock` per window, rejects stale generation (`ix->generation != generation[ix->domain]`), prepares row-by-id SQL once, then steps one query per row (`bind/reset/step`). Returns 0 on stale DB/mismatch; caller sees blanks/missing rows.
- `panel_refresh_stale()` (`medialist.c`) runs on UI thread: if index stale, synchronously reopens index, swaps handle, resets window/count/row bindings/index buckets, rebuilds extras/layout. Triggered by `window_update()`.
- `window_cover()` / `row_at()` synchronously fetch a 28-row band (`WINDOW_ROWS`) via `library_index_window()` when scroll moves outside cached window.
- Per-row rendering does extra DB reads on UI thread for track lists: `row_update_quality()` -> `library_track_audio()`; `row_update_duration()` -> `library_track_duration()`. Menu/actions also call DB (`library_track_album_value`, `library_fav_contains/toggle/remove_many`, `library_album_info/places`, `library_playlist_move` etc.).
- Selection gather / play menu queue operations can open/read indexes synchronously on UI thread (`sel_gather()` opens `LIBRARY_LIST_TRACKS` index per selected album/artist bucket and windows it; `menu_tracks_open()` clones/opens index; random-track path reads one window row).

### Scan/generation/lock behavior

- Generations are per-domain (`GEN_MEDIA`, `GEN_FAVOURITES`, `GEN_PLAYLISTS`) and bumped on mutations/scan phases (`bump_generation()`; scan bumps MEDIA at key points and on completion). Index stores `generation` + `domain`; stale means domain generation changed.
- Scan runs in detached background thread (`scan_launch()` -> `scan_thread_func()`), but DB access is serialized by global `db_lock` (same lock used by UI index open/window and metadata/favorites/playlist calls). This is why large scans/opens can stall UI.
- Scan/update also has cooperative stop/wait (`library_scan_stop_and_wait()` waits up to ~4s) and folder/status shared state; UI polls scan status (`libraryscan.c` timer).

### #1 implementation constraints (from audit)

- Keep `library_index_t`/window API shape usable by existing callers initially; first slice should target medialist track-list window fetch only.
- Async fetch must carry request identity (panel/list signature + kind/filter/value/order/desc + offset/count + index generation/handle identity) and drop stale responses after panel change/reopen/scan bump.
- Do not hold `db_lock` across UI callbacks; DB work stays in worker, UI apply happens on LVGL/main thread.
- Preserve stale-handle behavior: after scan/reopen generation mismatch, UI must reload/reopen rather than trust old row ids.
- `from_paths` panels and non-paged small/explicit flows can remain sync initially.
- Risk to watch: per-row `library_track_audio/duration` still synchronous even with async windowing; may need a follow-up batched metadata path if scroll remains janky.

## #1 status (implemented slices)

Host-built (`cd sonix-player && make -j4 host`) after each slice; runtime not verified on device/simulator.

- **Slice 1 (done): async window fetch in `medialist.c`**
  - Added worker-backed window requests (`window_req_*`), serial/panel/index/offset validation, and LVGL-thread apply.
  - `window_cover()` no longer calls `library_index_window()` on UI thread for DB-backed panels.
  - Stale/duplicate responses dropped by panel/index/offset/serial identity.

- **Slice 2 (done): async DB-backed list open in `medialist.c`**
  - `medialist_open()` for DB-backed lists now opens index off-thread (`open_req_*`), switches screen immediately, then applies result when request/signature still current.
  - Prevents UI-thread blocking on `library_index_open()` for normal list opens.

- **Slice 3 (done): async stale-index refresh in `medialist.c`**
  - `panel_refresh_stale()` refreshes stale indexes off-thread (`stale_req_*`); no UI-thread `library_index_open()` on stale refresh.
  - Apply guarded by panel/signature/current-index identity and pending-open state.

- **Slice 4 (done): async per-row metadata prefetch/cache**
  - Window worker prefetches track metadata (`library_track_duration`, `library_track_audio`) into `winrow_t` cache.
  - Row bind uses cached metadata when available to avoid UI-thread DB reads while scrolling track lists.

- **Follow-up slices (done, user-action DB offload in `medialist.c`)**
  - `queue_random_track()`: random pick/read moved off UI thread (clone index for track-like lists; open track index for album lists in worker).
  - `play_artist()` album-list case: `library_index_open(... LIBRARY_ORDER_ALBUM ...)` moved off UI thread; UI finishes playback switch on main thread.
  - Selection gather for album/artist/album-artist actions (`Add to queue`/`Add to playlist`/`Add to favourites`/delete confirm gather): group expansion moved off UI thread; track/playlist selections resolved immediately.
  - `album_places_load()`: `library_album_places()` DB read moved off UI thread; disc heads/track numbers applied on main thread when panel state still matches.

### Remaining / not in this pass

- Small user-action DB calls still synchronous in medialist (fav toggle/contains, album info/artist lookups, track->album lookup, playlist/fav remove mutations, some menu lookups). Low frequency but still UI-thread DB.
- `device_state_play_random_album()` does DB work (called from medialist UI callback) but is outside medialist; would need a small device_state/UI contract change to offload cleanly.
- `library_index_open()` still takes `db_lock` in worker (expected); contention remains possible during scan/other DB work, but no longer blocks LVGL thread for covered paths.
- Non-medialist screens (`search`, `playlistpage`, `radiolibrary`, etc.) may still do direct DB reads on UI thread.
- No device runtime profiling done; verify scroll/open latency and no regressions on R1/R3PII.

- **Follow-up slice (done): menu/fav/random-album UI actions**
  - Track row menu now gathers `library_fav_contains()` / `library_track_album_value()` in a worker before showing popover (`menu_open_*`).
  - Favourite toggle runs DB contains/toggle in a worker; favourites-row removal is applied on the LVGL thread (`menu_fav_*`).
  - `Play random album` now runs `device_state_play_random_album()` off the UI thread and only switches/refreshes player on UI completion (`play_menu_random_album_cb` worker).

- **Follow-up slice (done): remaining medialist DB lookups/mutations off UI thread**
  - Confirmed remove mutations (`playlists_remove_positions` / `library_fav_remove_many`) run in worker (`remove_job_*`); UI refresh/toast applied on LVGL thread.
  - Album open path now fetches `library_album_artist()` + `library_album_info()` in `open_req_main` worker and stores cached values on panel; `head_build()` uses cached info (no UI-thread DB).
  - Playlist selection path gathers selected track paths via index clone in worker (avoids uncached-window UI reads).
  - Album-head first-cover lookup uses async index read when window not cached (`head_cover_*`), avoiding sync DB/window read.

### Remaining / not in this pass (narrow)

- `library_track_album_value()` remains in `np_cache_refresh()` (medialist now-playing cache) as a single-row point lookup on track change only (not list/index/window/scan path).
- `device_state_play_random_album()` now runs off UI thread when launched from medialist, but its DB/start logic remains coupled inside device_state.
- Non-medialist screens (`search`, `playlistpage`, `radiolibrary`, etc.) may still do direct DB reads on UI thread (outside #1 medialist anchor scope).
- No device/simulator runtime verification in this environment.

## #3 status (started, low-risk slice)

Host-built (`cd sonix-player && make -j4 host`), no device/runtime verification.

- `sonix-player/src/system/library/library.c`: increased scan commit batch from 50 -> 250 (`SCAN_COMMIT_EVERY`) and log interval from 200 -> 500 (`SCAN_LOG_EVERY`) to reduce commit/fsync/lock churn and log noise during scans.
- `sonix-player/src/gui/library/libraryscan.c`: reduced scan progress poll timer from 200ms -> 500ms.

Not done (higher risk / needs measurement): true incremental full-rescan diff (avoid wipe+rebuild when possible), lock-scope batching across multiple inserts, scan/update metadata skip by mtime/size beyond existing detect-changes path, and device measurements.
