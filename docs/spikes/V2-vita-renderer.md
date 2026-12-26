# V2: what the Vita renderer has to draw

Status 2026-12-23: measured on the Mac from the recorded fight; a benchmark is ready, a first renderer draws the running game in an emulator, and nothing here was timed on the console. Goal: 30 frames a second with the original look, on the console's own GPU.

## A frame of the fight

120 frames each at two places of the recording, mean (largest):

| | from frame 1500 | from frame 2400 |
|---|---|---|
| Draws | 854 (1060) | 972 (1024) |
| Triangles | 79,000 (99,000) | 89,000 (94,000) |
| Vertices, as decoded | 133,000 (162,000) | 144,000 (152,000) |
| Changes of program or blending | 198 | 189 |
| Programs in use / in the whole stretch | about 74 / 195 | about 73 / 129 |
| of those, different fragment parts | 52 | 53 |
| Draws with blending / alpha test / lighting / fog | 254 / 325 / 611 / 669 | 276 / 421 / 696 / 755 |
| Draws with more than one texture stage (at most 5) | 498 | 618 |
| Draws with indirect texturing (other places of the recording have some) | 0 | 0 |
| Textures, texels in them | 193, 6.0 million | 175, 6.0 million |
| Filled area in pictures, opaque / blended | 4.6 / 2.3 | 3.6 / 2.5 |
| Copies of the picture | 16 | 16 |

- Up to 10 position matrices a draw: 35 and 47% of the draws use more than one, chosen by an index in each vertex.
- The filled area is an estimate: triangles that cross the eye are left out, others are clamped to the picture, and half of the culled ones are counted.
- The copies are 5 of 640x360, 4 of about 320x180 and 7 of 160x90 in every frame. Each ends a scene on a tile-based GPU. They are 1.5 million pixels together, 1.6 pictures of 1280x720.
- 1.6 to 1.7 vertices a triangle after decoding. How many are duplicates that an index buffer could share was not counted.

## The core that feeds it

The reader (`StreamReader`, core 1) turned out to matter as much as the GPU. When it left the game's thread it cost about 46 ms a frame (V1 document, 2026-12-22). In samples of the whole recording on the Mac it now works half as long as the game's thread. If that also holds on the console, it is very roughly 28 ms; `UC_GX_READER_TIME=1` prints the real number. At 30 frames a second it has 33 ms, and drawing comes on top.

Where its time goes (Mac, inclusive, share of its working time): state and packets for the desktop renderers about half (`run` 48, with `refresh` 18, `bind_textures` 8, `decode_run` 11), matrix commands 18 (half of it copying the matrix block for the next packet), register commands 12, reading the commands themselves 14.

## Design that follows

1. No packets on the console. The reader's state goes straight to the GPU's commands, on the reader's thread. The packets stay the reference: the same recording drawn on the desktop.
2. Meshes from display lists stay in GPU memory in the GPU's own vertex format, made once. Matrices go into a ring buffer; a draw points to them instead of copying them.
3. One program for each combination of texture stages, coordinates and lights, made from source on the console with the user's own compiler module and kept there. About 75 a frame and 130 to 200 for a stretch of the fight is a number to compile ahead, not in play.
4. Compressed game textures stay compressed. 6 million texels are 24 MB as RGBA and 3 MB at 4 bits.
5. The 16 copies become passes into targets of our own (next section).

## The 16 copies

Draws between the copies of one frame (presented frame 1600). The number of copies and of draws that read one is 16 in each of the 240 frames surveyed; the order was looked at in this one only.

| Copy | Drawn before it | Read by |
|---|---|---|
| 1, 2 (640x360) | the scene, 581 and 86 draws | nothing in this frame |
| 3 (320x180) | 128 draws | the picture put together for copy 15 |
| 4 (640x360) | nothing | the glow |
| 5 to 14 (320x180 and 160x90) | 16 full-screen quads in all | each other: reduce, blur by adding, blend with the glow of the frame before, enlarge |
| 15 (640x360) | copy 3, then the glow added | the colour correction |
| 16 (640x360) | colour correction, one quad with 4 stages | nothing in this frame |

43 more draws follow and are shown. So one scene pass, a short chain at a quarter and a sixteenth of the size, and one final pass could replace 16 breaks of the scene. Copies 1, 2 and 16 can only be left out if a draw that reads them is recognised in time: other scenes may use them. The glow of the frame before has to be kept.

## Fragment programs

`renderer/tev_cg.cpp` writes the fragment program of a material as Cg source: straight code for its texture stages, alpha test and fog, folded for the material. The whole recording has 89 different materials.

The hardware rounds after every stage; the programs calculate in floats and only round where a rounded value decides. Three choices keep them short: the start values of the registers come a second time already cut to 8 bits, so most programs need no wrapping; a value that cannot leave 0 to 1 gets no clamp; and fog needs one division a pixel, because both sides of it are linear and can come from the vertex program.

| Check | Result |
|---|---|
| `test_tev_cg`, part of the build with clang: 1,500 random materials, 200 random inputs each, against the hardware's rules in whole numbers | 298,608 pixels judged, 10 off by more than 4 of 255 |
| The 89 recorded materials, 20,000 random inputs each (run by hand) | 1,747,503 judged, 2 off by more than 1 |
| Six errors put into the generator on purpose | all found, at least 1,100 pixels each |
| Compiled by the user's own compiler module in an emulator (`tools/tev_check`): 89 recorded, 300 random | all compile |

The pixels that are off have a value exactly on the edge of a compare. About 0.5% of the random pixels and 2% of the recorded ones are not judged, because the exact result itself jumps when a stage is one step off.

Indirect texturing (a texture that moves the coordinate of another) is in the program too: all matrix kinds, formats, biases, wraps and the sum with the stage before. The title screen's background needs it, and the water of the shark tank uses it. 700 more random materials with such stages, checked against the hardware's whole numbers: 139,484 pixels judged, 10 off by more than 4. Nine errors put in on purpose were all found. 100 of them compile in the emulator.

