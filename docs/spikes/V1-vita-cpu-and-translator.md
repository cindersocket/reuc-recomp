# V1: CPU cost on the Vita, and a translator mode for it

Status 2026-12-22: the translator mode is built and measured on the console ("As built" and after); the sections before it are the measurements and the design that led to it. Goal: the game running natively on the PS Vita and Vita TV (no streaming).

## Measured (Vita TV, 500 MHz, headless replay of a fight, retraces 1200-1440)

| Per game frame | |
|---|---|
| Budget at 30 fps, one core | 16.7 M cycles |
| Main thread | 148 M cycles, 102 M instructions (0.69 per cycle) |
| of that, the game's own code | 95.6 M cycles, 65.9 M instructions |
| of that, graphics emulation, malloc, memcmp, locks | about 50 M cycles |
| Wii instructions executed in the game's code, without the functions that natives replace | 9.06 M |
| Overhead in the game's code | 7.3 ARM instructions, 10.6 cycles per Wii instruction |

- The Wii count is exact: a scratch translation without the maths, leaf and register-save replacements, with a counter per straight-line run, replayed on the Mac. Its frame and draw counts equal the console's at all 24 marks. It covers all guest threads, not only the main thread.
- The ARM numbers are samples (7,696 in this window): a function at 1% is known to about +-11%. ARM instructions per function assume the average instructions per cycle.
- Cache stalls are about 18% of the main thread's cycles, TLB stalls under 0.2%. The problem is the number of instructions.
- The work is flat: 47 functions make 50% of the Wii instructions, 176 make 80%. The top 50 by ARM time average 7.7 ARM instructions per Wii instruction.
- What the Wii instructions are: load 24%, store 17% (66% of accesses through a pointer, 31% stack, 3% small data), branch 17%, integer 27%, float 8%.
- 280 K calls a frame, 41 K of them indirect: one call per 32 Wii instructions. Straight-line runs average 4.9 instructions.
- PSMTXConcat: 51 Wii instructions, 4,297 calls a frame, about 700 ARM cycles a call.
- Not in these numbers: a renderer, sound output, and a run at the standard 444 MHz.

## Frame rate of the original

The game's limiter (801581E0) waits for at least 2 retraces in gameplay (30 fps) and 1 in front-end screens (60 fps), and hands the retraces that passed, up to 5, to the game as its time step (source: the notes of darkuni's recomp). So a slow frame lowers the frame rate, not the game's speed, down to about 12 fps. Whether a real Wii holds 30 fps in this fight is not known.

## Other projects

| Project | What it is | Use for us |
|---|---|---|
| github.com/Grarak/mh3-wii (GPL-3) | Monster Hunter Tri, Wii to Vita, by static recompilation; read at 919c8f7 | The model to follow. `docs/optimizations` explains each step with Vita measurements |
| WiiCompiled (GPL-3), inside mh3-wii as `toolchain/translator` | PowerPC to C++ translator, C#/.NET 8, about 62,000 lines with tests | Its analyses are what ours lacks |
| github.com/darkuni/resident-evil-umbrella-chronicles-recomp (MIT) | A second recomp of this same game | Names for 3,258 functions and notes on the frame limiter and input. Not a better base: see below |
| github.com/doldecomp/ogws (CC0) | Wii Sports decompilation with NW4R g3d and maths sources | Readable source for the library this game draws with. NW4R versions may differ |
| github.com/Yannis100/vita-port-skill (MIT) | Notes on many Vita ports | Overview |

No decompilation of this game was found.

mh3-wii's own figures (its measurements, not checked here; a Vita development kit at 444 MHz): 57.4 logical fps in one boss fight without a compiler profile, 65.1 with one. It got there with about 2,800 functions replaced by native code, native drawing instead of GX emulation, and work split over all four cores. The translator alone did not do it.

Its shaders are compiled ahead of time with Sony's `psp2cgc`. We do not do that: ours are compiled on the console with the user's own `libshacccg.suprx`.

darkuni's translator uses the same design as ours (registers in a context structure, one C++ statement per instruction, an address test on each access) without our condition-register, store-group and native-maths work, and with exact `fma`, which this CPU must do in software. Expected to be slower here; not measured.

## Names for hot functions

From darkuni's `config/symbols.txt` (automatic matches: check before relying on one):

| Address | Name |
|---|---|
| 80235294 | memcpy |
| 802646E0 | PSMTXConcat |
| 802647AC | PSMTXConcatArray |
| 803949B8 | nw4r::math::MTX34RotXYZFIdx |
| 803947A4 | nw4r::math::MTX34ToMTX33 |
| 80369E68 | nw4r::g3d CalcAnimationFVS (ResAnmChr) |
| 80365C28, 80365C7C | nw4r::g3d::ResMdl::GetResNode |
| 80386170 | nw4r::g3d::ScnMdl G3DPROC_CALC_MAT |
| 803755D8, 80376904 | nw4r::g3d G3DState LoadResTexObj, LoadResTexSrt |

The J3D names in `project/identified_sdk.txt` are false matches: the game links NW4R G3D, LYT and EF (June and July 2007).

## Design: `--target vita`

Rules:
1. Opt in. `translator --target vita` writes to its own folder (`generated-vita/`) with an extra `project/vita.cfg`. Without the option the output stays byte for byte what it is now; a test compares the two.
2. The Vita emitter is a separate file (`common/translator/emit_vita.cpp`) with its own header (`runtime/ppc_vita.h`). Decoder, function analysis and cfg parsing are shared.
3. Only `vita/CMakeLists.txt` uses it, plus a Mac build of the same code for tests.
4. Every step must replay the recorded fight with the same frame and draw counts, and is timed on the console.
5. A Vita build never plays online with an exact build.

Steps, by expected gain:

| Step | Now | Vita mode | Needs |
|---|---|---|---|
| Registers | each access goes to the context in memory | C++ locals, written back at calls, returns and safe points | liveness per function |
| Registers across calls | everything written back | r14-r31 and f14-f31 stay in locals; the callee's own saves of them are dropped | whole-program analysis of what each function changes, and the context rule below (mh3-wii proves preservation function by function instead) |
| Address | table lookup for each access | one or two instructions into a fixed window | kubridge, or a layout that fits the 32-bit address space |
| Hardware test | on every pointer access | only in functions listed as touching hardware | a list from a traced run; anything else must fail loudly |
| Write watch, rollback marks | on stores | no rollback; texture and mesh changes tracked another way | texture and mesh caches must keep noticing changes |
| Condition flags | dead ones already dropped inside our whole-program analysis | also dead at returns under the PowerPC calling convention | audit of hand-written assembly |
| Floats | 64-bit, converted on each step | singles stay 32-bit, paired singles as two 32-bit lanes | proof that a value is single; tolerance tests |
| Compiler | GCC -O2, no profile | profile-guided, link-time optimization | clang, a profile from the console |

Known obstacles in our code:
- 98 secondary entries: a guest call can enter in the middle of a function, so locals must be loaded there. (The normal output has 76,897, nearly all of them points where a parked call resumes; the Vita mode does not emit those.)
- Mod hooks, audits and probes read the context at function entry.
- 490 indirect tail jumps need the whole context.

## Five-function test (Vita TV, 500 MHz, 2026-12-22)

24 real calls of each function were recorded in the fight on the Mac (registers and all memory touched), then replayed on the console with each version. Every version gave the right memory contents in all 120 calls (float differences up to 1e-6). Cycles per Wii instruction, two runs, nearly all within 1% of each other:

