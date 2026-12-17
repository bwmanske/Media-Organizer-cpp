# Overview

## Purpose

Organize a personal video library: inventory files on one or more
source roots, classify each file (TV episode / movie / unknown), detect
junk and duplicates, rename and move kept files into a conventional
library layout, and route everything uncertain into a human review
queue. Every destructive operation plans first (dry run) and logs every
real change.

## Functional requirements

- FR1 — Inventory: recursively crawl each configured source root; for
  every file with a media extension, record size/mtime, probe metadata
  (ffprobe), and a name parse. Re-scans must skip unchanged
  (size+mtime) rows unless refresh is requested.
- FR2 — Cleanup: classify junk (temp extensions, name patterns,
  blacklisted filenames, too-small files, unprobes) and quarantine it
  with a reason.
- FR3 — Duplicates: exact-hash groups and same-title/season/episode
  candidate groups; rank copies by quality; quarantine the losers.
- FR4 — TV organization: for parsed TV files, confirm series/episode
  names via TVDB, group by season, rename season directory and episode
  files from templates, move into the TV destination root.
- FR5 — Movie organization: for parsed movie files, confirm title/year
  via TMDB, create `Title (Year)/` directory, move the file.
- FR6 — Review queue: export all files the automation could not resolve
  to JSON + Markdown.
- FR7 — Apply decisions: read a user-authored `decisions.json` and
  execute rename/move/quarantine/delete/keep per inventory id.
- FR8 — Dry run: every job above must have a mode where it plans,
  reports, and writes the plan table but changes nothing on disk.
  Default is dry run.
- FR9 — Persistence: inventory, caches, and an append-only actions log
  in a local relational store (SQLite in this build).
- FR10 — Interfaces: interactive GUI with per-job plan grids, live log
  and progress; plus a command-line mode exposing the same jobs for
  scripting. Both share one engine.
- FR11 — Quarantine: move files that cannot be used (ffprobe cannot read
  them, confirmed by a second probe), files whose names cannot be worked
  out, and - off by default - files whose audio is in a language outside the
  configured preferred languages with no subtitle to fall back on, into
  reason folders. Files with no spoken language (silent-era releases, audio
  tagged "no linguistic content", titles the user lists) are excepted.
  Which categories qualify is a per-category switch, the run is dry-run by
  default, and an apply run that would move more than a configurable share
  of the inventory is refused.
- FR12 — Curated source: a second list of source roots marks files that already
  belong to the finished library (the folders a Plex server serves). The scan
  records that provenance per row, and the organizing jobs skip those rows unless
  a switch allows them to be moved. A report-only job then pairs every uncurated
  title with its curated copy and says which copy is better under the copy
  preferences: encode, target resolution, audio and subtitle languages, which
  track is the default, and the anime rules about on-screen-text subtitles. It
  scores no colour information: an HDR or pixel-format difference is reported as
  something to judge by eye.
- FR13 — Inventory provenance: every row keeps the root it was crawled from, so the
  app can tell which rows belong to a source the configuration no longer names -
  rows that are still counted and still offered to quarantine, while no scan reaches
  them any more. A job lists them (report in both modes) and, in an apply run,
  deletes those rows and never their files, each deletion audited. Off by default; a
  configuration that names no root makes no row stale.

- FR14 — Split-file encodes: a file whose release name spells two or more episodes
  (`S01E29E30`) holds more than one episode, so no organizing job may treat it as one:
  the TV job leaves it where it is (switchable), and a separate job recognizes it, works
  out which part of the file each episode occupies, and plans one output file per episode.
  The parts are found from the file itself - a blackness scan of its head, middle and tail,
  a softer second scan for a fade, and the episode lengths from the metadata source only as
  a share of the file - never from the container's timestamps alone. Where a cut point had
  to be estimated, the row is reported as flagged rather than skipped or hidden. Its
  folders are configured separately from the source roots, because those files stay
  where they are and episode files are copied out of them.

- FR15 — The plan becomes files: an encode pass runs an external encoder (HandBrakeCLI,
  using a preset from the user's own HandBrake GUI) over that plan and writes one file
  per episode, without ever modifying or moving the source. Every result is verified
  before it is trusted - the encoder writes a part file, its duration is measured, and
  the planned name is reached only by renaming a part whose length matches what was
  asked for - and an estimated cut is not encoded until the user says so. The pass must
  survive what a multi-hour batch on a network share does to it: a share that blinks, an
  output still held by something when it is renamed, an encoder killed by Cancel, and a
  program closed and reopened, all without re-encoding work that is already done. An
  encoder that cannot open a long path - it has the 260-character limit NFR2 works
  around, and does not accept the extended-path spelling - is given a shorter spelling
  of the same file through a drive mapping rather than failing.

## Non-functional requirements

- NFR1 — Non-ASCII file names must survive end to end (Unicode paths;
  UTF-8 for text/JSON/storage layers).
- NFR2 - Long paths beyond the platform limit must still be operable: both when
  reading/inventorying an existing file and when moving one. The limit is 260
  characters *including the terminating NUL*, so the extended-path prefix is
  required from 260 up, and for a share it must be the `\\?\UNC\host\share` form.
- NFR2b - A source or Plex root may live on another machine (mapped drive or UNC
  share); an unreachable root is reported and skipped rather than fatal.
- NFR2c - One library must have one identity in the inventory. A row is found again
  by its path, so the same folder addressed by machine name, by its DNS-suffixed
  name, by numeric address, or by a drive letter that stands for the share must
  produce one set of rows - two spellings mean two rows and the duplicate job then
  moves a file against itself. The durable name is the share under the machine's
  name: drive letters belong to one machine (and a LAN has more drives than
  letters), and addresses are reassigned. Re-keying an inventory written under two
  spellings keeps the row holding more state. Controlled by `normalize_paths`
  (default on).
- NFR3 — Jobs must be cancellable at file boundaries without leaving
  half-moved files. From 0.18 that includes a job whose unit of work is a
  *running tool*: Cancel has to stop the child process, not wait for it, and the
  half-finished output has to be left in a state the next run can check.
- NFR4 — Never overwrite an existing destination; disambiguate with a
  suffix.
- NFR5 — Network integrations are optional at runtime: missing keys or
  offline operation must degrade to review-queue paths, not crashes.
- NFR6 — Secrets must never be written by the GUI into the shared
  config file.
- NFR7 — The program's own files (config, secrets, inventory database, logs,
  reports, queues) belong to the user, not to whichever folder the executable was
  built into: they live in a per-user home folder, the location is visible in the
  interface and on the command line, the working files can be pointed at another
  folder, and the home can be overridden for a scratch run. Moving them must not
  lose an inventory: the first run copies the previous location's files, and that
  copy does not delete or overwrite anything.

## Architecture (toolkit-independent)

```
+--------------------------------------------+
| front ends: GUI | CLI                      |
+--------------------------------------------+
| job layer: one function per FR, shared     |
|   context {config, db, logger, dryRun,     |
|            cancel flag, progress cb,       |
|            plan table out}                 |
+--------------------------------------------+
| services: inventory db, ffprobe, hashing,  |
|   http api clients (TVDB/TMDB/LLM), name   |
|   parser, path safety, file ops, reports   |
+--------------------------------------------+
```

The job layer has no UI dependency; a port only re-implements the front
end and the platform shims listed in `porting.md`.