`tools/tev_check` also draws the programs and compares pixels, but the emulator does not give drawn pixels back, so that part has never run.

## Vertex programs

`vertex_cg` in the same file: matrices chosen by the vertex, the two light channels with the lights that are on, texture coordinate generation with its second matrix, and fog. Fog depends on the depth in eye space only, so the processor prepares four numbers a draw in doubles; GX's own formula subtracts two large numbers for every pixel. A coordinate that needs a division gets a third value, and the fragment program divides.

`test_tev_cg` compares 600 random setups with 200 vertices each against a second version of the rules in doubles: none is wrong; the largest color difference is 2.3 of 255. Nine errors put in on purpose were all found. 200 random pairs of vertex and fragment programs compile and link with the user's compiler module in the emulator.

Limits of this evidence: both versions were written from `smoke.slang` by the same hand, so a rule read wrongly would be wrong in both; the division in the fragment program is only compiled, not calculated in a test; matrix indices for textures (none in the counted frames) and emboss are not supported. The recorded frames below are a check that does not share this weakness.

## First pictures

`renderer/vita_gl.cpp` draws the game's frame packets with vitaGL and the programs above. `uc_replay --frames <file> <first> <end>` writes the packets of some frames to a file; `tools/frame_view` draws such a file, on the Vita and with the desktop's Vulkan renderer (target `frame_view`), also as a picture after every packet. Such a file holds the game's art and is never published. It has no call sites, so both renderers draw the game's own glow, which the desktop game leaves out.

Two pairs of frames from the recorded fight, second frame, 640x360 lines shown at 960x544, emulator against desktop:

| | Quiet frame | Busiest frame |
|---|---|---|
| Draws (both frames) | 1,466, none left out | 2,184, none left out |
| Mean difference of 255 | 2.04 | 2.56 |
| Pixels off by more than 16 | 0.46% | 0.60% |
| Pixels off by more than 48 | 0.03% | 0.00% |

Two runs of each give the same picture, byte for byte. What is left is mostly along fine texture detail and was not traced further.

**These pictures need a scene for every draw** (`separate_draws`, a flush after each). With many draws in one scene the emulator loses some of them, or their textures, and different ones in every run. A wait after a draw without ending the scene did not help, nor did a uniform pool of 48 MB instead of 2, keeping the vertex buffers, another memory mode or no texture cache. Whether the emulator, vitaGL or this renderer is at fault is not known. It must be compared both ways on the console first: 900 scenes a frame are no option there.

Rules found on the way:
- vitaGL halves a viewport in whole numbers. An odd size is a pixel short: the glow chain copies 319x179 and lost half its light. Draws use one viewport for the whole buffer with their own put into the projection; copies round up.
- vitaGL forgets the depth of a frame buffer between scenes unless `vglSetFramebufferStoreLoadMode` asks for it. Every picture copy ends a scene.
- 1,610 of the 2,184 draws write a fixed alpha beside a blended color. All fit into one pass: the program writes the value, or, where the blending needs the draw's own alpha, the value was always 0 and the alpha factors are zero.

**The running game.** With `-DUC_VITA_DRAW=ON` the speed test hands each frame to this renderer instead of dropping it. In the emulator the recorded game went from the start through the menus into the train fight: 1,020 frames, 115,659 draws, 131 not drawn (the background of the title screen, one draw a frame, which needs indirect texturing), 70 programs, no graphics error. With that added, a title frame differs from the desktop by 0.26 of 255 on average, and no draw of it is left out. The water has not been drawn yet: the recording does not go there. Seven pictures were looked at, none compared with the desktop's. The run was cut off after 7 minutes, early in the fight. Drawing with a scene for every draw took about 0.7 s a frame there, which says nothing about a console. Textures and copies the game has dropped are freed once a frame.

Not drawn: texture matrices by vertex, prompts. Textures are uncompressed.

## On the console (Vita TV, 500 MHz, 2026-12-23)

**The clock.** The programs ask for 444 MHz, and earlier versions of this page and the messages of the commits 9a89fa1, c072722, bc13a62 and 77e2040 say 444. The console ran at 500: the speed test prints the clock it got, and the counters of `frame_view` give 495 million cycles a second. Every console time on this page is at 500 MHz. At 444 the processor's part would take up to 13% longer; that was not measured.

`tools/frame_view` with the two pairs of frames above, second frame, against the desktop's picture. Read back from the console's memory (`shot.rgba`).

| | Quiet frame | Busiest frame |
|---|---|---|
| Draws a frame | 734 | 1,096 |
| Mean difference of 255 | 2.21 | 2.71 |
| Pixels off by more than 16 / 48 | 0.71% / 0.05% | 0.67% / 0.02% |
| Commands, first version | 586 ms | not measured |
| Commands, vitaGL's draw calls | 46 ms | 67 to 71 ms |
| Commands, GXM's draw calls (now) | 25 ms | 37 ms |
| Then until the GPU is done | 2.5 ms | 2.4 ms |

- **All draws of a scene arrive.** The lost draws are Vita3K's (or how vitaGL and it work together). A scene for every draw gives the same picture and costs 360 ms more: `separate_draws` is for the emulator only.
- The GPU works while the commands are given, so its own time a frame is not known yet, only that it is not behind at the end.
- **A bug that the emulator does not show:** with `int r=int(a_row+0.5)`, `position_rows[r+1]` and `[r+2]` read wrong rows on the console, and the characters were stretched. Three indices, each made from the float, are right. The cause (compiler or chip) was not looked into. Vertex programs have to be looked at on the console, not only in the emulator.
- What made the first version slow: both programs' source was made and compared for every draw. Now a key of up to 108 words finds them. Meshes that the packets share stay in GPU memory: of 102,000 and 164,000 vertices a frame, 2,364 and 3,618 are in meshes that the frame before did not have.
- Where the time went with vitaGL's draw calls, quiet frame, with timers that cost about 4 ms themselves: vitaGL's draw call 15 ms, uniforms 12.5, finding the program 7, attributes 3.6, checks 2.6, fixed state 2.5, textures 1.8, vertices 1.
- vitaGL built with `HAVE_VERTEX_LAYOUT_CACHE=1 NO_DEBUG=1` was not faster (51.7 against 49.7 ms with timers, one run each).