| Function | Wii instructions a call | Now | Vita mode prototype, GCC | Prototype, clang 21 | WiiCompiled, clang 21 | Hand-written |
|---|---|---|---|---|---|---|
| 802646E0 matrix multiply | 51 | 15.0 | 7.1 | 8.3 | 13.0 | 1.8 |
| 80235294 memcpy | 78 | 8.9 | 1.4 | 1.3 | 1.9 | 1.1 |
| 800A4434 game code | 928 | 13.6 | 3.7 | 3.5 | 8.2 | |
| 800581A8 game code | 391 | 11.1 | 4.3 | 3.6 | 3.9 | |
| 8037AB90 drawing | 16,652 | 12.2 | 4.3 | 4.5 | 6.4 | |

"Now" for the first two is the native replacement already in the port.

Prototype: today's generated lines, unchanged, on a different header: registers are a local structure that the compiler splits into real registers, floats are 32-bit, memory is one 64 MB block reached with a mask and an add, calls pass only the registers the callee reads.

Limits of the test:
- Caches are warm, unlike in the game, where stalls are about 18% of the time.
- The prototype has no safe points, write watch, hardware test, mod hooks or mid-function entry. Some of these must come back.
- It trusts the PowerPC calling convention everywhere; only these five functions and what they call were checked.
- WiiCompiled ran with a minimal runtime made for this test and without its author's per-game settings, profile and link-time optimization.

Estimate: general code gets 2.8 to 3.9 times faster, so the game code goes from 191 ms to roughly 60-90 ms a frame on one core. The rest has to come from native replacements (matrix maths first), graphics work on other cores, and a profile-guided build.

## Decision proposed: extend our translator

The prototype beat WiiCompiled's output in four functions of five and tied in the fifth, with about 100 lines of header and a small generator, and keeps our runtime and tests. Its call analysis is still the reference for keeping registers across calls.

## As built

`common/translator/emit_vita.cpp` emits it, `vita_check.cpp` checks it, `runtime/ppc_vita.h` runs it, `project/vita.cfg` holds the facts that cannot be derived. Build: `translator --target vita ... --cfg project/vita.cfg --out generated-vita`, then `-DUC_VITA_CODE=ON -DUC_GENERATED_DIR=<repo>/generated-vita` (CMake refuses a mismatch).

- **Context rule.** Each function works on local copies; the context is only the medium between functions. A function leaves every preserved register (r14-r31, f14-f31 with both halves, cr2-cr4) in the context bit for bit as it found it, unless it is known to change it for its caller. One that stores its own value there for a callee saves the old one on entry and puts it back at every exit.
- **Which registers move.** For each call: what the callee can read is stored before it, what it can change and is needed later is loaded after it. The change sets are found over the whole program; they must be complete before any caller looks at them, or the result depends on the order of the functions.
- **Assumption.** After a call the caller reads only r3, r4, f1 and the preserved registers. Exceptions are in `project/vita.cfg`: natives that continue their caller's work (`writes`), and routines that leave through another register set (`noreturn`).
- **Check.** The translator follows the emitted moves separately from the analysis that chose them and writes nothing if one is wrong. It does not cover what natives really read and write, values passed through function pointers, LR and the special registers, or float precision.
- **Floats.** A register is a 32-bit float only where no value wider than single precision can reach it, followed across calls.
- **Locals start at zero.** Reading one that was never loaded is undefined behaviour: clang once deleted a loop's first comparison because of it. Cost: at most 0.24% code size.
- **Memory.** On the Vita guest RAM has a fixed place, and a 256-entry table is indexed by the top byte of the base register. A base just outside its block needs an entry too (a loop that starts 4 bytes before the locked cache).
- **Audit.** `UC_VITA_AUDIT` reports at run time: hardware access in a function not marked for it, a double rounded to single, a base register that belongs to other memory than the address.

Tests: the default output is byte-identical to before; `tools/vitacheck_gen` with `tests/test_ppc_vita.cpp` runs random programs through both emitters, with merged small functions and `likely` calls (macOS build, `ctest`; another program with `-DUC_VITACHECK_SEED=N`); the recorded fight has the same draw count at all 24 checkpoints, and the same calls in the same order on every guest thread, as the normal build.

## Result on the console (Vita TV, 500 MHz, 2026-12-22, one run each)

Mean of the seven checkpoints of the fight (retrace 1080 to 1440):

| | Normal translation | Vita mode |
|---|---|---|
| Frame | 334 ms | 233 ms |
| Main thread | 316 ms | 219 ms |
| Instruction cache misses, 60 retraces (30 frames) | 113 M | 42 M |
| Program code | 41.9 MB | 11.7 MB |

