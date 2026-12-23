# AntTools

The shared kit under the recomp toolkits: AntiStatic (PC), AntBox (Xbox), AntStation
(PS1/PS2/PSP) and Ant2DS (3DS). Each toolkit pins an AntTools release and moves to a newer one
only when it is worked on; the farm's cross-check proves a move before it is made.
Unlicense (see LICENSE).

## In a toolkit

AntTools sits at `third_party/anttools`, a submodule checked out at a release tag:

    git submodule add https://github.com/AntAir267/AntTools.git third_party/anttools
    git -C third_party/anttools checkout v0.4.1
    git add .gitmodules third_party/anttools

and two lines in the toolkit's `.t7-needs` let the cross-check cover it:

    toolkit AntTools third_party/anttools
    smoke bash tools/export_public.sh --dry && <the toolkit's own short test>

Moving to a newer release: `git -C third_party/anttools checkout vX.Y.Z`, run the export with
`--dry`, commit. A toolkit's public copy keeps AntTools as the same submodule (this repository, at
the pinned tag), so it builds as it is; export checks that the pinned commit is one this
repository has.

## publish/: the public copy

`publish/export.py` makes the public copy of a repository from a commit, less what stays
private, and fails before writing anything if the audit finds a problem. `publish/audit.py`
checks a tree (and its git history) on its own. Both say how in their first lines.

A toolkit's `tools/export_public.sh` becomes a few lines:

    #!/usr/bin/env bash
    # tools/export_public.sh [--dry]: the public tree in work/public/AntStation (publish/export.py)
    set -eu
    cd "$(dirname "$0")/.."
    exec python3 -I third_party/anttools/publish/export.py --profile antstation \
        --out work/public/AntStation --exclude tools/export_public.sh "$@"