vitaGL copies the whole uniform block of a program, about 3 KB, for every draw that changes one value. So the draws now go to GXM directly, in vitaGL's own context:

- vitaGL still starts the console's graphics, makes textures, copies pictures and clears. `begin` opens its scene with the scissor, `end` puts GXM's state back as vitaGL expects it.
- `buffered_cg` moves the uniforms of a program into GXM uniform buffers by what changes them: the draw's own (projection, fog), position rows, normal rows, colors and lights, texture matrices; registers, and a few values of the fragment program. A buffer is sent when its source is another block than for the draw before. The layout is in `tev_cg.h`.
- Uniforms and meshes of one frame are in a ring of 8 MB. A mesh gets its own memory in the second frame that draws it.
- The frame files now keep which draws share their matrices and uniforms (`UCFRAME3`), because the renderer uses that. Sharing took the uniforms from 10.9 to 7.1 ms in the quiet frame. Older files have to be recorded again.
- `test_tev_cg` runs the programs in this form and fills the buffers by the documented layout: 2,200 materials and 600 vertex programs, result as before.

Where the time goes now, with timers that cost 3 to 5 ms themselves:

| ms | Quiet | Busiest |
|---|---|---|
| Uniforms | 7.1 | 12.6 |
| Finding the program | 5.6 | 9.5 |
| Viewport, scissor, projection | 4.2 | 5.5 |
| GXM's draw call | 2.5 | 3.8 |
| Checks | 2.4 | 3.9 |
| Textures, fixed state, vertices | 3.0 | 4.6 |

GXM itself is a small part. Most of the rest finds out again what changed since the draw before, which the reader knew when it read the registers. Next: the reader gives its state to these calls without packets in between.

Not repeated for this version: the emulator, and 960x544.

### The command reader alone (500 MHz)

`uc_replay --stream <file> <first frame> <end frame>` records the command bytes of some frames with the guest memory they read (9 and 13 MB for three frames). `tools/frame_view` plays such a file: the reader alone, or the reader and the drawing on one thread. The quiet frame's picture differs from the desktop's by 2.22 of 255 (2.21 from recorded packets), the busiest one's by 2.71.

| ms a frame | Quiet | Busiest |
|---|---|---|
| Reader at first | 38 | 60 to 61 |
| Reader after "only changes cost work" | 33 to 34 | 51 to 53 |
| Reader with parsed lists, without packets | 23 | 36 |
| Reading and drawing on one core, packets | about 66 | about 95 |
| Reading and drawing on one core, at once | 53 | 71 |

- The first row of the busiest frame comes from a round with drawing, the others from both kinds of rounds. Drawing costs more here than with recorded packets (25 and 37 ms), where meshes and blocks lie ready in memory.
- Of about 80,000 and 140,000 commands a frame, 30,000 and 59,000 are padding. Most register writes repeat the value that is there. Now only a change makes the next draw build a block again. This is in the shared reader, for every platform with the command stream. Recorded fight: 0 of 2,924 frames differ.
- That gained less than expected. The reader cut off at different depths, busiest frame: reading commands and decoding 275 small meshes 30 ms, state blocks 9, packets 13. On a Mac the same frame takes 10.8 million instructions.
- **Found on the way:** the renderer made a new render target for every picture copy, 16 a frame, and vitaGL hung at the 48th. Targets are used again now. Only the player ran into it, because it did not call `release_unused`; the game calls it once a frame.

**Parsed lists, and drawing without packets.** 99% of the display lists are the ones of the frame before. The reader now keeps each as a short list of operations and plays that (shared by every platform with the command stream). A sink that says `at_once()` gets the reader's state itself with a version for each part, and the Vita renderer sends a part to GXM only when its version is new. No packet is built and nothing is compared a second time. Textures and palettes are looked up by registers and page marks; their bytes are compared only when somebody wrote the page, and at every 256th use.

- The processor's own counters for the busiest frame, reader alone: 16.3 million cycles, 11.3 million instructions, 4.8 million cycles waiting for data, next to nothing for instruction fetches. Two thirds is work and one third is memory, so both fewer instructions and fewer touched bytes help. The counters run while the frame's memory is also written, 33 ms.
- What is left in a sampled profile: walking the stream 13%, indexed matrix loads 10%, playing lists 9%, comparing bytes 9%, decoding the 275 new meshes 6%.
- Checks: 0 of 2,924 recorded frames differ. `UC_GX_CACHE_VERIFY=1` now also compares every part with the last draw's when its version is the same, and every texture and palette that was found without looking; the whole fight gives no report. With the version of the textures taken out on purpose it reports at once; the other parts were not tried that way. The pictures from the console differ from the desktop's as before (2.22 and 2.71).
- The first frame after a scene change is still slow: 170 ms, mostly new meshes and textures.

## The live game with its picture (Vita TV, 500 MHz, 2026-12-23)

`-DUC_VITA_DRAW=ON`: the reader's thread draws while it reads (`runtime/gx_direct.h`), the game runs on another core. The recorded level plays from start to end, 82 game seconds, without an error and with no draw left out. Nine saved pictures were looked at and show nothing wrong. No sound is played and the input is the recording's.

| ms a frame | Wall | Main thread |
|---|---|---|
| First fight (retrace 1140 to 1440), first version, one or two runs | 70 to 82 | 49 to 54 |
| The same, now, one run | 58 to 64 | 50 to 54 |
| Crowded scenes after it (2340 to 2820), now | 76 to 85 | 64 to 75 |
| Worst part (3720 to 4380), without the two loads in it | 82 to 102 | 72 to 92 |

