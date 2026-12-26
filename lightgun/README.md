# lightgun

RS3 Reaper light guns for games, as a library of its own. It was written for this port and knows nothing about it: no header of the game is included here, so another port of an arcade or console shooter can use the folder as it is (C++20, GPL-3 as the rest of the repository).

It finds the guns, tells player 1 from player 2 by the switches on the gun, puts them into controller mode, reads aim, buttons and stick, plays the reload (magazine out, strike; or one button; or off the screen), drives slide and lights from the game's ammunition, and runs the gun's own calibration.

## Use

    add_subdirectory(lightgun)
    target_link_libraries(my_game PRIVATE lightgun)        # lightgun_logic alone has no devices and no threads

1. Implement `GunSink` (`light_guns.h`) for a player: aim, buttons, stick, reload, and `magazine(true)` while the gun cannot fire.
2. Keep one `LightGuns` object. Once per loop call `update()` with the players' sinks, whether the game takes input, and where window and monitor are (`GunScreen`: the gun always aims at the whole monitor).
3. `gun_play(options, player, gameplay)` says what the trigger and the stick mean. A game with its own button table changes `fire`, `weapon` and `both` in the result.
4. For slide and lights call `ammo(true, {...})` before `update()`. Without it the gun kicks at each pull by itself.
5. Optional: `offer_calibration()`, `calibrate()` and `calibration()` for a calibration screen. The library says what to show; drawing is the game's.

A game that reads the position only when a shot falls, as arcade boards do, keeps the last `aim()` and hands it over at the trigger.

## Files

| | |
|---|---|
| `light_gun.*` | the reports, and one gun's controls over time |
| `light_gun_rack.*` | which guns are there, whose they are, which commands they need; the time limit of the slide lock |
| `gun_calibration.*` | the calibration |
| `light_guns.*` | the threads around it, and the interface to the game |
| `light_gun_transport.h` | a system's devices: `light_gun_macos.cpp`, `light_gun_linux.cpp`, `light_gun_win.cpp`, `light_gun_vita.cpp` (with the driver in `vita/`, not run with a gun yet). A new system needs this one class |

The first three have no input or output and no clock. `tests/test_light_gun.cpp` runs them and the threads against simulated guns.

**Safety.** The magnet that holds the slide back gets hot. `GunRack` locks it for 10 seconds in any 30 at most, per gun. Do not go around it, and send no other command than the ones listed in `light_gun_rack.h`: some change saved settings of the gun.

Other models: only the RS3 is supported. What is particular to it is `parse_gun_report()`, `gun_player()`, the command texts in `GunRack` and the calibration bytes.
