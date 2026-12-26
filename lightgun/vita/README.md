# Light guns on the Vita TV

The Vita's system hands a program only the movements of a USB mouse, never where a gun points, and nothing of its serial port. `lightgun.skprx` is a small kernel plugin that takes the RS3 guns and passes their reports and commands on; `../light_gun_vita.cpp` is the library's side of it.

**State: builds, not run yet.** Nobody has had a gun on the console so far.

## What is needed

- Vita TV with taiHEN and unsafe homebrew. (A handheld Vita has no USB port for this, and the guns need their four sensors around a monitor.)
- Two guns and one USB port: a USB hub, with its own power supply. The guns' 24 V supplies for the recoil are separate. Two guns on one hub are told apart by the switches on the guns (player 1, player 2).

## Build

    cmake -S lightgun/vita -B build-lightgun -DLIGHTGUN_DEBUG_SCREEN=$VITASDK/share/gcc-arm-vita-eabi/samples/common
    cmake --build build-lightgun

gives `lightgun.skprx`, `liblightgun_stub_weak.a` and the test program `lightgun-probe.vpk`.

## Use in a program

Link `liblightgun_stub_weak.a` and `light_gun_vita.cpp`. Calls into a kernel plugin are bound when a program starts, so the program looks for the module `lightgun` first; if it is not there it loads the plugin (`taiLoadStartKernelModule`, from `ux0:`, not from `app0:`) and starts itself again. `probe.cpp` shows it. Nothing has to go into the taiHEN configuration.

The plugin also takes the system's driver `usb_charge` out, which claims USB input devices for itself; other plugins for USB controllers do the same. It is back after a restart of the console.

It sends only the commands that are listed in `light_gun_rack.h` and refuses every other text.

## To find out with the probe

1. Copy `lightgun.skprx` to `ux0:data/`, install and start the probe, then plug in the hub with both guns. Do both show up? Also if they were plugged in before the start?
2. TRIANGLE (controller mode): do reports of 8 bytes that begin with `03` arrive, and how many a second with both guns moving?
3. CIRCLE: does each gun kick once?
4. The bytes behind "place": do they differ between the hub's sockets, and are they the same after plugging in again?
5. Unplugging and plugging in 40 times: a similar plugin found that the system loses a request each time, and it has 64.
6. Standby and wake.

The log is `ux0:data/lightgun.log`.