- That is 16 to 17 frames a second in the fight and 10 to 13 in the crowded scenes; the goal is 30. In the crowded scenes the game's own logic is the longest part.
- **Scenes a frame:** vitaGL makes the render target of a large frame buffer for one scene a frame, so each of the 16 copies waited for the GPU. With 8 (`--wrap=sceGxmCreateRenderTarget`) the copies, clears and the output take 2.6 instead of 17 ms of the processor in the busiest recorded frame. The GPU is done about 14 ms after the last command.
- **Programs:** a new one costs the console about a second, and a scene brings up to 110. They are kept in `programs.bin` next to the game's data, made by the user's own compiler on the user's console. The first visit to a scene still stands still for up to two minutes. Open: compile them before the level starts.
- **Memory:** the game's heap ran out at game second 54. Decoded textures now leave it when the GPU has them, the texture cache may hold 80 MB on this console, and display lists that were not called for 256 pictures go with their meshes (**not at first:** the game ends a picture without the command that was counted, so in the live game no list ever went until the correction below). Highest: 112 of 144 MB.
- Hash lookups cost a software division on this processor; `renderer/front_map.h` avoids it for keys asked for lately. Large textures are compared with their source after more uses than small ones. Together with matrix loads four words at a time this gave the reader only 1 of 36 ms.

## Benchmark, ready for the console

A small program outside this repository draws frames of the size above with vitaGL: 900 draws of 90 triangles (270 blended), 74 programs with about 190 changes, up to ten matrices a draw, 192 compressed textures with 6 million texels, at 640x368 and 960x544, with and without a glow chain. It prints the time to give the commands and the time until the GPU is done. Seven cases, so that draw calls, matrices, filled area and glow can be told apart.

It ran to the end in an emulator without a graphics error, with the user's own compiler module. That shows only that it works. Differences to the game: shared state is set for every draw, indices are 16 bits, and the shaders are made up after the survey and are not the game's materials.

## Open
- vkvita was not measured. With GXM's own draw calls the library matters only for textures, copies and clears.
- Whether skinned draws can all use one matrix per vertex in the vertex program at this triangle count.
- Every time in this document that is not marked as measured on the console.

### Less work for the game's thread, and the fourth core

Vita TV, 500 MHz, live with the picture and the reader's thread, the whole recording up to retrace 4140, each row the mean of two runs in the order a b c d d c b a (the last row: a second series with its own control). Frame / main thread in ms:

| Setting | Fight, 1200 to 1440 | 2400 to 2820 | 3720 to 4080 |
|---|---|---|---|
| Before | 61.7 / 52.8 | 79.6 / 67.5 | 87.9 / 76.4 |
| All effects and the skinning matrices on the helper (`UC_EFFECTS_FROM=-1`) | 59.6 / 46.8 | 77.5 / 61.2 | 84.6 / 69.4 |
| and three native parts in the collision and joint code | 59.3 / 45.1 | 76.6 / 58.6 | 83.0 / 66.8 |
| and a second model helper on the system's core | 58.8 / 42.5 | 75.3 / 55.5 | 81.4 / 63.6 |

All of it is the default on the console now; the second helper only where a plugin (CapUnlocker) opens the fourth core.

- **The three parts:** the product of a joint matrix with a constant axis change (`runtime/hle/basis_product.h`), the owner and category checks before a collision test (`tools/vita_hit_filter.py`) and a bound on the occupied triangle slots (`tools/vita_slot_limit.py`). `UC_VITA_COLLISION=ON` builds the last two; the scripts know the code they replace by its hash. Value 2 of each switch runs both ways and compares: no difference in the whole recording.
- **The main thread lost 10 to 13 ms, the frame 3 to 6.5.** The rest went into waiting for the graphics reader, whose own time is 40 to 70 ms a frame. In the fight it is now the longer part.
- **A second model helper used to be slower (66.0 instead of 63.0 ms):** it was bound to core 1, the reader's, with a higher priority than the reader.
- **Dropped:** the port's other threads on the fourth core (`UC_FOURTH_CORE`, no gain) and the only model helper there (1 ms slower).
- **`runClocks` is not to be trusted here.** The kernel's count of a thread's running time was 0.0 ms on cores 1 and 2 while a test loop kept them busy for 82 ms. The "cpu" values of the `[threads]` lines come from it.
- **Pictures:** with the effects on the helper, 19 of 2,924 frames of the recording have one empty packet less, and so another digest. Without the empty packets all frames are the same, with one helper and with two.

### Where the reader's time goes, and the scan of the kept meshes

Probes around the parts of the reader, live, in ms a picture. They cost 13 to 18 ms a picture themselves, mostly in the first two rows:

| Part | Pictures 1081 to 1440 | 2041 to 2520 |
|---|---|---|
| Commands: reading, state, vertices | 38.0 | 40.8 |
| Draws | 22.2 | 21.9 |
| Release of what is no longer used | 5.6 | 12.9 |
| Copies | 2.9 | 3.0 |
| Packets | 2.7 | 2.6 |

In the fight the probes made the frame longer by the time they added to the reader: there the reader alone decides the frame rate.

The release asked every kept mesh, about 20,000 in the late scenes, in every picture. Now new meshes are asked after each of their first pictures and the others in 64 parts. Two runs each, frame in ms: fight 58.8 to 58.0, 2400 to 2820 75.3 to 72.0, 3720 to 4080 81.4 to 75.8. The heap's peak stays at 105 MB. Asking a new mesh only once was not enough: something still holds it then, the heap grew to 125 MB and the fight gained nothing.

**Correction, display lists that nobody calls.** The reader counted pictures at the command that shows one, but the game ends a picture through a replaced function, so in the live game the counter stood still and no list was ever dropped. Now the end of a picture is told to the reader (`end_picture`). The lists level off at about 3,000 instead of growing, and the heap's peak over the whole recording falls from 105 to 77 MB. The frame time stays within 0.8 ms (58.5, 72.8 and 75.4 ms in the three regions, two runs). `UC_GX_READER_TIME=1` prints the number of lists.

### Collision tree: triangles that are missed, in one go