Main thread by part (samples in the fight times the main thread's time, so approximate):

| | Normal | Vita mode |
|---|---|---|
| Translated game code | 130 ms | 58 ms |
| Native replacements of game functions | 62 ms | 53 ms |
| Graphics front end, C library, system calls | 123 ms | 107 ms |

The translated code is where the estimate above put it. It is now about a quarter of the main thread: even at no cost the fight would run at about 6 fps, so the next gains have to come from the other two rows.

## Later checks (2026-12-22)

**The four register fixes on the console.** 24 of 24 checkpoints equal to the Mac. Mean of the last four (retrace 1260 to 1440): 240.2 ms a frame, main thread 225.4 ms; before the fixes 240.3 and 225.5. No cost.

**The checker's warning "preserved register changed without a restore: ps1".** It appears only in the random programs, where a native declared in `writes` changes f16 or f22 and its caller saves that register with `stfd`/`lfd`, which hold one half.
- The translator takes a declared float register as changed in both halves. The test's natives change only ps0. With the declaration read as ps0 only: 4 seeds, no warning, no difference.
- With natives that really change both halves: 4 seeds, 1 to 4 wrong results each. So the warning is right to exist and the translator keeps the careful reading.
- The game has no such case: the checker reports nothing for it. A new native that changes the second half of a preserved float register must save and restore it itself.

**Comparing what a renderer would see.** `uc_replay ... --digest <file>` writes a line for each frame (draw order, geometry, transforms, textures, material, state: no host pointers, no padding) and, each game second, one for the whole guest memory. `--packets <file> <first> <end>` records the full contents of some frames, and `packet_compare <a> <b> [relative] [absolute]` names the first field that differs. On the Mac, over the 1,184 frames of the fight demo:
- two runs of one build: every line equal;
- normal translation against Vita mode: every frame equal, bit for bit (guest memory is not: the Vita mode leaves out stores nobody reads).
This says nothing yet about the console's own float results: its translation has no fused multiply-add.

## Work that need not run (2026-12-22)

Vita TV, 500 MHz, mean of the last four checkpoints (retrace 1260 to 1440), one run each. Runs of equal code differ by 0.1 to 0.3 ms. Every run matched the Mac at all 24 checkpoints.

| Step | Frame | Main thread | Gain |
|---|---|---|---|
| Start | 240.2 ms | 225.4 ms | |
| Bone matrices in one step (`hle_BoneMatrix`) | 237.0 | 222.1 | 3.2 ms |
| Fast versions accept the locked cache (`in_ram` in `leaf_gen.cpp`) | 234.4 | 219.6 | 2.6 ms |
| The box of a skeleton at rest is remembered (`hle_SkeletonBox`) | 226.7 | 211.9 | 7.8 ms |
| Bit scan (8003EDD0) and one page mark per matrix (`sdk_math.cpp`) | 226.1 | 211.3 | 0.6 ms |

- **Skeleton box (800A01F8).** Of 6,490 calls in the demo, 43 have an answer that was not known before: the function reads only the model file. The native keeps the box with the bytes it came from and compares them on every use. `UC_BONE_CHECK=1` computes both ways: 0 wrong.
- **Bone matrix (8002F930).** About 200,000 matrices compared, 0 wrong. 0.14% take the slow path.
- **Locked cache.** The game keeps its current matrices at 0xE0000000. The address check of the generated fast versions left that out, so 803947A4 had never used its fast version: 391,700 calls. Count how often a fast path is taken, not only whether its results are right.
- **Where they apply.** The address check, the bit scan and the page marks are exact and serve every port. The bone matrix and the skeleton box are in `project/vita.cfg` only: they leave volatile registers and unused stack as they were. A memory dump shows 29 words of difference, all below the main thread's stack pointer.

**Tried and dropped**
- Copying less graphics state for each display list: 0.3 ms. Only about 10 lists a frame are called; their 136 draws are the cost.
- Skipping empty slots in the two collision lists (8004565C, 80045754) in one loop: correct, 234.5 ms against 234.4. It needed a special case in the translator.

**How much of the game's work repeats.** A measuring build on the Mac hashed every guest memory access of every translated call (maths and leaf natives translated too) and looked for calls equal to an earlier one, over 120 retraces.
- 3.21 M accesses a frame; 0.94 M (29%) are in calls that repeat exactly and use no system or graphics function.
- They are spread over about 100 functions, the largest 3.5%. Many only write starting values into buffers used in between (collision records, constructors): those cannot be left out, only made cheaper, and the largest are natives already.
- So no second case like the skeleton box is left in the game's code, and the rest of the frame has to come from elsewhere.

**The main thread at that point (211 ms):** translated game code 59 ms, graphics front end about 80 ms plus most of the 14 ms in `malloc`, native replacements of game functions the rest. Comparing (`memcmp`) takes 13 ms and copying (`memcpy`) 17 ms, nearly all in the front end.


**The next steps**, same method:

| Step | Frame | Main thread |
|---|---|---|
| Start of this table | 226.1 ms | 211.3 ms |
| Matrix products of a model as one batch (802647AC), smaller checks in helpers | 224.6 | 209.9 |
| Matrix loads keep the material of the next draw, repeated draws share a state block | 215.0 | 200.1 |
| Display lists remember what they derived; draws are built in the queue | 204.4 | 189.5 |
| Guest copies at once (80235294), triangle loop, scheduler counters without text | 201.8 | 187.0 |
| The same with a profile-guided build (`scripts/vita/pgo.sh`) | 189.8 | 176.6 |

- **Profile-guided build.** The gain is instruction cache misses, not fewer instructions. The profile fits only the sources, options and compiler it was made with, so it is never committed. The toolchain's library has no value counters here: branch counts only.
- **Dropped: keeping decoded vertices of recorded lists.** In the fight 270 of 270 such draws are recorded again in every frame.

## The graphics front end beside the game: the raw command stream (2026-12-22)

Until here the natives of the graphics library built the draws on the game's thread. On the console a second processor does that: the library writes command bytes and the graphics chip reads them, together with display lists, vertices, matrices and textures in memory. `UC_GX_STREAM` (CMake option, needs code translated with `project/gx-stream.cfg` as well) goes back to that split.

| Part | Where |
|---|---|
| The game's library translated again; `guest <address>` in a cfg takes back an `hle` line | `project/gx-stream.cfg`, `common/analyzer/config.cpp` |
| Bytes stored to 0xCC008000 go to a buffer of two halves | `runtime/gx_stream.h`, `runtime/hle/gx_stream.cpp` |
| The command processor: registers, lists, arrays, textures in, draw packets out | `renderer/gx_command.cpp` |
| Its thread, the draw-done signal, the end of a batch | `StreamReader` in `runtime/hle/gx.cpp` |

**Who owns what.** The guest's thread writes bytes and never reads the processor's state. The reader owns all registers and kept meshes, and only reads guest memory. Packets are published in order through the queue the renderer had before.

**When the game may go on.** It waits for draw-done before it reuses memory. The signal comes when the renderer is done with everything before the request. `UC_GX_STREAM_AHEAD=1` signals already when the batch of the request *before* has been read: the game keeps two sets of lists, matrices and vertices and changes a set only a frame later. That was the default for a day; on the console it gains nothing (116.3 and 117.0 ms against 116.1) and could delay the picture, so it is off. The film player is the exception, it reuses a picture without waiting: while its decoder is alive (state other than 99 at 801426D4), the guest waits for the reader.

**What marks a change.** Stores mark no pages in this mode. The real chip does not see a store either until the game flushes the range from the cache (DCFlushRange, DCStoreRange, `dcbf`, `dcbst`), so the flush marks it; disc reads, locked-cache transfers and recorded lists mark their own range. A stamp is taken before the bytes are read, because the guest runs meanwhile.

**Evidence**, recorded fight, 1184 frames and 24 memory marks, Mac: equal with the reader inline (latest moment), on its thread, and slowed by 0.3, 3 and 6 ms a job; `UC_GX_CACHE_VERIFY=1` decodes everything that was kept again and finds nothing out of date; 120 runs stopped at different moments end cleanly. That covers this recording, not every scene of the game.

**Differences from the front end it replaces** (`packet_compare --meaning`): geometry, matrices and textures equal in all compared frames. The cull mode of 34 shapes and a material colour of 302 effect shapes differ in the two fight frames looked at. The original code (80373D00) writes these registers to the chip and not to the library's shadow copy, which the old front end reads. The stream is therefore probably right and the other ports wrong, but no picture has been compared yet. The flags for the late aim of the reticle are missing in the stream.

**Vita TV, 500 MHz**

| Build | Frame | Main thread | |
|---|---|---|---|
| Before | 201.8 ms | 187.0 ms | |
| Stream thrown away | 125.2 | 110.8 | the game without graphics |
| Read on the game's thread | 171.5 | 157.3 | the reader costs about 46 ms |
| Read on core 1 | 158.9 | 144.6 | the game waits for the reader |
| Reader may be one batch behind, but the film rule was always on | 159.5 | 144.6 | the film player's update runs in every frame |
| Film rule only while a decoder is alive, stores mark no pages | **116.9** | **102.8** | second run 117.2 / 103.1 |
| The same as a profile-guided build | **110.4** | **97.7** | one run |

**Tried afterwards, without a gain on the console** (one run each, the blend two; runs of the same program differ by about 1 ms):

| Change | Frame | Main thread | Kept |
|---|---|---|---|
| Starting point (reader ahead) | 116.3 ms | 102.4 ms | |
| Cheaper safe points in the scheduler | 117.0 | 102.9 | yes, it is exact and simpler for the CPU, but shows no gain |
| Signal only when the renderer is done | 116.1 | 102.1 | yes, now the default |
| Skinning blend 8037AB90 as a native function, equal in all frames and memory marks | 116.7 / 115.9 | 103.0 / 102.2 | no |
| The same with multiply-add in 32 bits (`UC_VITA_F32_FMA`) | 116.1 | 102.3 | no, and it rounds differently |

The native blend took 3.7 ms in the profile with its matrix products. Replacing one flat function after the other does not reach the goal: work has to be left out or moved to another core in large pieces.

**Two experiments on the console, modes alternated within one program** (mean of retraces 1201 to 1440 for each run, no sampler, another build than the table above, so compare only within a row):

| Experiment | Off | On |
|---|---|---|
| Second model of a pair computed on another core, 4 pairs a frame, private copy of its memory, safe point deferred | 120.9 / 120.9 ms | 132.1 / 132.0 ms |
| The same copy and code without a second core | 120.9 / 120.9 | 137.8 / 137.8 |
| Sound parameters remembered (803B4794), same sound data | 111.9 / 112.0 / 111.6 | 111.8 / 111.5 / 112.0 |

The first two rows include a log line for each frame in every mode. The control without it takes 112 ms, so the line probably costs about 9 ms. Where the time of the pairs goes, a frame: the first models 7.3 ms; the second models 7.1 ms as ordinary code but 19.6 ms on the worker, because each memory access looks its address up in the private copy; waking the worker 0.24 ms; refreshing, comparing and publishing the copy 4.4 ms. Waking a core is cheap, the private copy is not. The eight models take 14.5 ms, so the split stays worth trying if the second model can run at the ordinary speed.

**The game's thread by phase, timed on the console** (last 120 fight frames, two runs that agree within 0.3 ms, other guest threads and wake-ups taken out; the timers cost about 1 ms a frame, 113.4 against 112.4):

| Phase | A frame |
|---|---|
| Model animation with its hit tests, 8003A864 (nearly all in 80381F70) | 30.6 ms |
| Actors and logic, 8003D1AC (8003E184 is 18.7 of it) | 28.6 |
| Effects and draw calls, 8003D2F4 | 14.6 |
| Views and draw lists, 8003A46C | 14.1 |
| Together | 87.9 of about 99 |

The largest single functions with what they call: 80345B54 7.8 ms in 3 calls (particles or effects, to be named), 803821B8 7.0, 80044E70 4.3 in 9 calls (hit tests). This replaces the shares by call tree from the Mac below, which gave model animation 21% instead of 31%.

**Model animation by model** (console, one run, 120 frames): 96 models, each once a frame, 30.5 ms. 82 of them end every frame with the matrices they began with and cost 1.8 ms together, so leaving them out gains little. 13 moving models cost 28.7 ms: four large ones 4.2, 3.1, 2.9 and 2.3 ms, nine of one family 1.8 to 2.0 ms each. By the size of their matrix arrays that is about 1835 matrices, or about 7800 cycles for each matrix at 500 MHz, callbacks included. The work for each bone is the thing to replace as a whole.

**Inside the bone loop** (sampled on the console with 2 KB of stack for each sample, one run, inclusive): 8037A5CC 23.6 ms, most of it in callbacks of the game: 800FADB4 13.3 and 800312CC 6.9. The chain of linked joints 8017F3B8 takes 11.3 ms and is made of very small functions: over 90 calls in its body. 800581A8 takes 5.2 ms for all callers; on 17,223 captured matrices it only exchanges axes and changes signs, so a few copies can replace it.

**Native joint functions** (project/vita.cfg; each one falls back to the original for every other case; equal in 1,184 frames and 24 memory marks with the switches on and off). Console, 500 MHz, no graphics, no sampler, modes alternated in one binary that also has the merged small functions, mean of retraces 1260 to 1440, ms a frame:

| Mode | round 1 | round 2 |
|---|---|---|
| both off (`UC_AXIS_OFF`, `UC_JOINT_OFF`) | 113.48 | 112.59 |
| AxisMatrix (800581A8) | 110.34 | 110.31 |
| AxisMatrix and JointStep (8017FEFC) | 109.02 | 109.31 |

JointBasis (80180108), another binary, same method: 109.38 and 109.49 ms without it, 108.90 and 109.20 with it, about 0.4 ms. The last of these four runs reached its final retrace and then hung on the way out. The profiler was off, so it is not the (only) cause of the hang at the end of a run.

AnimationSample with SampleCurve (80163DC4, 80369E68) and JointWeights (8017F23C), another binary that has all of the above, same method, ms a frame in two rounds: all on 107.06 / 106.90; without JointWeights 107.94 / 107.84; without AnimationSample and SampleCurve 109.56 / 109.74.

Collision (8004565C, 801371B4, 80045754 in `runtime/hle/collision_native.h`), one binary, ms a frame in two rounds: all on 102.65 / 102.94; `UC_SPHERE_OFF=1` 103.95 / 103.30; `UC_COLLISION_OFF=1` 107.80 / 107.07. On the Mac, the recording to retrace 4920 gives equal frames (2,924) and equal memory at all 82 marks.

**Merging small functions is a translator option.** `translator --target vita --merge-small 40` (`common/translator/merge_small.cpp`, test in `test_emit`) puts 5,572 small functions into 23,997 call sites. Without the option the output is unchanged, for the Vita mode and for the other ports. Take the option for every Vita build.

**The desktop's fast helpers cost time here.** The 50 `Leaf_` natives of `hle.cfg` keep their values in a local copy of the context. This mode does that for every function, and on the Vita each such call also copies the 64-byte memory map: 34,100 calls a frame in the fight. `project/vita.cfg` hands 34 of them back to the translator (`guest`), and the merging puts them into their callers.

Timed together with `UC_VITA_NO_ROLLBACK` (no count of nested native calls, network play not possible) against the build before, two builds in turn, ms a frame: 97.44 / 97.19 against 102.91 / 102.97. Two different builds, so code layout is part of the difference, and the share of each change is not known.

**Comparing memory between two translations.** A changed callee changes which registers its callers save, so the leftovers in the unused part of the stack differ. The first comparison of the merged helpers differed at 72 of 82 marks; three helpers that save registers in their frame (80032D70, 8005669C, 800AFCD8) stayed native, and 7 marks remained, 2 to 4 words each, all below the main thread's stack pointer. The replay's memory lines now end with `live`, a hash without the unused part of every stack: that one has to be equal, and all frames.

Three angles to a matrix (803949B8, `runtime/hle/euler_fused.h`), one binary, mean of 6 rounds in turn: 96.55 ms a frame, with `UC_EULER_FUSED_OFF=1` 97.56.

One matrix times an array (80379F9C calls 802647AC, `matrix_array` in `runtime/hle/sdk_math.cpp`, kernel in `concat_vfp.h`), one binary: 95.24 / 95.38 ms a frame, with `UC_MATRIX_OFF=1` 96.79 / 97.08.

**Call tree of the main thread, exact** (console, 500 MHz, retrace 1200 to 1440, 2,519 working samples of one run, scaled to 82 ms; 99.7% of the stacks unwound to their end). `vita/profile.cpp` saves the registers and the whole stack (11 KB at most), `tools/vita_profile/calltree.py` unwinds it with the program's exception tables. Earlier trees guessed the callers from 2 KB of stack, and one frame of 8017F3B8 is 1.7 KB: their inclusive times are not reliable.

| Section of the frame function 8003F674 | ms |
|---|---|
| Actors and logic 8003D1AC (8003E184 13.7, hit tests under 800F2B00 4.2) | 22.9 |
| Model animation 8003A864 (bone loop 8037A5CC 16.2, of it joint chains 800FADB4 8.3 and 800312CC 5.6) | 19.8 |
| Effects and draw calls 8003D2F4 (particles 80345B54 6.0) | 13.8 |
| Views and draw lists 8003A46C | 11.6 |
| Skinning matrices 8003A900 | 3.7 |
| 8003D250 | 3.7 |
| 8003A6AC, frame wait included | 2.9 |
| Outside the frame function | 3.3 |

No function has more than 3.3 ms of its own; translated code is spread over about 350.

**What the sections of a frame hand to each other** (Mac replay, retrace 1200 to 1258, 30 frames, accesses of translated code; those of native functions are missing, so these are lower bounds). The order is views 8003A46C, actors 8003D1AC, models 8003A864, effects 8003D2F4. Distinct bytes, without the main thread's guest stack (80708000 to 8070BFFF):

| From -> to | Written, then read | Read, then overwritten |
|---|---|---|
| actors -> effects, same frame | 22,684 | 161 |
| actors -> views, next frame | 2,661 | 248 |
| effects -> views, next frame | 4,621 | 443 |
| **effects -> actors, next frame** | **141** | 13,065 |
| **effects -> models, next frame** | **24** | 26 |
| **views -> actors, same frame** | **274** | 1,230 |
| **views -> models, same frame** | **124** | 185 |

So effects and the next frame's views (25 ms together) depend on the actors, but the actors hardly depend on them. What they do hand back: fields of the particle records (a byte in records of 0xBC bytes that says the transform must be computed again, cleared by 8034F0C8 and tested by 8034D96C; matrix data written by 80347C88 in records of 0x138 bytes), the book-keeping of the heap (803B50B4, 803AB348, 803A5E08 and others at 8045ECxx and 909xxxxx), six model flags (803854F4 -> 80386840) and five globals (804D331C, 806A54F8, 80B15B48, 80B15AD4, 80B9FFAC). Running the drawing half beside the next frame's logic needs its own guest stack, its own heap or a lock, these fields published at a fixed point, and a copy of what the actors overwrite meanwhile (about 13 KB). Upper bound of the gain: from 82 ms on one core to about 57.

**With the writes of native functions** (difference of memory at the start and end of views and effects; a write undone inside the section is missed): effects -> actors of the next frame grows from 141 to 2,084 distinct bytes. About 1,481 of the added ones lie in particle objects at 93230000 to 93239FFF and are read by 8034D96C. Views -> actors stays at 274; effects -> next views is 4,648. The reads of native functions are still not counted. So the actors do need results of the drawing half, mostly one field of up to 12 bytes in particle records of 228 bytes. A watchpoint on one of them (932137A4, retrace 1200 to 1260, Mac) names its writers: 800A9B00 in the actors about 30 times, 800AA600 in effects about 25 times, through the memory copy 80235294; 8034D96C itself about 26 times. Read from the code: before drawing, 800A9B00 saves the 168 bytes at +32 of each particle in one of two buffers of the game and writes a blended state into the record; after drawing, 800AA600 copies the saved state back. The logged values agree: in every frame the restore writes exactly what 8034D96C had computed. A watchpoint on the save buffer (80BC0AF0) has only 800A9B00 as writer, every second frame, with the values of the update. So this is no result of the drawing. If the drawing half has its own copy of the blended records, the logic can restore the state itself, at once. Checked for one particle only; the 408 bytes read by 801456E4 are not explained.

**Order instead of copies.** Of what effects hand to the next frame's actors, 2,075 of 2,084 bytes lie in particle memory (931E0000 to 9323FFFF), and of what those actors overwrite 11,934 of 13,065. The actors (8006648C) run 800F2B00 and 801AEE20 first, about 17 ms, and the particle update 801CC1E0 after them; effects take about 14 ms. So effects of frame N could run beside the start of frame N+1, with one wait before 801CC1E0, on the game's own memory. All 1,481 bytes read by 8034D96C lie inside copies made by 800AA600 in this sample. Left: 1,131 bytes that are overwritten elsewhere (896 of them by 8006D2BC, read by 8006E3B4), 9 bytes handed back elsewhere, actor code that may touch particles before the wait, the reads of native functions, and the order of the graphics commands. To be tried in order on one core first: effects held back until just before 801CC1E0.

**Trial of that order on one thread** (Mac, a trial, not in the tree). `UC_DRAW_LATE=2` runs a hand-written frame function in the original order: 1,184 frames and 24 memory marks equal. `UC_DRAW_LATE=1` holds effects of frame N and views of N+1 back to just before 801CC1E0 of N+1, or to an earlier wait for draw-done; `UC_DRAW_LATE_FROM=<frame>` starts it late. The logic half writes 15 bytes of commands a frame before that point, which are kept and put after the drawing. From the start it plays into the loading of the level and then calls through a bad pointer. Held back only in the fight it runs to the end; of 27 such frames 21 have the same number and order of draws, the same matrices and textures, and differ in some vertices and material colours; 6 frames have one or two draws more or less, around the particle draws. So the early actors do touch some effects before 801CC1E0. Nothing runs in parallel yet.

With 308 words saved at the start of the frame and shown to the drawing (`UC_DRAW_LATE_WORDS`; the bytes that the survey saw read by drawing and overwritten by the early actors, without shared memory lists), lights and colours are equal too: of the 27 frames 2 are equal, 19 differ in vertices only (two of them compared: at most 1e-6, near the last bit of a float), and 6 have one or two draws more or less. Showing old links of the shared lists (8045xxxx, 9099xxxx, 909Axxxx) to the drawing broke the run; those lists need one owner or a lock.

**What the early actors and the held-back drawing share** (Mac, one thread, found by tracing the calls of the drawing in both orders):

- Three entries by which early actors change effects: 803455E0, 80350B64, 8014CE14. The pending drawing now runs before them. All draw counts in the short recording are equal since then.
- The byte at +3232 of a character is the result of its shot test (8006FA48 writes it without reading it, the effects in 800BA0E8 read and write it). A comparison of values cannot tell "written with the same value" from "not written", so the entry of 8006FA48 is recorded: the effects get the old byte, the test's result stays.
- 80B15AD4 holds the bits "view (0x08) and projection (0x80) matrix computed" of the camera. Bits that the drawing sets for the old camera are taken away again afterwards.
- Animation counters in records 0x6020 bytes apart from 81009EDC on, about 130 words a frame. Still restored with a whole range, 81000000-81200000, in a scratch build only.

Result with frames held back from 1130 on: all 1,184 frames of the short recording equal (28 of them held back). Over the full recording (2,924 frames compared):

| Held back | Frames that differ |
|---|---|
| from 3000 to the end | 0 |
| 2000-2200 | 4 |
| 2600-2800 | 4, then a call through a bad pointer |
| from 1130 | from 1186 on, the run ends early |
| 1200-1400 | from 1292 on |
| 1400-1600 | from 1428 on, the run ends early |

Memory marks are no fair test while a frame is pending, because the two runs are at different points; they do differ then (an earlier note of "24 marks equal" for the held-back order was wrong: the script printed the number of marks). The fair test is to stop holding back (`UC_DRAW_LATE_TO`) and compare the memory later: after 1130-1150 were held back, 501 words outside the main stack differ at retrace 1440, in 8060/8061, 901C/901D (sound, by their place in memory; not traced), 8045, 9099 and 909A (shared lists). None in the pages of the actors or the particles.

Restoring old values around the drawing is a way to find what is shared. It cannot work with two cores: there the drawing needs copies of these values, or their writers have to wait for the drawing.

**Decision (2026-12-23): the game's logic is split over cores.** One core cannot carry it: about 89 ms a frame against 33. Models first, because they stay inside the frame and hand each other almost nothing; the overlap of drawing and logic after that.

**A model step can have scratch memory of its own without any copy** (Mac, one thread, scratch build). The step 80383200 and all it calls (105 functions by direct calls and the two usual callbacks) reach the shared scratch only through small accessors:

| Accessor | Returns or keeps |
|---|---|
| 8037A580, 8037A5A8 | 806A5600 |
| 8037A58C | 806AB600 (a table up to 806AB78B, longer than the survey above said) |
| 80056360, 80056368 | a float at 806C3A90 |
| 80137A60, 80137A70, 80137A80, 80137A94, 80137AA0 | an object pointer and the one before it at 806C3C68 and 806C3C6C |

With these answered from other memory, filled with FF bytes and NaN before each step, the full recording is equal in all 2,924 frames, for every second step (91,276) and for every step (181,982). At retraces 1440 and 3000 all of memory is equal except for the old scratch, which is no longer written. So no step reads what another one left there. This replaces the private view of memory that made the earlier worker slow: ordinary code on the game's own memory, a few accessors that answer by core.

**The loop to split** is 8038101C to 80381050 in 80380EC8 (mode 1 of a group of models): for each child, its virtual function at +12 with the matrix of the parent. All model steps of the short recording come through it, some through a second group. A native version of the loop (scratch build, private scratch in all runs, full recording, compared with the original order):

| Order of the children | Frames that differ | Memory marks that differ |
|---|---|---|
| original | 0 of 2,924 | 0 of 82 |
| reversed | 203 (1665 to 1867, transforms) | 65 |
| random for every group | 0 | 65 |

The order matters for two things only, found by running every child a second time from the memory at the start of its group: sound events and the random number seed (806C3590). The child of frame 1665 draws a random number after an earlier child has drawn one.

**Models on two cores** (`runtime/hle/model_split.h`; `UC_MODEL_SPLIT` 0 off, 1 the same steps on one core, 2 two cores, the default on the console). Vita TV, 500 MHz, one binary, three alternated rounds, ms a frame:

| | Whole frame | Main thread |
|---|---|---|
| off | 89.34 / 89.56 / 89.46 | 80.88 / 81.11 / 81.00 |
| same steps, one core | 89.91 / 89.59 / 89.97 | 81.44 / 81.19 / 81.50 |
| two cores | **79.23 / 78.88 / 78.84** | 70.70 / 70.36 / 70.36 |

Both cores take the children in order from one list. What they share and how it is kept apart:
- The scratch memory of the table above: a private copy for the second core, through the accessors.
- 80538508, a rotation that 80198EB8 hands to 8018DD4C in static memory: a private copy. Without it one enemy got the rotation of another (204 of 1,184 frames differ). A search of the 537 functions for stores to fixed addresses shows no other case besides one-time initialisation.
- The locked cache: not used by the models while a group is split. The game has a path for that (803B6368 returns 0) and then works in ordinary memory; the frames are equal.
- Sound events, random numbers, the start of a sound stream, thread wake-ups: a gate. The child waits until all earlier ones are done, and the game's own thread runs the call, for the second core too, with that core's registers. An interrupt handler that runs meanwhile must pass the gate freely: it once served the waiting call a second time.
- Interrupts and thread switches: none during a group; the safe points that came due follow after it.

Checked on the Mac: the full recording with two cores, more than ten runs, 0 of 2,924 frames differ. All memory was compared too. It differs in bytes the game copies without having set them: what lies in the scratch memory and below the stack pointer depends on which core ran which child. `UC_MODEL_WIPE=1` overwrites those bytes and gives both stacks the same lower address halves. Then runs are equal at all 82 marks, except for one word in some runs that holds the address of the stack itself. A build with `UC_MODEL_AUDIT` stops at any system call on the second core; none was seen.

**Two more passes on two cores** (console, 500 MHz, one binary, three alternated rounds): the group function 80380EC8 also runs pass 2 (80386170) and pass 4 (80383490: what drawing needs from the poses, for the camera's view). Whole frame: split off 89.18 / 89.13 / 89.37 ms, pass 1 only 78.76 / 79.20 / 78.59, passes 1, 2 and 4 **78.08 / 78.21 / 78.05**. Pass 4 needed the worker's copy of the scratch buffer 806A5600 through three more accessors (8037A59C, 8037A5B4, 8037A5C0). All 2,924 frames of the recording are equal; with leftovers wiped, 5 of 82 memory marks differ between one and two cores, the same number as with pass 1 alone. `UC_MODEL_PASSES` (bit n: pass n) selects the passes for tests.

**First step of that split** (a trial, not in the tree): views and effects run on a guest stack of their own at 93EF0000, still one after the other. All 2,924 frames of the recording are equal. 74 words outside the stacks differ at retrace 1320. 67 of them also change when the unused part of the normal stack is filled with junk (frames equal too): the game copies stack memory it never set. The other seven, 806A119C to 806A11EC, hold stack addresses and are not explained yet. On the console the separate stack costs next to nothing: 89.28 / 89.68 ms a frame.

**Views beside the logic** (`runtime/hle/views_split.h`; `UC_VIEWS_SPLIT`: 0 off, 1 the same steps on one thread, 2 two threads, which is the default on the console and nowhere else). The views 8003A46C of the last frame run on a second core while the logic 8003D1AC computes the next one. No frame is added between trigger and picture.

Console, 500 MHz, one binary, three alternated rounds of the fight, whole frame: off 78.24 / 78.18 / 78.16 ms, on **70.11 / 70.43 / 70.52**. The worker needs 10 to 11 ms for the views; the logic asks for the result after 12 to 14 ms on average, and still waits 1.5 to 2 ms, mostly in frames that change particles early. A first version without the late move of the arcs saved 5.5 ms on core 2 and 4.6 ms on core 1.

Full recording on the Mac, 2,924 frames: two threads and one thread give the same commands in all frames. Against the original order 2,869 are equal; the other 55 (from 2869 on) also differ when the original order only holds its interrupts for the same stretch, so sounds end at slightly other moments. No system call is made on the worker (`UC_MODEL_AUDIT`).

What the two share, and what is done about it:
- Commands: every context has its own stream (`Ctx::gx`). The worker hands its commands to the reader in pieces as it goes; one late piece let the game change memory before the reader had it, and one draw was lost. The second word of a pair store to the command port goes to address + 4; it took the slow path over the device bus, which every build with the stream paid for.
- The sound update 8004A3CC at the end of the views allocates from the sound heap: the game's thread runs it before the start. Draw-done and the display lists that follow stay on the game's thread too.
- The camera computes its matrices on demand (80B15AD4 marks them): this is done before the start.
- Arcs of a hit: 8015FE34 moves them, the views draw them late and nothing in the logic reads the result before the next frame, so it runs as soon as the views are done. The views also drop folded segments (8015CDC0), and the hit test 8015F27C walks the same lists. Before the start all segments are tested with some room for the rounding; only if one may be dropped does the hit test wait. Without this, frame 2767 differed.
- The time step 804D331C, the picture's size 806A54F4 and the camera's viewport are set again by the views in every frame. If that would change a value (slow motion, another picture), the views run before the logic in that frame.
- The logic waits for the views before it changes particles, model groups, a scene, the scripted camera, fades, a factor of the time step (80158270), the graphics library's state (802855C8, 80043C90, 801E013C) or a movie's picture, or shows or hides an effect (800F2B00). The list is `views_wait_entry` in `game/entry_probe.h`.

Checked with ThreadSanitizer over the full recording, models and views both on two threads. It found the time step, the library's state and the arcs, which equal pictures had not shown. What it still reports: values that are written again without a change (picture's size, 2D projection, viewport, time step, the flag of an effect; the check before the start and the waits above see to that), and bit 0 of a model's flags at +204, which 8038046C sets while 80386840 tests only the lowest eight bits.

Live memory (the replay's `live` hash, 82 marks): with models and views both split, one and two threads are equal at all marks. Against the original order the marks cannot be compared, because at a mark other work has been done; there the frames are the evidence, and only for this recording. Slow motion, another picture size and the rest of the game have not been played with the split.

`UC_VIEWS_TIME=1` prints the times of start, end and wait, and which function waited.

**Particles, top layer and picture copy on the same worker** (`UC_PARTICLES_SPLIT=0`: off). The worker now takes a queue of steps, in the order of their commands: the particles 801CC230 (the last part of the effects 80066A9C), the top layer of the screen display 802160F8, the copy of the finished picture, then the views of the next frame. The game's thread goes on to the end of the frame and the next logic meanwhile. No frame is added between trigger and picture; the aim that a picture belongs to is taken on the game's thread when the copy is handed over.

Console, 500 MHz, one binary, three alternated rounds of the fight, whole frame: off 69.84 / 69.88 / 69.91 ms, on **62.94 / 62.93 / 62.89**. The first version gained only 0.5 ms, although the effects had become 7 ms shorter: the end of the frame was 6 ms longer. Timers around each step showed the loss before the wait for the next picture, where the game animates a group of models with the help of the model worker. That worker and this one share core 2, and threads of one priority do not take turns there, so the helper started only when the particles were done. Its thread now has the higher priority (`vita_short_jobs_first` in `runtime/vita_cores.h`; `UC_SHORT_JOBS_FIRST=0`: off); it sleeps when it has nothing to do. The same priority for the sound mixer, which had been the first suspicion, gained nothing and was removed.

What had to be kept apart, beyond the list above:
- The effects may start only when 8003D250 is done. Every earlier start changed pictures.
- The particles publish the camera's matrices (8044B4E0, 8044B510, 8044B590), and the input aims with them at the end of the frame: the game's thread writes the same values before the start.
- A running fade or timed filter moves on when it is drawn, and input and scripts look at it: in such a frame the particles stay on the game's thread. So they do in slow motion.
- 80158208 sets the time step again when the number of elapsed retraces changes, which a live game under 30 fps does: it waits for the worker first.
- 8013D300 changes particles too and is now in the list of waiting entries.
- At the end of the program the worker is waited for before the graphics go away.

Full recording on the Mac, 2,924 frames: split off, one thread and two threads give the same draws, state and pictures in all frames. One empty command batch is left out, the draw-done after the picture copy, so packet numbers differ; with that batch kept for the test, all digests are equal. One and two threads have equal live memory at all 82 marks. Against the split switched off 60 marks differ, because at a mark other work has been done; at the one that was looked at (retrace 1200) only dead bytes of the main stack do.

Both workers are now woken by a kernel semaphore on the console (`runtime/doorbell.h`) instead of a condition variable.
Before that, two of about ten console runs did not end properly after the last checkpoint: in one, with the particles on the game's thread, that thread still stood in a group of models. Since then 19 runs in a row have ended by themselves. This fits a lost wake-up, but the cause was not seen directly.

**ThreadSanitizer.** The full recording ends properly with all 82 marks and equal frames. It reports writes of values that do not change (camera, time step, model flags), the effect flags that the waits above are for, and the known reference count of a packet. An earlier run made no progress for 60 s at retrace 1154 while other builds ran on the same computer. That did not happen again in one run on an idle computer; most likely the computer was overloaded, but no thread stacks were taken then.

Not checked: slow motion and scenes outside the recording, a real renderer, 444 MHz.

**Skinning and all effects on the worker, not timed yet** (`UC_EFFECTS_FROM`: the first part that the worker does; -1: the skinning matrices 8003A900, 0: 800F323C, 1: 801AEF8C, 2: 800503D0, 3: the screen display 80215CD8, 4: the particles, the default until the console has been measured). Each part is a step of its own in the worker's queue.
- The controllers are read at the end of the frame (8003C6C4) and move the sight, which the screen display draws: the game waits there until the display's step is done. Without that wait the last draw of 414 frames had moved when the steps ran as late as possible; with two threads on the Mac the worker always won that race and nothing showed.
- Skinning goes to the worker only if the frame draws the effects of a level and the top layer and nothing else (`views_level_only`): on other screens other objects draw, and record display lists, while the command buffer is the worker's.
- On the worker skinning runs without the model worker, which belongs to the game's thread, and with scratch memory of its own (`kViewsScratch`).

Full recording on the Mac, starts 0 and -1: one and two threads, with and without the model worker, equal the original order in all digests of all 2,924 frames (with the empty batch kept for the test). One and two threads have equal live memory at all 82 marks without the model worker, and with it if leftover bytes are wiped (`UC_MODEL_WIPE=1`). Without wiping, two runs of the same setting differ too, also with the views split off: which core took which model shows in bytes that are never read. With start 4 and wiping one word differs at 5 marks, an old address in the stack of one core or the other.

ThreadSanitizer, full recording: nothing new for start 0. For start -1 one more report: 803669B0 writes texture palette addresses into the display list of a material while the reader reads it. This happens when an effect is made. Counted over the recording, 39 of about 100 bindings (80364F00) changed bytes, each time the first one of a newly loaded resource, which nothing has drawn yet; every later one writes the same bytes again.

The time on the console is open. The parts before the particles take about 7 ms there and skinning 3.1 ms with the model worker's help, so more on one core; core 2 also has the models. It may be that a later start is the fastest.

**Models on three cores, not timed yet** (`UC_MODEL_WORKERS=2`, default 1; `UC_MODEL_CORE2`: the second worker's core, 1 if not set). 8003A864 takes 14.5 ms of samples a frame and 13.4 of them are inside the children of its groups, so a third core can save at most about 4 ms. The second worker has registers, stack and scratch memory of its own (93F10000 to 93F30000). A sound event or random number of a child still runs on the game's thread, and only when no core has an earlier child left.

Full recording on the Mac: three cores, the same steps on one, and three cores together with skinning and all effects on the views' worker give the original draws in all 2,924 frames. Live memory with leftovers wiped: equal between one and three threads except one word at 5 marks, the address in a worker's stack described above. ThreadSanitizer with everything on: nothing new. On the console core 1 also has the command reader and the sound mixer.

**Rejected: a cache of the texture matrices already loaded.** Console, three rounds: 70.84 / 71.14 / 70.69 ms off, 71.60 / 71.14 / 71.01 on. The comparison costs what the skipped loads save.

**Tried and not taken:** native packing of a particle's four vertices (80357A6C to 80357B78), console, three rounds: 80.33 / 80.26 / 80.17 ms off, 80.17 / 80.04 / 80.29 on. A build without the translator's `--merge-small 40` is about 2 ms slower (two different programs, so approximate).

**Usual targets of indirect calls** (`likely` in `project/vita.cfg`, 27 call sites): 91.64 / 91.85 / 91.76 ms a frame against 92.40 / 92.64 / 92.28 in a build without them. Two builds, so a part can be code layout.

**Sound on another core** (`UC_AX_DEFER`, two rounds): 94.77 / 94.67 ms a frame inline, 92.49 / 91.81 deferred. The sound thread still holds the game's turn 8.4 ms: half of that waits in `AxMixer::join`, because a replay starts several sound frames without a pause between them (287 working samples of thread 4). So the mixer's speed counts there; `runtime/ax_adpcm.h` decodes whole blocks of ordinary compressed voices with the CPU's two-way multiply (equal on random voices and in the full recording; `UC_AX_BLOCK_OFF=1` turns it off): 89.06 / 89.43 ms a frame with it, 91.59 / 91.65 without, one binary. The array shortcut 80289B34 / 80289C2C: 92.49 / 91.81 with it, 92.42 / 92.59 without, no clear gain.

**Rejected: a cache of recent indirect call targets.** The fight makes 25,300 indirect calls a frame and `call_translated` has 1.8 to 2.2 ms of its own time. A direct-mapped cache of 512 targets answered 98.8% of them, yet three alternated rounds gave 92.05 / 92.19 / 92.41 ms a frame with it and 92.59 / 92.18 / 92.32 without. Removed.

**Rejected: the second model of a pair on another core, private writes and shared reads.** One binary, two rounds, ms a frame: off 113.29 / 113.28; on 135.61 / 135.39 with the step timers and 153.90 / 153.67 with a log line for each model instead; the same work on one core, with that log, 158.68 / 158.09. Steps a frame (120 frames, both runs alike): the four first models 7.3 ms on the game's core, the four second ones 31.1 ms on the worker, so the game waits 24.1; preparing, comparing and publishing the private memory 4.5, waking 0.2. The two halves are of similar size, so nearly all of the difference is the look-up at each access to the private memory. Even at the ordinary speed the copies would leave a gain of only about 2.5 ms (7.3 less 4.7). For the split into logic and drawing this means: the second core has to use the game's memory directly, as ordinary code does.

**Rejected: a native loop for the vertex transform in 800A4434** (1.8 ms a frame of its own). One binary, three rounds: 113.31 / 113.15 / 113.27 ms a frame with it, 112.37 / 112.12 / 112.20 without. Not taken.

**No gain:** the game on core 1 or 2 instead of 0 (`UC_GAME_CORE`; 95.7 to 95.9 ms a frame against 95.6 to 95.7; the same loop takes 81 to 82 ms on each core), and graphics commands handed over in pieces of 1 KB instead of 16 (`UC_GX_STREAM_CHUNK`; 95.4 and 95.5).

**Not worth replacing: the formula interpreter** (80033540). It parses the same short texts again in every frame, about 20,000 tokens from 236 positions and about 96,000 translated operations, but takes only 0.8 ms on the console in both sampled runs. Counts of operations alone do not show what is expensive.

**Small functions merged into their callers** (test with a rewritten copy of the generated code, 5,538 functions without calls or loops, and wrappers, at 20,320 call sites; equal in all frames and memory marks): 114.7 and 114.4 ms against 116.7 and 115.8 with the sampler on, 1.4% fewer cycles, 12% more code. To be moved into the translator, where the values can also stay in registers.

A faster lookup for the private copy brought the second models from 19.6 to 14.9 ms; that worker is still 1.6 ms slower than none (128.6 against 127.0, one run each).

**The three kinds of graphics work.** Removed: the page marks of all stores and the shadow bookkeeping. Moved to another core: decoding, state, textures, packets, about 46 ms. Left on the game's thread: the library writing its bytes and waiting for the signal. The library's functions are translated code and part of the 56 ms below.

**The game's thread now (about 101 ms):** translated code 56 ms in 421 functions (the ten largest 11 ms), native replacements of game functions about 33 ms, waiting for other guest threads 12 ms. By call tree (Mac, share of the work without waiting): actors and logic 8003D1AC 27%, effects and draw calls 8003D2F4 22%, model animation with its hit tests 8003A864 21%, views and draw lists 8003A46C 15%, the rest 15%.

**What could run beside the game next.** A survey of guest memory on the Mac, from retrace 1200: six animation passes (8003A864) with 576 model steps (80383200), stack and locked cache left out.
- Model steps of one pass share written memory in four small regions only: 806A5600..806A5FE3 (sparse), 806AB600..806AB753, 806C3A90..93 and 806C3C68..6F. A split by model needs its own copy of these, of the stack and of the locked cache for each worker, and the outer passes stay in order. The addresses are observed reuse in one scene, not a proof for all. Later correction: a model step also writes between the first two regions (around 806A6000 and 806A6A00), so a copy has to take 806A5600..806AB753 as a whole. The frame digests and the 24 memory marks did not show the bytes left out; only comparing all memory after each step did. The worker timings above come from builds with this fault and are for timing only.
- Drawing (8003A46C) and the next frame's logic (8003D1AC) share hundreds of written bytes in every frame, some of them as real input. Whole phases must not overlap.

**Other guest threads: it is the sound.** The replay prints the hold time of each guest thread (`[threads]`). In the fight, ms a frame: main 81 to 85, thread 4 (sound, OSThread 806BDEE0) 8.7 to 10.6, the thread that waits for draw-done under 1, the rest about 2. So the graphics core is not what the game waits for, and `UC_GX_STREAM_AHEAD=1` gains nothing (95.8 to 96.2 ms against 95.2 to 95.4). A deterministic run mixed the voices on the guest's thread; a live game already used another thread for it, which wrote into the guest's memory while the game ran. The mixing thread now works on copies of the running voices and the results go back at the start of the next sound frame, on the guest's thread (`AxMixer`). `UC_AX_DEFER=1` allows it in deterministic runs, the Vita replay sets it. The profiles in this document sampled the main thread only and never showed the sound.

**The console's running time of a thread (`runClocks`) cannot be used:** 45 to 63 ms for the same work in different runs, while the hold time repeats to 0.1 ms. The `cpu` figures of `[threads]` mean something on the Mac only.

**Open**
- The strict order was timed with a stand-in renderer that finishes at once. With a real one the wait for the graphics chip comes on top.
- The unit tests that look at the page marks of stores, and those that need the replaced graphics functions, fail in a `UC_GX_STREAM` build, which has neither. They pass in the normal build. They should be left out of the stream build by CMake.
- Some full runs on the console (three so far) did not end by themselves after the last checkpoint. Not reproduced on the Mac.
- Never measured: 444 MHz, a real renderer on core 2.

## Threads on the console, and what the reader costs (Vita TV, 500 MHz, 2026-12-23)

Recorded fight, retraces 1200 to 1440, headless, three alternating rounds in one program. Mean of the rounds in ms a frame; "main" is the game's own thread.

| Setup | Wall | Main |
|---|---|---|
| default (`UC_EFFECTS_FROM=4`) | 63.1 | 54.0 |
| effects from 0 | 63.6 | 47.5 |
| effects and skinning (`-1`) | 63.4 | 47.4 |
| default, two model workers | 68.7 | 50.4 |
| effects from 0, two model workers | 71.6 | 42.6 |
| effects and skinning, two model workers | 71.6 | 42.7 |

The game's thread gets up to 11 ms shorter and the frame does not. The graphics reader (core 1) works 44 to 47 ms a frame, and 50 to 58 beside a second model worker, which runs on the same core. The game waits for it at the end of a frame. **Defaults stay as they are.**

The same with `UC_GX_STREAM_DISCARD=1`, where the reader throws the commands away and nothing could be drawn:

| Setup | Reader works | Reader discards |
|---|---|---|
| default | 63.1 | 59.0 |
| effects and skinning, two model workers | 71.6 | 49.9 |

- With the reader's core free, the threads are worth 9 ms. A cheaper reader and the threads belong together.
- **50 ms remain without any graphics work at all.** A renderer alone cannot reach 33.3 ms: the game's own thread (42 ms with everything moved away) has to lose at least 10 ms more, and drawing has to fit beside it.

## On the desktop (2026-12-24)

Mac, M4 Max. "Before" is 89f77c2, the last state before the speed work. CPU: `uc_replay`, recorded fight to retrace 2400, two rounds, whole process. Live: `uctest run perf`, 1280x720, first train car, every
picture drawn (`UC_BENCH_SHOW_HZ=30`: macOS holds a window to the display's refresh, so only 30 a second are shown). These are wall-clock runs on one machine that was also in use, not the protocol of
`docs/testing/performance-measurement.md`: good for differences of this size, not for a few percent.

| | instructions, billion | ms a frame near the end | live pictures a second |
|---|---|---|---|
| Before | 59.7, 60.2 | 5.0, 5.4 | 243-255 |
| Shared changes only (the normal build) | 55.1-55.9 | 4.6-4.9 | 249-256 |
| Vita translation, desktop graphics front end (`UC_FAST=1`) | 33.0, 33.3 | 2.5 | 303-327 |
| The same with `UC_MODEL_SPLIT=2 UC_PHYSICS_SPLIT=2` | 33.4, 33.6 | 2.3 | 282 (one run) |
| Vita translation and raw command stream | 24.1-24.7 | 1.5-1.7 | 373-377 |
| The same with models, views and physics on other cores | 25.6 | 1.2 | 385-389 |

The three builds that matter were measured again on a quieter machine, one at a time in alternation. Live: the middle of eight one-second counts, three rounds. Fight: the recorded inputs played in the real game with
the picture drawn (`--deterministic --demo-play`), game seconds 22 to 40, two rounds; the same 28,241 draws a second in every run.

| | live, first train car | recorded heavy fight |
|---|---|---|
| Before | 249, 231, 249 | 116, 115 |
| Normal build | 261, 252, 263 | 120, 123 |
| `UC_FAST=1` | 381, 369, 381 | 154, 148 |

Compare the live numbers within one table only: the first one was taken under more load, and its last two rows were not measured again.

- **Taken for the desktop: the third row.** Draws, frames (0 of 2,924 differ) and checkpoints equal the normal build's, on arm64 and x86-64.
- **Not taken yet: the raw command stream.** A draw read from the stream does not know which game function made it (`callsite`). The desktop finds the crosshair (late aim, reticle styles) and the button prompts by
  that. Passing the function along in the stream would open the last two rows.
- The extra cores are off on the desktop: no gain without the stream.
