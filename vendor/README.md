# WCH SDK files of the core

The files under `system/<family>/` that come from WCH's SDK (EVT packages) are
kept as **WCH's files plus our patches**, the same way as in
[framework-wch-noneos-sdk](https://github.com/Community-PIO-CH32V/framework-wch-noneos-sdk):

| What | Where |
|---|---|
| WCH's files, unchanged (UTF-8, LF), in the core's folder layout | tag `wch/<family>/<release>` (an orphan commit) |
| which WCH release and file each of our files is | `vendor/manifest.json` |
| the core's changes, one per patch, with the reason in its message | `patches/<family>/*.patch` |
| tag + patches, applied | `system/<family>/` on the branch |

Files of `system/<family>/` that the manifest doesn't list are the core's own
(e.g. CH32VM00X's `LinkV002.ld`).

## Commands

```sh
python tools/wch_sdk.py check              # tree == tag + patches, for every family
python tools/wch_sdk.py diff CH32V30x      # what we changed against WCH
python tools/wch_sdk.py record CH32V30x -m "Why ..."   # after editing system/CH32V30x/: save it as the next patch
python tools/wch_sdk.py update CH32V30x <openwch commit> V3.2   # move to another WCH release
```

The tags are only a cache: a missing one is built from WCH's repository on first
use (about 20 s for all families, 1.5 s once `.cache/` holds WCH's
repositories). GitHub Actions runs `check` on every change to `system/`,
`patches/`, `vendor/` or the tool (`.github/workflows/check_wch_sdk.yml`).
`update` clones WCH's repository into `.cache/` and rebases the patches onto
the new release; a conflict stops it with instructions. Moving a family to a
newer release changes its behaviour, so do one family per pull request and
test it on hardware.

## How the patches were made

The base of each family is one WCH release, all files from one commit of
WCH's repository (openwch on GitHub), never mixed: the release the imported
`ch32*.h` declares (`__*_STDPERIPH_VERSION_MAIN/SUB`). Where WCH didn't
publish that release, or the import predates the version macros, it is the
WCH commit closest to the import as a whole; the manifest notes it:

- CH32V10x: WCH's import declares V2.0, which WCH never published; the base is
  V2.1, the next release.
- CH32V00x: no version macro yet; the base is WCH's release of 2023-01-09.
- CH32V20x: no version macro yet; WCH took the files of the C++ example
  (`C++/Use MRS Create C++ project-example/CH32V203C8T6++/`), which WCH's first
  commit (2023-02-01) ships next to an `EVT/EXAM/SRC/` of a newer release. The
  base is that C++ example; an update should move to `EVT/EXAM/SRC/`.

The patches replay the core's history of these files: the first one is the
import (WCH's own for all families but CH32V4x7, 2023/24), the others are the
later commits, with their original message and author. Patch 1 shows how the
import differs from the release: WCH's Arduino adaptation, and where WCH's
import wasn't exactly that release, those differences too (CH32V30x: the
import declares V2.2 but has an older `ch32v30x_gpio.c` without
`GPIO_IPD_Unused()`). Line endings don't count: some files were imported with
CR-only line endings and converted later.
