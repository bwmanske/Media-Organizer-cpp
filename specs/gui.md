# GUI Requirements

Toolkit-independent. The Windows build satisfies these with Win32 +
GDI+; any toolkit (Qt, wxWidgets, SwiftUI, web) can satisfy them.

## Structure

- Single window. Tab strip with exactly these tabs, in order:
  **Dashboard, Inventory, Cleanup, Duplicates, TV, Movies, Review,
  Apply, Quarantine, Settings.**
- Tab body areas:
  - *Toolbar*: the action buttons for the active tab plus a **Cancel**
    button that is only enabled during a job. All job buttons are
    disabled while a job runs.
  - *Grid*: the active tab's plan table (sticky header, column
    scrolling, selectable rows). Each tab keeps its last plan; switching
    tabs is instant and re-renders it. Dashboard shows the inventory
    summary table instead (media_type / status / count + TOTAL).
  - *Persistent bottom bar*: scrollable log view (level-colored, newest
    at bottom, word-wrapped) and a progress bar (indeterminate when the
    job gives no percentage) plus a status line (counts, current mode,
    current tab).
- A global **Dry run** checkbox in the toolbar area, persisted to
  `config.json` immediately on change.
- Settings tab: form for the non-secret config keys (paths, flags,
  weights, templates, extension/junk lists) with Save; secrets are
  neither shown nor written (they live in env vars / `config_local.json`).
- Settings tab, **Advanced** block: every behaviour switch is a checkbox
  there, grouped in two captioned columns - *Matching & general* (split
  titles, folder series, raw title first, duplicates key, season
  folders, loose season folder names, retry unmatched TV rows, remove
  empty source dirs, organize
  partial seasons) and
  *Quarantine rules* (unusable files, unrecognized formats, unparseable
  names, low-confidence parses, re-probe before moving, then the audio
  language rule under its own sub-caption: wrong audio language,
  preferred subs count, no audio language tag, untagged subs = none,
  fold language aliases, no-dialogue exempt). The columns also hold
  their numeric fields (series folder levels; max share moved % and
  silent year <), and the no-dialogue title list is a semicolon field
  in the left-hand form. The columns sit beside the path/key fields in
  a wide window and stack under them in a narrow one; nothing is
  clipped at the minimum size.
- The "Source drives" field has a pencil edit button opening a modal
  list editor: one entry per line, edit the selected line (Update or
  Enter), add typed entries, add via the shell folder-tree picker,
  reorder (Move Up / Move Down), remove; case-insensitive duplicate
  entries are rejected. OK rewrites the `;`-joined field; the edit is
  only persisted when the user presses Save.

## Behavior

- Jobs run off the UI thread; log lines, progress, and completion are
  marshaled to the UI asynchronously (message queue / signals).
- Starting a job clears its tab's grid; completion repopulates it and
  re-enables buttons; Cancel completes the current file then stops.
- Every job run appends to the GUI log the same lines the CLI prints,
  and each run writes a log file regardless of the GUI session.
- Closing the window while a job runs requests cancel, waits briefly
  for the worker, then exits.
- Minimum sensible window size keeps toolbar + grid + log visible and the
  whole Settings form (fields + Advanced block) unclipped
  (≈ 1000×740 logical pixels).

## Look

Dark theme: near-black background, flat panel headers, blue accent for
primary actions, red for destructive (quarantine/delete/apply), muted
gridlines, dimmed disabled controls. Non-blocking font rendering with
ellipsis trimming for long cells.