The search of the collision tree calls a test for each triangle. `collision::tree_misses` finds the run of triangles that a segment, sphere or box misses and leaves the last candidate to the original code, which then writes the registers and the stack as before (`tools/vita_tree_batch.py`, part of `UC_VITA_COLLISION`). `UC_VITA_TREE_BATCH=2` compares: 4.4 million skipped tests of the recording were all misses, and all 2,924 frames are the same.

Same program, order off on on off, frame / main thread in ms:

| | Fight | 2400 to 2820 | 3720 to 4080 |
|---|---|---|---|
| Off | 58.3, 58.4 / 42.4, 42.4 | 72.4, 72.5 / 54.4, 54.3 | 75.5, 75.4 / 63.5, 63.5 |
| On | 58.4, 58.2 / 41.1, 41.2 | 72.3, 72.0 / 52.7, 52.5 | 73.0, 75.0 / 57.5, 60.0 |

The game's thread gains everywhere. The frame gains only in the late scenes, and there the two runs differ by 2 ms; elsewhere the reader decides.

**The reader now** (busiest recorded picture, with drawing, `frame_view`): 25 million cycles, of which 6 million wait for data. No function has more than 8% of the samples; 26% are in the system and its libraries. No single function is left whose removal would halve it.

### Drawing on a thread of its own

`runtime/gx_relay.h`: the reader writes each draw into a ring, with only the parts of its state that have another version than in the draw before, and a second thread keeps a copy of the state and draws. At the end of a picture the reader waits until the picture before is drawn, so no picture queues behind another. The thread has the system's core, where a plugin opens it; otherwise the reader's thread draws as before (`UC_DRAW_CORE`).

Frame / main thread in ms, same program:

| | Fight | 2400 to 2820 | 3720 to 4080 |
|---|---|---|---|
| The reader draws (two runs) | 58.4, 58.2 / 41.4, 41.2 | 72.1, 72.2 / 52.7, 52.6 | 72.7, 72.9 / 57.6, 57.6 |
| Own thread on core 3 (two runs) | 54.9, 54.7 / 44.1, 44.5 | 68.4, 68.1 / 55.7, 55.5 | 71.2, 71.3 / 59.9, 59.8 |
| The same with one model helper (one run) | 56.1 / 46.5 | 70.3 / 58.7 | 73.9 / 62.8 |

On core 2 it was slower than without the thread. The reader's own time falls by 12 to 14 ms, the frame by 1.6 to 4.1, because the game's thread gets 2 to 3 ms slower. Why is not known: the four cores share 2 MB of cache and the memory, but locks are possible too. Not measured either: the time from the trigger to the display.

Checks: `test_gx_relay` gives random draws to a sink both ways (also run with the address and thread sanitizers); all 1.4 million calls of the recording gave the same in a private build that compared both ways; six pictures of the console were looked at.

**Rejected: a smaller ring, and draws handed over in groups.** The idea was that a ring of 1 MB drives other data out of the shared cache. One run each, frame / main thread in ms: 1 MB 54.8 / 44.4 in the fight, 128 KB with groups of 16 draws 58.3 / 42.2, 64 KB 61.3 / 41.7, 1 MB with groups 54.8 / 44.0. The reader waits for room in a small ring and the frame gets longer. The game's thread then gets its 2 to 3 ms back: it is slower when the reader and the drawing overlap more, whatever the size of the ring.

### What the game's thread does with its time (processor counters, live with the picture)

`profile` in bench.txt with libperf, sampler idle. Per frame, mean of two runs (a, b, c, d, b, a), ms at 500 MHz:

| | Fight | 2400 to 2820 | 3720 to 4080 |
|---|---|---|---|
| Frame | 55.3 | 68.9 | 71.9 |
| Main thread holds the turn | 44.5 | 56.1 | 60.1 |
| of that it runs / waits | 36.2 / 8.4 | 46.2 / 10.0 | 51.2 / 8.9 |
| Other guest threads and switching | 10.8 | 12.8 | 11.9 |
| Stalls on data / instructions while it runs | 6.9 / 2.2 | 8.2 / 2.7 | 8.3 / 2.8 |
| Instructions, millions | 10.4 | 13.4 | 15.1 |
| The same with the commands discarded: frame / runs / waits | 49.9 / 32.7 / 8.7 | 62.4 / 41.9 / 9.9 | 67.1 / 47.2 / 9.2 |

- **The cores slow each other down through memory.** Without the reader's work and drawing the thread executes the same instructions with the same number of cache misses in 3.5 to 4.3 ms less. Three quarters of that are stalls.
- **Free graphics would gain 5 to 6.5 ms a frame now.** The game side is the limit.
- **19 to 23 ms of a frame are not work of the main thread:** it waits, or another guest thread has the turn. The waiting stays without graphics, so it is not the reader.
- With one model helper the thread executes 1.5 million instructions more and the frame is 2 to 3 ms longer.

**Where it waits** (timers in a private build, live, ms a frame): for the views' helper 3.2 to 6.1, for the model helpers at the end of three groups 1.8 to 3.0, for the sound mixer 0.4 to 0.5. With no thread ready at all, 0.2 to 3.7.

### Shorter waits for the views

In about 60% of the frames the logic waited for the views at 802855C8, GXSetCopyClear, which sets the colour of the next clear. Its three commands already go behind those of the views. The flag it changes in the library is now written when the views are done (`views_copy_clear`, `UC_VIEWS_CLEAR=0`: off). Alone this gains nothing, the next wait comes right behind it: the particle update. Particles belong to the picture before, not to the views. So 801CC1E0, 8013D300, 80350B64 and 8014CE14 now wait only for the steps that make that picture and until the reader has read it (`views_wait_picture`, `UC_VIEWS_PICTURE=0`: off).

Vita TV, order on off off on, frame / main thread in ms:

| | Fight | 2400 to 2820 | 3720 to 4080 |
|---|---|---|---|
| Off | 54.9, 54.9 / 44.6, 44.8 | 68.8, 68.3 / 56.0, 55.8 | 71.5, 71.8 / 60.4, 60.3 |
| On | 53.8, 54.1 / 43.5, 43.6 | 66.7, 66.7 / 53.7, 53.9 | 70.0, 70.4 / 58.7, 58.7 |

