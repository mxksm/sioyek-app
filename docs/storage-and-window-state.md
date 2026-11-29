# Storage and window-state maintenance

The persistence boundary separates live UI state, validated snapshots, and file
transactions. Existing `workspaces.json`, `last_document_path.txt`, local
preferences, SQLite databases, and annotation sidecars retain their formats.
There is no migration command and no relocation of user files.

## Where changes belong

| Component | Responsibility |
| --- | --- |
| `workspace_state.h/.cpp` | Workspace/pane snapshots, portable paths, reading-position codec, validation, missing-file filtering, three-way reading-state merge |
| `workspace_store.h/.cpp` | Named workspace catalog, explicit saves, recovery entry, deletion, locked reading-state updates |
| `session_store.h/.cpp` | Window session envelope and legacy decoding; one codec for both startup modes |
| `persistent_file.h/.cpp` | Locked file transactions, atomic replacement, unchanged-write suppression, local preference updates |
| `main_widget_workspaces.cpp` | Capture live views, restore documents/panes, workspace picker and rollback coordination |
| `main_widget_session.cpp` | Flush document data, collect top-level windows and write one session snapshot |
| `window_tabs.h` | Tab membership, visual order, per-pane positions, MRU cycling and selection semantics |
| `main_widget_tabs.cpp` | Tab commands, closing/reopening, canvas and recent-tab overlay |
| `main_widget_split.cpp` | Split geometry, companion restoration, focus, swapping and linked navigation |
| `main_widget_history.cpp` | Saved navigation stops and their UI; uses the shared path/view codec |
| `document.cpp` / `database.cpp` | Annotation/ink and SQLite document state; sidecar writes use the shared atomic writer |

The two thin raw-catalog helpers in `workspace_store.h` support existing tests and
diagnostics. Application code should use the repository's named operations, not
build its own catalog mutations.

## State ownership and capture

A top-level window owns tab order, recent visits, workspace identity and split
layout. Each pane owns its current PDF view, saved positions for its other tabs,
and saved navigation stops. The same PDF can have different positions in two
panes. Documents and annotations remain shared through the document manager.

`workspace_snapshot()` reads state without finishing a Ctrl+Tab cycle, moving
focus, persisting drawings or changing tab order. An explicit workspace save
calls `prepare_workspace_snapshot()` first. Periodic session and reading-state
saves only capture; they must not interrupt an in-progress keyboard interaction.

`capture_workspace()` is the JSON adapter retained for existing callers and
regression fixtures. New internal code works with `WorkspaceSnapshot` and
`PaneSnapshot`. Decoding validates the entire layout before any UI mutation.
File availability is handled separately, and unavailable pane PDFs fall back to
the persistent canvas. Parsing a workspace never creates that canvas.

## Explicit saving versus automatic progress

An explicit named save replaces the full snapshot: membership, visual order,
active pane/documents, positions, MRU, split geometry and navigation stops.
Automatic reading saves update only positions/zoom and the order of saved tabs.
Closing or opening a tab does not alter the named workspace membership. Closing
all temporary additions therefore needs no special "reattach workspace" logic.

Reading updates are a three-way merge of the saved catalog, current views and
this window's last successful baseline. Unchanged local views cannot overwrite
progress saved by a different window. Closed saved tabs keep their slots while
remaining saved tabs can be reordered. Missing/deleted catalog entries are not
recreated by autosave. A baseline advances only after a successful transaction.

The quit session captures all current state, including temporary tabs and the
latest navigation stops. Named workspace saves and quit-session recovery are
intentionally different operations. On startup, newer session reading positions
are merged into the named workspace without changing its membership.

## Selection is not always a visit

`WindowTabs::select(path, Visit::Record)` records a navigation visit.
`Visit::Preserve` updates the selected tab without promoting it in MRU order.
`add(path, false)` registers a tab without selecting it.

Split creation, collapse, reorientation and swapping run in a scoped
`rearranging_panes_` transition. Document opens and focus events during that
transition use `Visit::Preserve`. They no longer repair history by copying it out
and restoring it afterward. Explicit pane selection still records a visit.
Deferred split-focus callbacks also check a generation counter so an older
layout callback cannot override a newer user selection.

Floating text prompts return focus to their invoking pane **before** hiding.
Hiding the focused editor first can cause Qt to traverse into the companion pane
and register an unintended visit. Keep the order for every submit/cancel path.

## Disk guarantees and limits

All workspace/session/preference writes and annotation/ink sidecar saves use a
`QLockFile` beside their target, followed by `QSaveFile` atomic replacement.
Direct-write fallback is disabled. A failed write leaves the old file intact;
annotation/ink dirty flags are cleared only on success. Existing corrupt or
unsupported workspace catalogs are rejected rather than replaced with empty
data. Whole-file session replacement is last-successful-writer wins; it does not
merge windows belonging to independent application instances.

Read/modify/write operations hold the lock throughout the transaction. This
prevents separate preference changes or saves to different named workspaces from
losing each other. Whole-file writes compare in 64 KiB chunks, so unchanged
session saves do not churn the file and large drawing files do not require an
extra full-size comparison buffer. Locks are advisory; an external editor that
does not cooperate with the lock can still race a write.

These are per-file transactions, not a transaction spanning JSON, PDF sidecars
and SQLite. SQLite keeps its existing schema and transaction behavior. PDFs and
annotation paths are not migrated by this refactor.

## Compatibility and extending the schema

Workspace catalog version 1 remains current. Legacy snapshots without MRU or
split orientation still load. Session decoding accepts old path-only records,
window geometry records, CRLF, Unicode paths and embedded workspace layouts.
Unknown session metadata is not treated as a PDF filename. Workspace and pane
extension fields survive decoding/encoding; adding supported position fields
requires updating the shared view codec and its tests.

For a new persistent feature:

1. Decide whether it belongs to a document, pane, window, named workspace or
   local preference. Do not infer ownership from whichever widget handles a key.
2. Add its representation and validation at that boundary. Keep file I/O out of
   codecs and UI callbacks out of file transactions.
3. Specify whether automatic progress updates may change it. Otherwise keep it
   exclusive to an explicit workspace save or the quit session.
4. Add malformed/legacy inputs and a save/reopen regression, including both
   split panes when the feature is pane-specific.

## Verification

After building the app and its packaged Qt frameworks, run:

```sh
python3 tests/test-storage.py
python3 tests/test-workspaces.py
python3 tests/test-workspace-reading-state.py
python3 tests/test-session-restore.py
python3 tests/test-mru-tabs.py
SIOYEK_SPLIT_SWAP_ONLY=1 python3 tests/test-split-view.py
SIOYEK_SPLIT_REOPEN_ONLY=1 python3 tests/test-split-view.py
python3 tests/test-annotation-storage.py
python3 tests/test-navigation-history.py
python3 tests/test-themes.py
python3 tests/test-eraser-undo.py
```

`test-storage.py` links the actual storage objects and runs without opening PDF
windows. It checks legacy formats, malformed data, missing files, merge rules,
write failures, unchanged writes, and separate-process contention. Native UI
suites use disposable bundles and temporary document/state fixtures. Run GUI
suites sequentially so their keyboard-focus checks do not interfere.

`native_test.py` centralizes the qmake flags, linking, disposable bundle setup
and timeouts for the persistence suites. Set `SIOYEK_TEST_DEBUG=1` when debugging
a native test under LLDB. Tests should call production code, not copy function
text out of source files into a test executable.
