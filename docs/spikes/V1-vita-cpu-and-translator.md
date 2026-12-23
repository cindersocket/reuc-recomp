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

Tests: the default output is byte-identical to before; `tools/vitacheck_gen` with `tests/test_ppc_vita.cpp` runs random programs through both emitters (not in CMake yet); the recorded fight has the same draw count at all 24 checkpoints, and the same calls in the same order on every guest thread, as the normal build.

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

**The three kinds of graphics work.** Removed: the page marks of all stores and the shadow bookkeeping. Moved to another core: decoding, state, textures, packets, about 46 ms. Left on the game's thread: the library writing its bytes and waiting for the signal. The library's functions are translated code and part of the 56 ms below.

**The game's thread now (about 101 ms):** translated code 56 ms in 421 functions (the ten largest 11 ms), native replacements of game functions about 33 ms, waiting for other guest threads 12 ms. By call tree (Mac, share of the work without waiting): actors and logic 8003D1AC 27%, effects and draw calls 8003D2F4 22%, model animation with its hit tests 8003A864 21%, views and draw lists 8003A46C 15%, the rest 15%.

**What could run beside the game next.** A survey of guest memory on the Mac, from retrace 1200: six animation passes (8003A864) with 576 model steps (80383200), stack and locked cache left out.
- Model steps of one pass share written memory in four small regions only: 806A5600..806A5FE3 (sparse), 806AB600..806AB753, 806C3A90..93 and 806C3C68..6F. A split by model needs its own copy of these, of the stack and of the locked cache for each worker, and the outer passes stay in order. The addresses are observed reuse in one scene, not a proof for all.
- Drawing (8003A46C) and the next frame's logic (8003D1AC) share hundreds of written bytes in every frame, some of them as real input. Whole phases must not overlap.

**Other guest threads (12.7 ms a frame).** Mostly the decoder of the streamed music (802FCE2C and below) and the sound thread (800F72BC). They take turns with the game thread.

**Open**
- The strict order was timed with a stand-in renderer that finishes at once. With a real one the wait for the graphics chip comes on top.
- The unit tests that look at the page marks of stores, and those that need the replaced graphics functions, fail in a `UC_GX_STREAM` build, which has neither. They pass in the normal build. They should be left out of the stream build by CMake.
- Some full runs on the console (three so far) did not end by themselves after the last checkpoint. Not reproduced on the Mac.
- Never measured: 444 MHz, a real renderer on core 2.