Checked with `UC_VIEWS_SPLIT=1`, which runs the views as late as the waits allow, and with two threads: all 2,924 frames are the same. The late order finds a wait that is missing: with 803455E0 in the list 1,375 frames differ, nearly all in materials only. That function moves one effect and is called from the particle update itself, so in most frames the logic still waits there, 3.4 ms a frame. Letting only that call pass fails too (1,507 frames). What the views read of it is not known yet.

**What was left, and why.** With the views' writes hidden from the logic by address range, only particle memory mattered: for each effect that they draw themselves the views clear a flag (80347C88) and set a colour (80144538), and the logic goes on from there. They do this in one call, 800AA140, made once a frame by an object of the scene and finished at 60 to 70% of the views' time. 803455E0 now waits for that call instead of the whole views (`views_own_effects`, `views_wait_effects`; `UC_VIEWS_EFFECTS=0`: off). If the frame before made another number of such calls, it waits for all of the views as before; the one frame in which a second call first appears is not covered.

Order on off off on: the wait for the views falls from 3.60 to 0.33 ms a frame. Frame / main thread in ms:

| | Fight | 2400 to 2820 | 3720 to 4080 |
|---|---|---|---|
| Off | 54.4, 54.2 / 43.9, 43.8 | 66.6, 67.0 / 54.1, 54.1 | 70.4, 70.2 / 58.9, 59.0 |
| On | 53.2, 53.4 / 42.5, 42.7 | 66.7, 66.5 / 52.7, 52.7 | 70.0, 69.7 / 58.3, 58.3 |

The frame gains less than the wait was. The logic and the views now overlap more and slow each other, and in the crowded scenes the game waits about 1 ms longer for the reader, which takes 45 ms a picture there.

Check: `UC_VIEWS_HOLD=1` stops the views behind that call until the logic asks for them, at its end in 2,631 frames. All 2,924 frames are the same, also with a reader that is slowed down (`UC_GX_STREAM_LATE=300`) and without the hold. With all effects on the helper the known 19 frames differ. Six pictures of the console were looked at.

### The sound thread

Samples of the game's sound thread in the fight: nearly all of it is work. The voice updates (803B2A84) turn interrupts off and on around small steps, and every one of these calls saved and restored the 45 bytes that a rollback needs to resume a thread. A build without rollback (`UC_VITA_NO_ROLLBACK`) has nothing that reads them, so `PendingHle` is empty there.

Order old new new old: the thread takes 5.4 instead of 5.7 ms a frame in the fight, 7.0 instead of 7.5 from 2400 to 2820 and 6.1 instead of 6.5 from 3720 to 4080. The frame stays at 53.3 ms in the fight, goes from 66.4 to 66.2 and from 69.9 to 69.1. The replay of the full recording has the same 2,924 frames with the bookkeeping and without it.

What else is in the thread: 0.7 ms of waiting for the mixer, which has only just got the frame when several sound frames fall due at once, and 0.6 ms for the benchmark's own log file.

**Rejected: heavy models first.** The cores take the models of a group in the order of the list, and the heaviest often come last. Simulated with the measured cost of every model: the list order is 10% above the ideal, but starting the two helpers on the two heaviest models of an earlier frame wins only 3% of it, about 0.4 ms a frame. A full sort by cost would win most of the rest, but the models that make sounds or draw random numbers must wait for all earlier ones, and with all cores in such a wait nothing would go on.

### Voices: one read instead of many

The slowest steps of the recording were those in which a voice starts. The game opens the file, reads two headers and then several small blocks, all in one step and synchronously, and every read opened the file again: about 9 ms each on the console, while no other guest thread may run. Reads from `Data/sound/stream/*.brstm` now go through two blocks of 64 KB (`runtime/hle/dvd.cpp`; `UC_VITA_STREAM_CACHE=0` off, 2 reads again and compares). Opening or closing the file drops its block.

| | Off | On |
|---|---|---|
| Slowest step from 3600 to 4140 (older program, two runs each) | 221, 218 ms | 123, 120 ms |
| That step, 4074 | 221, 218 ms | 94, 94 ms |
| 99th percentile of the steps there | 124, 119 ms | 107, 110 ms |
| Frame now, fight | 53.1, 53.3 ms | 53.4, 52.8 ms |
| Frame now, 2400 to 2820 | 66.6, 67.1 ms | 65.9, 66.1 ms |
| Frame now, 3720 to 4080 | 69.6, 69.6 ms | 68.2, 68.1 ms |

Check: value 2 over the full recording finds no block that differs (63 blocks read, 213 reads served from them), all 2,924 frames are the same with 1 and 2, and `test_dvd` covers the ends of a block and of a file and a file that changed between two openings.

Open: on the Wii a synchronous read stops only the thread that asked. Here it stops the game until the block is there.

### Glue on the game's thread

A sampled profile of the game's thread (58 ms in the late scene) has about 8 ms of system calls and of the port's own code. Two parts were for nothing:

- The input snapshot looked through all actors for the enemies, at every input sample and prompt. Only the test server and the probe's log read them; everybody else now asks for the snapshot without them, on every platform. The replay does not switch the test server's state on any more.
- `KeepPreserved` puts 360 bytes of registers aside around each call from native into translated code. The compiler made six calls of the system's `memcpy` of it; now it is a few NEON loads and stores in place.

Together, mean from 1200 to 4080, two runs before and four after: game's thread 46.0 to 45.6 ms, frame 61.5 to 61.4; without one stalled half second (81 ms a frame on the game's thread, seen in one of the four) 45.5 and 61.2. In the fight 42.6 to 42.3. All 2,924 recorded frames are the same.

**803455E0 is only a getter.** It returns the effect manager; what its callers do next is what needs the views' effects to be drawn. **Rejected:** 8013E16C asks the effects' heap for its size and its free part, which drawing does not change, so it need not wait (the frames stay the same with the views held to the end). But the wait of about 1 ms there does not turn into time won: game's thread 45.9 instead of 45.5 ms, frame 61.7 instead of 61.2 (two runs each).

