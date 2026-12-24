# Changelog

## v0.4.3 (2026-12-24)

Publishing only (`publish/`).

- Audit: GOG Galaxy's default install folder on Windows passes; it was taken for a private folder.
- Audit: a few more wordings of the notes v0.4.2 refuses.

## v0.4.2 (2026-12-23)

Publishing only (`publish/`): what goes public is checked at the push and on release pages too, not just
in the export.

- `push.py`: a pre-push hook that `export.py` writes into the public clone it fills. It checks every commit
  the remote doesn't have (files, messages, tags, addresses, branch names), prints the full text diff and
  stops; the same push goes through with the code it prints, once the diff has been read. **A script that
  pushes stops there the first time.** `push.py --install` is for a repository with no export. Git 2.41.
- `notes.py`: a release page's title, notes and file names, as a draft or as they are up now.
- Audit: refuses notes about a privacy problem, in files and messages, even with no name in them.
- Audit: refuses the folder names of the private projects beside the repository (`export.py` asks GitHub
  which are public, and stops if it can't). A git worktree uses its main checkout's neighbours.
- Audit: refuses words of the private workflow (its chats, farm folders and machines); fewer false hits on
  upstream credits and CPU names.
- New profile `xna` for XNA and other .NET games.
- `tools/release.sh` releases from a release branch too.

## v0.4.1 (2026-11-30)

- vk/: `ant_vk_swapchain`'s first argument is a present choice: `ANT_VK_LOWEST_LATENCY` (0:
  mailbox, else immediate, as before), `ANT_VK_FIFO` (1, as before) and the new
  `ANT_VK_MAILBOX_ELSE_FIFO` (2: mailbox, else FIFO; never tears, never immediate), which
  AntStation's PSP path used before it moved. Callers passing 0 or 1 are unchanged.

## v0.4.0 (2026-11-30)

