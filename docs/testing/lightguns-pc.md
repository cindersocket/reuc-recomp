# First test of the RS3 guns on Linux and Windows

The device code for both systems (`lightgun/light_gun_linux.cpp`, `lightgun/light_gun_win.cpp`, `lightgun/gun_mouse_win.h`) was written on a Mac. It compiles for both, the parts without devices have generated tests, and no real gun has been behind it yet. Go in this order; each step relies on the one before. The game writes what it does with the guns to its log, in lines that begin with `[lightgun]`.

Keep the maker's calibration program at hand, for the case that a calibration goes wrong.

1. **Found.** Start the game with gun 1, then with both. The log says `RS3 gun found: player N` for each, and the in-game menu (Tab), Light guns, shows them.
   - Linux: "no access" means that the rule file is not in effect. `getfacl /dev/hidrawN` must list your user.
   - Linux: `ls /dev/ttyACM*` must show one port per gun (`/dev/ttyUSB*` with the maker's driver).
2. **The right gun gets the command.** Turn Recoil on, load a mission and shoot with gun 1, then with gun 2. Each trigger kicks its own gun. `command ZJ sent` appears for both; `not sent` on Windows means that another program has the port.
3. **From mouse to controller.** Put a gun into mouse mode by hand, move it, start the game, quit. It has to be a controller in the game and a mouse afterwards.
4. **Empty magazine.** Empty the handgun: the slide locks once and lets go after about ten seconds at the latest. Reload: it lets go at once.
5. **Plugging.** Pull a gun out while its trigger is held, plug it in again, and quit within two seconds after plugging it in. Nothing keeps firing, and the gun kicks by itself afterwards.
6. **Calibration**, one gun, then both. Cancel once with Esc and once by quitting the game, before a full run. Close Steam first: a program that asks the gun for its name meanwhile disturbs the gun's count.
   - Windows: the shots at the targets reach the game through Raw Input. If a shot does nothing, that is the part to look at (`raw_input_backend.cpp`, `gun_of`).
   - Windows: gun 2 alone, player 1 with a mouse: that mouse may rest for up to five seconds after gun 2 is plugged in, not longer.
7. **Aim** on the second monitor, with 125% or 150% display scaling, and on Linux under Wayland: the sight has to follow the gun into all four corners.
8. **No double.** In the menu the guns must not show up as gamepads, and joining as player 2 must not ask about a new mouse.
9. **Gun 2 alone.** Player 1 with a keyboard and mouse, gun 2 as player 2: the pictures of the buttons must be the gun's. On Linux they used to stay the gamepad's.

What is known to be missing: the Steam Deck's own menu (Game Mode) starts no guns, and the rule file may have to be installed again after a SteamOS update.