**Also rejected:** batches of 233 points for the unweighted transforms of 800A4434, 0.3 ms slower on the game's thread.

### Sound on its own core: works, not worth it

The sound thread takes 5 to 7 ms a frame on the game's core. A worker on another core ran its loop 803AC348 and the audio interrupt 80275F34 in batches: the audio frames that came due in a picture were done beside the logic of the next one, and the game waited before it entered the sound library (80397000 to 803B47FF) or the console's audio library (80273600 to 8027EBFF).

- **It is safe in the recording.** Early, late and random schedules gave the same 2,924 pictures; with the worker held back until somebody waits, all memory was the same at the end of the test. A trace of all accesses (3.4 billion of the game, 348 million of the sound) found only the interrupt stack, the word of the current thread and the voices' parameters in common. The mixer's channel flags, set before the trace began, showed up in the memory comparison.
- **It gains little.** On the console, two runs each, the same work (41,217 draws in 49 windows):

| ms a frame | sound on the game's core | on the fourth core |
|---|---|---|
| fight | 55.2 | 56.0 |
| 2400 to 2820 | 76.1 | 73.9 |
| late | 77.4 | 75.8 |
| 1200 to 4080 | 68.1 | 67.4 |

The game waits for the worker in many frames, up to 4 ms a picture on average in the crowded part, because it asks the sound library for something early in the frame. On cores 1 and 2 the frame was longer than on the fourth (one or two runs).

- **Compare like with like.** With the worker the game sees the end of a sound up to one frame later. One event after retrace 1136 then comes a frame later, the recorded input plays out another fight, and that one is heavier. Against the build without the worker it looked 6 to 15 ms slower, which says nothing. The table compares the same schedule on two cores.

The memory tracer (`UC_TRACE_MEM`) did not see the accesses of the code for the Vita; `runtime/ppc_vita.h` has the hooks now.

### The rigid bodies beside the logic

The logic step 8006648C runs four large jobs in a row. A memory trace of 60 steps in the fight and 60 in the late scene, without the game thread's stack:

- **The actors (801AEE20) share 600 to 1,000 words a frame with 800F2B00 and more with 801CC1E0**, spread over the objects. They cannot run beside each other as they are.
- **The rigid bodies' step (80159BC0) shares nearly nothing with what follows it:** the frame's time step, which it reads before it starts, and two words that 801BC280 changes in some frames. The model pass is the first to use its results.

`runtime/hle/physics_split.h` runs that step on core 2. The game waits for it before 801BC280, before the model pass and before every function of the library. Vita TV, 500 MHz, two runs each in the order a b c c b a, the same 41,968 draws in 49 windows, frame / main thread in ms:

| | fight | 2400 to 2820 | late |
|---|---|---|---|
| off | 52.7, 53.0 / 42.3, 42.2 | 65.8, 65.8 / 52.9, 52.6 | 67.5, 67.7 / 58.4, 58.3 |
| core 2 | 52.9, 52.6 / 42.7, 42.3 | 65.2, 65.5 / 52.6, 52.4 | 65.3, 65.3 / 55.3, 55.4 |
| fourth core | 53.2, 53.2 / 43.3, 43.4 | 65.9, 65.8 / 53.5, 53.3 | 68.4, 68.2 / 58.9, 58.8 |

It gains 2.4 ms where bodies move (the late scene) and nothing measurable elsewhere. Why the fourth core gains nothing was not looked into.

Checks: all 2,924 pictures are the same in every mode. With the worker in the original order, in parallel (two runs) and held back until somebody waits (`UC_PHYSICS_HOLD=1`), the memory is the same at all 82 marks. Against the build without the worker 22 words of the library's own structures differ at mark 3480: it does not fill them, so they show what was on the stack. In the translated code nobody outside the library was found to keep a position of a body; the seven results that are kept look like handles. Other levels were not played.

### Meshes outside the picture

A third to a half of the draws the game sends are outside the picture. The command reader now tests the box of each kept mesh against the four sides of the view before it works out anything else of the draw (`renderer/gx_clip.h`). What such a draw would have needed waits for the next one that is drawn. Points, lines, small viewports and projections without perspective are left alone. `UC_GX_CLIP=0` draws everything, `1` leaves them out (the default where the renderer draws at once), `2` draws everything and checks each decision with every vertex.

Vita TV, 500 MHz, one program, order off on on off, frame / main thread in ms:

| | fight | 2400 to 2820 | late |
|---|---|---|---|
| everything drawn | 52.8, 53.1 / 42.1, 42.1 | 68.3, 66.3 / 54.3, 52.5 | 65.4, 65.0 / 55.0, 54.9 |
| left out | 52.4, 52.0 / 41.3, 41.0 | 63.7, 64.2 / 51.3, 51.1 | 64.1, 63.8 / 54.0, 53.8 |

The two runs with everything drawn differ by 2 ms from 2400 to 2820; in an earlier series they took 65.6 there. The gain is about 1 ms. The first version of the test, one number at a time, took 2.5 ms a picture in the reader; the present one tests four sides at once.

- **The reader itself is the long part of drawing.** It waits less than 1 ms a picture for the drawing thread, which waits 12 to 30 ms for it (`UC_GX_READER_TIME=1` prints both).
- **Where its 40 ms go in the late scene** (`profile 0` in bench.txt samples it): 18 ms replay about 1,800 lists that have not changed, 5 of them for matrices; 14 ms read 10 to 17 lists that the game writes again for every picture, 6 of them to build about 200 small meshes.

Checks: with `UC_GX_CLIP=2` all 2,924 pictures are the same and no decision was wrong. A generated test plays random lists with and without leaving out.

Three of the console runs of this day ended the replay and then hung while the guest threads were stopped, two of them in a program without this change. A lost wake-up is likely, not proven. The replay now wakes the scheduler again if it does not end in time (`[end] scheduler wake retry`); none of the eight runs since has hung.

