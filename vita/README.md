# PS Vita and Vita TV

Work in progress. There is no playable game here yet: the only program is a **speed test**. It runs the real translated game on the console, without picture or sound, replays a recorded playthrough
as fast as the CPU can, and reports how long a game frame takes. The original game draws 30 frames a second, so a frame may take 33.3 ms, and a playable port also needs time for drawing.

## Build

1. [VitaSDK](https://vitasdk.org) in `$VITASDK` or `~/vitasdk`.
2. The translated game in `generated/`: build the macOS version once (`scripts/macos/build.sh`).
3. `scripts/vita/build.sh` makes `build-vita/vita/umbrella-speedtest.vpk`. The package holds the translated program, so it is made from your own disc and is not to be shared.

### Faster variants

These need the game translated for the Vita (`translator --target vita` with `project/uc.cfg`, `hle.cfg` and `vita.cfg`) and `-DUC_VITA_CODE=ON -DUC_GENERATED_DIR=<folder>`.

- **Raw command stream:** translate with `project/gx-stream.cfg` as the last cfg into a folder of its own and add `-DUC_GX_STREAM=ON`. The graphics front end then runs on another core.
- **Profile-guided build:** `scripts/vita/pgo.sh generate <options>`, play the recording with `build-vita-pgo-gen`, fetch `ux0:data/umbrella/pgo.stream`, then `pgo.sh merge <file>` and `pgo.sh use <options>`. The result is in `build-vita-pgo`. Make a new profile after every change of the sources or options.

- **With a picture:** `-DUC_VITA_DRAW=ON` draws the frames with vitaGL (`docs/spikes/V2-vita-renderer.md`). It needs your own `libshacccg.suprx`. The first run of a scene compiles its programs and takes minutes; later runs find them in `programs.bin` and can be timed. `env UC_SHOTS 300` saves every 300th picture. `separate` in `bench.txt` is for Vita3K.

`docs/spikes/V1-vita-cpu-and-translator.md` has the design and the measurements.

## Run

The console needs to be able to run homebrew. Install the package with VitaShell and copy these to `ux0:data/umbrella/`:

| | |
|---|---|
| `DATA/` | `sys/main.dol`, `sys/boot.bin` and `files/` from your own disc. The replay opens few of the files; `uc_replay` lists them (`[dvd] open ...`) |
| `bench.demo` | the recorded inputs |
| `saves/` | the save folder the recording started from (the game may write to it: keep a copy) |
| `bench.txt` | optional: `stop 9000` ends the test at that retrace (60 per game second); `expect 1200 814` stops with an error unless the frames of that second have about so many draws, which shows that the recorded game is really playing ; `profile` samples the game thread and reads the CPU counters; `env NAME VALUE` sets an environment variable |

The screen shows the time per frame while it runs. The full table is in `ux0:data/umbrella/bench.log`; the last line starts with `RESULT`. START leaves the program at the end.

## Record and check on a computer

    cd scripts && python -m uctest run autoplay --speed 8 --god --skip-tutorials --from <saves> \
        --game-arg=--deterministic --game-arg=--fps-limit --game-arg=30 --game-arg=--demo-record --game-arg=<bench.demo>
    cmake -B build-macos-vita <the options of scripts/macos/build.sh> -DUC_COMPACT_MEMORY=ON -DUC_RELAXED_FMA=ON
    ninja -C build-macos-vita uc_replay
    build-macos-vita/game/uc_replay <DATA folder> <bench.demo> <copy of the saves> 9000

`uc_replay` is the same program as on the console. Its frame and draw counts per game second must match the console's log: a difference means the translation computes something else there.

## How it differs from the other builds

- `UC_COMPACT_MEMORY` (`runtime/guest_base.h`): the 88 MB of guest RAM are three blocks behind a table, because a 32-bit process has no room for the 4 GB mapping. Any POSIX build can use it: `-DUC_COMPACT_MEMORY=ON`.
- `UC_RELAXED_FMA` (`runtime/ppc_rt.h`): multiply-add rounds twice, because the CPU has no fused instruction. Results can differ from other builds in the last bit, so there is no network play between them.