What always stays out (no `--exclude` needed): `CLAUDE.md`, `.t7-needs`, farm scripts
(`t7-*.sh`), `.gitmodules`, AntTools itself, and the profile's private files (each toolkit's
handoff notes; AntStation's `tests/games/`; AntBox's `tools/public/`). `--scrub FILE` publishes a
file with the maintainer's first name replaced and lines naming private folders dropped
(MCLR's DESIGN.md).

Profiles (`publish/profiles.py`): `antistatic`, `antbox`, `antstation`, `ant2ds`, `xna`, and `plain`
for a repository with no game code. A game repository uses its toolkit's profile. What each
profile adds to the shared checks is listed at the top of that file.

Reviewed data files go in `AUDIT-ALLOW` at the tree's top (`path | what it is | who approved it,
when`); only a finding by file extension can be allowed.

### Before a push
The public clone that `export.py --out` fills gets a pre-push hook (`publish/push.py`). At each push it
- checks every commit the remote doesn't have yet: its files, its message, tags, and the author's address
  (something added in one commit and removed in the next is published all the same);
- prints the full text diff and stops. Read it: patterns miss things. The same push goes through with
  `ANT_PUSH_READ=CODE`, the code it printed, which is good for exactly those commits.

A script that pushes stops there the first time and is run again with the code. For a repository pushed to
directly, with no export: `publish/push.py --install REPO --profile NAME`. Git 2.41 or newer.

A release page is published too. Check its title and notes before `gh release create` or `edit`, and what is up now:

    publish/notes.py --profile NAME --project DIR --title "Game 1.0" notes.md
    publish/notes.py --profile NAME --project DIR --published OWNER/REPO

The audit refuses names, addresses and private paths. It also refuses notes about a privacy problem, in files
and in messages, even when no name is in them: say what a script does, and keep findings in private notes.

## pad/: controllers

Every controller works, whenever it is plugged in (GAME-GOALS), as a small C API in
`pad/ant_pad.h` (the header says all of it). There are three files; add the ones you use to the
toolkit's build:
- `ant_pad.c` is the core (no SDL). Controllers come and go by identity, and every controller and
  the keyboard are merged into player 1. In split screen each player is tied to a controller's
  identity: it waits for that controller when it's unplugged, and a late controller takes a waiting
  player. It also does the dead zone, button remapping (`"A=B,B=A"`) and rumble on all of a
  player's controllers.
- `ant_pad_sdl.c` handles SDL3 gamepads (open at start, plugged in late, unplugged) and the keyboard
  as one more controller with rebindable keys (`"Space=A,Left=LX-"`). It also plays rumble.
- `ant_pad_script.c` is the scripted controller for headless tests (AntiStatic's `<PORT>_PAD`
  format: second controller, JOIN, PLUG/UNPLUG/PLUG2, `+N` from a mark, `~N` film ticks).

The toolkit keeps its own guest side: it reads `ant_pad_player_state` (or `ant_pad_slot_state`
for games that claim slots themselves) and gives the game what it expects (DirectInput
joysticks, an Xbox/PS2 pad, 3DS buttons). Buttons and axes are numbered as SDL3's, so
AntiStatic's `PAD_*` numbers carry over.

In the game loop:

    SDL_Init(... | SDL_INIT_GAMEPAD);
    ant_pad_sdl_init(ANT_PAD_SDL_KEYBOARD | (scripted ? ANT_PAD_SDL_NO_GAMEPADS : 0));
    ant_pad_script(getenv("MYPORT_PAD"));
    ...each event:  if (ant_pad_sdl_event(&e)) continue;
    ...each frame:  ant_pad_script_frame(frame); ant_pad_player_state(0, &st); -> the guest

## vk/: Vulkan bring-up and the pipeline cache

`vk/ant_vk.h` says all of it. Two files; add the ones you use:
- `ant_vk.c` handles bring-up. It loads the loader (SDL's with a window, libvulkan headless), then
  makes the instance (the window's surface extensions, and the validation layer on request or with
  `<PREFIX>_VK_VALIDATE=1`). It picks the best device that can run the toolkit, trying the next one
  when one lacks a feature; `<PREFIX>_VK_DEVICE=<name part>` overrides the choice. Then it makes
  one queue that draws and presents. The swapchain is made again on resize (checked at every
  present, since Wayland never says), on out-of-date or suboptimal, and every 30th frame while the
  surface is lost; a minimised window keeps it. Acquiring an image waits at most 250 ms. sRGB views
  of the images are optional.
- `ant_vk_cache.c` is the pipeline cache on disk. It is used only when the file is this device's
  and driver's, and saved through a temporary file of its own with fsync and rename (two copies of a
  game at once, a crash mid-write). It works with any device, including one ant_vk didn't make.

The toolkit passes its features (a `VkPhysicalDeviceFeatures2` chain) and extensions, and keeps
memory, frames, passes and pipelines. ant_vk calls Vulkan through its own function table, so
linking libvulkan, SDL's loader or the toolkit's own pointers (`AntVk.gipa`) all work alongside.

    AntVkDesc d = {.app_name = "MyPort", .window = win, .env_prefix = "MYPORT", .features = &f2,
                   .optional_ext = opt, .optional_ext_count = 1};
    AntVk vk;  if (!ant_vk_init(&d, &vk)) ...;
    ant_vk_swapchain(ANT_VK_MAILBOX_ELSE_FIFO, 0, want_srgb);   /* or ANT_VK_FIFO, ANT_VK_LOWEST_LATENCY */
    AntVkCache *pc = ant_vk_cache_open(vk.device, &vk.props, path, NULL);
    ...frame:  if (ant_vk_acquire(sem, &i)) { draw; submit signalling ant_vk_sc()->ready[i]; }
               if (ant_vk_present(ok ? i : UINT32_MAX)) remake what depends on the swapchain;
    ...end:    ant_vk_cache_close(pc, 1); ant_vk_shutdown();

## util/: PNG, WAV, logging, paths

One header, `util/ant_util.h`, and four files; add the ones you use (`ant_png.c` and `ant_wav.c`
also need `ant_path.c`):
- `ant_path.c` finds the user, cache and config folders: an env override
  (`<PREFIX>_USER_DIR`), portable mode (`portable.txt` or `data/` beside the program or
  AppImage), XDG on Linux, `%APPDATA%`/`%LOCALAPPDATA%` on Windows, and `~/Library` on macOS. No
  `HOME` means no folder, rather than `/.local`. It also does mkdir -p, path joining, a
  case-insensitive lookup of game files (an exact match first, the same answer on every host) and
  atomic writes (a temporary file, fsync, rename).
- `ant_log.c` logs with `ANT_LOG(cat, ...)` against the toolkit's own category bits, and
  `ANT_LOG_ONCE`. It writes a log file plus stderr, stamped with seconds (from the toolkit's
  virtual clock in tests) and a thread number. Repeated lines are collapsed into one count.
  `ant_log_parse("api,file")` reads a category list, and `ant_env(prefix, name)` reads
  `<PREFIX>_<NAME>` variables.
- `ant_png.c` writes RGBA, BGRA, RGB, BGR or grey from any row stride, keeps alpha if asked, and
  writes atomically. With no library it writes stored blocks; built with `-DANT_PNG_ZLIB -lz` it
  deflates. The bytes depend only on the pixels.
- `ant_wav.c` records 16-bit PCM at any rate and channel count, from s16 or float. The header is
  rewritten every second, so a killed run still plays. It has a duration cap and the 4 GB limit,
  is thread-safe, and has a watchdog-safe `ant_wav_close_nowait`.

## Tests

    make -C tests        (C tests with address/UB sanitizers, SDL3 if found; the Python tests)
    make -C tests vk     (needs a GPU)
    make -C tests util   (included in the first; its PNGs are read back by check_png.py)