**Rejected: 8003A900 beside 8003A6AC.** They share only a few words, but most of both is model groups that the helpers share already, and waiting for them.

### Lists that are new in every picture

10 to 17 display lists, about 120 KB, are written again for every picture (effects, the screen display). The reader recorded each of them for a replay that never came. Now a list whose content was another one three times in a row is only read. It is recorded again once it is called with nothing written since. The 2,924 pictures are the same, and a generated test rewrites lists at random. On the console the frame is as long as before: fight 51.1 to 51.4 ms, 63.5 to 64.0 and 63.5 to 63.8 (two runs).

### Scripts of the actors, matrices of the camera, meshes outside the picture when they are read anew

- **Scripts.** 80077408 reads the actors' scripts as text, word by word, in every step. `tools/vita_actor_token.py` reads operators, commands, numbers and quoted words directly, looks a command up eight at a time and leaves everything unusual to the translated code (`UC_VITA_SCRIPT_SCAN`, `UC_VITA_SCRIPT_CHAR`, `UC_VITA_TOKEN`, `UC_VITA_INTEGER`, `UC_VITA_LITERALS`; 0 turns one off).
- **Matrices.** The native product of a matrix with an array only knew the Wii's locked cache as its target. The model helpers write to memory, so theirs took the slow way (`UC_VITA_VIEW_ARRAY`). The normal matrices are copied at once if no joint asks for something else (`tools/vita_camera_rows.py`, `UC_VITA_CAMERA_ROWS`).
- **Meshes outside the picture** were left out only when their list was replayed; now also when it is read anew.

In one program, off on on off, without the last point: fight 50.8 to 49.5 ms, 2400 to 2820 63.3 to 61.9, late 64.4 to 61.3; the game's thread 1.7, 2.1 and 3.5 ms less. In the present program, all three, against the state before (two runs each), frame / main thread in ms:

| | fight | 2400 to 2820 | late |
|---|---|---|---|
| before | 51.4, 51.1 / 41.4, 41.3 | 63.5, 64.0 / 51.5, 51.3 | 63.8, 63.5 / 53.8, 53.8 |
| now | 50.4, 50.0 / 40.1, 39.9 | 65.9, 62.9 / 51.6, 49.5 | 61.9, 61.8 / 51.4, 51.3 |

The 65.9 has one half second of 86 ms at 2700. Such stalls were seen before in single runs; the cause is not known.

Checks: all 2,924 pictures are the same with everything on, off, and with every word and letter compared with the translated code (300,000 words, 900,000 letters), and the same as those of the program of 2026-12-23. The generated test of the clipping now also rewrites lists.

### Profile-guided build of the live game

`scripts/vita/pgo.sh` with the present options: fight 55.0 to 53.1 ms, 68.3 to 66.8 and 71.3 to 69.3 (two runs each, order a b b a, before the shorter waits). That is about 3%, less than the 5 to 6% of the older builds. Several threads count without locks, so the compiler refused the counts as inconsistent; `-fprofile-correction` lets it smooth them.

The same with the present program, profile made anew, two runs each, frame / main thread in ms (Vita TV, 500 MHz):

| | fight | 2400 to 2820 | 3720 to 4080 |
|---|---|---|---|
| normal build | 50.4, 50.0 / 40.1, 39.9 | 65.9, 62.9 / 51.6, 49.5 | 61.9, 61.8 / 51.4, 51.3 |
| profile-guided | 48.8, 48.5 / 38.2, 38.0 | 61.4, 61.1 / 47.3, 47.6 | 60.7, 60.7 / 50.7, 50.2 |

It makes every thread shorter, the reader too. The profile fits only the local sources and is not in the repository.

### The reader is the limit again: three things that gain nothing now

Work taken from the game's thread no longer shortens the frame. The logic must not begin before the reader has read the main scene of the picture before (a guest thread, number 8, waits for draw-done), and what the logic saves turns into that wait.

- **The hit meshes of the actors beside the game** (`runtime/hle/hit_mesh_split.h`, `UC_HIT_MESHES=2`, off by default). 800A41C4 moves about 85 meshes a frame to the pose of their model. Memory traces of two scenes: until 8003A900 nothing changes what it reads, and only the hit test 8003E534 of the next step reads the result. On core 2, in the profile-guided build, order off on on off, frame / main thread in ms:

| | fight | 2400 to 2820 | 3720 to 4080 |
|---|---|---|---|
| off | 48.4, 48.6 / 38.2, 38.2 | 61.5, 61.5 / 47.8, 47.8 | 60.5, 60.4 / 50.7, 50.4 |
| on | 48.8, 49.2 / 37.2, 37.1 | 61.6, 61.8 / 46.5, 46.3 | 60.1, 60.3 / 48.8, 48.3 |

  In the normal build it is the same: 1.0 to 1.8 ms less for the thread, the frame unchanged, thread 8 holds the turn 1.4 to 1.8 ms longer. Worth another try when the reader is shorter. Check: all 2,924 pictures are the same, free and held back until somebody waits (`UC_HIT_MESHES_HOLD=1`), and at retrace 3960 all memory outside the workers' own.
- **An earlier signal** (`UC_GX_STREAM_AHEAD=1`). There is one draw-done a picture now, so it does let the logic begin earlier, and with a reader slowed down by 0.3 and 2 ms a job all pictures stay the same. But the frame is longer: 52.4, 65.6 and 63.2 ms instead of 50.5, 62.8 and 61.8. The game's thread and the sound thread are each 1 to 3 ms slower when more runs at the same time.
- **The rigid bodies' step before the views on core 2** (higher priority): 0.0 to 0.3 ms, not kept.

So the cores hold each other up, and only less work helps: in the reader first (30 ms a picture in the fight), then everywhere.

**What a better translator can still win.** In the late scene translated code is 46% of the game's thread, spread over more than 300 functions; native parts are 35%, waits and system calls 15%. Of the instructions of the 60 hottest translated functions, weighted by their time, 9% load or store the guest's registers and 7% swap bytes. That is about 2 to 4 ms if all of it went away.