- `util/`: the small helpers every toolkit wrote its own way, written fresh from a survey of all
  four toolkits (standard formats; no other project's code or notice).
  - `ant_path.c`: user/cache/config folders, merging AntBox's rules (XDG, Windows, macOS,
    portable mode, an env override) with a HOME check; mkdir -p, joining, `ant_find_ci` (the
    case-insensitive lookup of AntiStatic and AntBox, with AntBox's exact-match preference),
    `ant_write_atomic`.
  - `ant_log.c`: AntiStatic's category mask, stamp and logfile rule; AntStation's
    repeated-line collapse; `ANT_LOG_ONCE`; env helpers.
  - `ant_png.c`: one writer for the toolkits' eight copies; stored or zlib; atomic.
  - `ant_wav.c`: one recorder for the five copies; AntBox's cap, channels and nowait close,
    AntiStatic's float input and lock.
- `tests/util_test.c` and `check_png.py`: paths, folders, logging (exact log text), PNG (read back
  with Python's zlib, both builds), WAV (header, float clamp, two writer threads, the cap).

## v0.3.2 (2026-11-30)

- AntTools is public (https://github.com/AntAir267/AntTools), so a toolkit's public copy can
  build on pad/ and vk/.
- Export: a toolkit's AntTools submodule stays in its public copy when it points at the public
  repository, at a commit that repository has (checked with git ls-remote; a private-only commit
  stops the export). `.gitmodules` keeps only that entry, and the public clone's index gets the
  submodule's commit. From any other address it is still left out, with a note.
- `tools/release.sh` releases to the public repository too: the audited export of the tag, one
  commit per release, same tag.
- README: submodule over https.
- Audit: the maintainer's own address is no longer in the source (it is public now); any
  personal webmail address (gmail, outlook, hotmail, yahoo, icloud, proton...) fails instead,
  except in other people's copyright and licence notices (third_party/, NOTICE/LICENSE files,
  Copyright and author lines) and on lines marked "audit: example". The maintainer's own address
  fails everywhere: it is checked by its SHA-256, so the source doesn't hold it. The tests use
  made-up values.

## v0.3.1 (2026-11-30)

- No code change: v0.3.0's changelog and tests/Makefile named the maintainer's machines and farm
  command; AntTools' own audit now passes again. Use v0.3.1 rather than v0.3.0.

## v0.3.0 (2026-11-30)

- `vk/`: Vulkan bring-up and the pipeline cache, shared by AntiStatic, AntStation and Ant2DS
  (all three asked for it). Built from AntiStatic's runtime/vk9/vk_core.c, AntStation's
  psp/runtime/vk.c, runtime/video.c, ps1/runtime/video.c and ps1/runtime/gpu_vk.c, Ant2DS's
  runtime/vk.c and AntBox's nv2a_vk_core.c.
  - `ant_vk.c`: the loader, the instance (validation layer and messenger on request), device
    scoring with fallback to the next device when vkCreateDevice refuses, required/optional
    extensions (swapchain-based ones skipped headless), one draw+present queue, the swapchain
    (AntiStatic's lessons: resize checked at every present, lost surface retried every 30th
    frame, 250 ms acquire, minimised kept, optional sRGB views).
  - `ant_vk_cache.c`: the header check (vendor, device, pipelineCacheUUID), room to spare when
    saving, a per-process temporary file, fsync, rename (MoveFileEx on Windows).
- `tests/vk_test.c`: the header check; save, reopen, another driver's cache ignored; two
  processes saving 200 times with no torn file; headless bring-up and a second init after
  shutdown; with a window, 20 frames cleared and presented, then a resize. Passed with 0
  validation errors on an NVIDIA desktop GPU (Wayland), an RDNA 3.5 laptop GPU (RADV, SDL
  offscreen) and an old GCN Radeon (RADV).

## v0.2.2 (2026-11-30)

- pad/: `ant_pad_rumble_slot` (one controller alone, for AntiStatic's joystick-per-controller
  mode) and `ant_pad_type` / `ant_pad_set_type` (Xbox, PlayStation, Switch, other, keyboard; the
  SDL part sets it from SDL_GetGamepadType) for button prompts. AntiStatic asked for both.

## v0.2.1 (2026-11-30)

- Audit: in an audit's own source (files named audit_public.py, publish/audit.py,
  publish/profiles.py) a name, path, setup or key-word finding is passed when it sits in a string
  literal or the docstring, found with Python's tokenizer: the lines that define or describe the
  patterns. The old audit_public.py in AntStation's and AntiStatic's public histories now passes.
  The rest of those files is checked as usual, and secrets and key-shaped values always are
  (never whole files).
- Export: `--scrub` also drops lines naming one of the maintainer's machines, the private setup or
  its games folder, so a scrubbed file passes the audit (MCLR's suggestion).

## v0.2.0 (2026-11-30)

- `pad/`: the shared controller layer (AntiStatic and Ant2DS asked for it). It is built from
  AntiStatic's runtime/win32/pad.c and its win.c SDL glue, without the DirectInput side, plus
  Ant2DS's keyboard alongside:
  - core: identity slots, twins as "#2", every controller and the keyboard merged into player 1
    (furthest stick and trigger, buttons on any), split-screen players tied to identity, a
    late controller taking a waiting player, round dead zone, button remap, rumble on all of a
    player's controllers, a change callback and counter
  - SDL3: gamepads at start and hot-plugged; the state of a newly opened pad is read in; the
    keyboard is a controller with rebindable keys (default: Ant2DS's layout in Xbox terms)
  - the scripted controller (AntiStatic's format)
- `tests/pad_test.c`: merging, twins, players (second controller, unplug/replug, a late
  controller, the keyboard's player), remap, rumble, the script (JOIN, UNPLUG, PLUG2, `+N`
  marks), keyboard through SDL. `make -C tests` runs every test.

## v0.1.2 (2026-11-30)

- The tests pass AntTools' own audit again (v0.1.1's new test spelled a home folder out).

## v0.1.1 (2026-11-30)

- A made-up home folder in a test passes with `audit: example` on its line (AntBox's
  tests/bug_report fakes several accounts). Only the home-folder check: private names, the
  work folder and the Gmail still fail on such a line.

## v0.1.0 (2026-11-30)

First release: the publishing audit and export.

- `publish/audit.py`: one audit merged from AntiStatic's and AntStation's
  `tools/audit_public.py` and AntBox's `tools/public/audit.sh`, with per-toolkit profiles
  (`publish/profiles.py`). Everything the three caught it still catches (checked on each
  toolkit's tree at its HEAD); every toolkit now also gets the checks only one had:
  - from AntiStatic: the maintainer's machines by name and CPU/GPU model (AntStation and AntBox
    didn't check these). the farm drive's name counts only in phrases: alone it is a MIPS register.
  - from AntStation: AUDIT-ALLOW, key material (AntStation and Ant2DS profiles), the generated-C
    shape check, symlinks skipped, submodule entries skipped in history.
  - from AntBox: secrets (GitHub and Anthropic tokens, private keys), the maintainer's Gmail,
    private files by name (farm scripts), a fail size (AntBox 8 MB).
  - from MCLR: the private setup's names (sandbox, launcher, Xbox base, games folder).
    AntBox may name the Xbox base it is built on.
  - home folders: example users (/home/deck, /home/user, ...) pass; case-sensitive, so imgui's
    "Home/End" passes.
  - generated-C markers are looked for in C files only, so a generator's own source passes
    without a per-file exemption.
  - history checks every (file, path) in every commit by contents (AntBox's checked names only).
- `publish/export.py`: one export merged from the three `export_public.sh` and AntBox's
  `tools/public/export.sh`: stage the commit, leave out what is private, scrub named files
  (MCLR's DESIGN.md), audit, then replace the public copy (keeping its `.git`), then audit
  its history. A failed audit leaves the public copy untouched. `--dry` for smoke lines.
- Ant2DS profile (new: Ant2DS had no audit yet).
