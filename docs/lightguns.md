# Light guns and the Wii Remote

The game has two ways to take a pointing device:

- **Mouse** (default). The game reads raw mouse motion, like any shooter, and adds it up. A light gun does not work well this way: it tells Windows *where on the screen* it points, and a raw-motion reader turns that into jumps that are mostly thrown away, so the crosshair drifts like a trackball.
- **Light gun (absolute pointer).** The game follows the position of the Windows cursor inside its window. Whatever moves the cursor to the place you aim at is enough: Sinden, GUN4IR, Retro Shooter Reaper, a Mayflash Dolphin Bar in a mouse mode, a tablet.

Switch it in the launcher (**Controls** page, **Pointing device**) or in the in-game menu (**Controls** tab). It applies at once; close the menu and the game takes the cursor.

In light gun mode the cursor is hidden and stays inside the game window, the mouse sensitivity slider does nothing, and **Aim smoothing** steadies a pointer that jitters (infrared guns do). Start with 0% and raise it only if the crosshair shakes.

## Retro Shooter RS3 Reaper

The game talks to these guns directly. Plug in one or two, start the game and play: it finds them, reads their player numbers and switches them to controller mode. A gun that was a mouse becomes one again when you quit, if it was moved or used as a mouse before the switch; otherwise the game cannot know and leaves it a controller.

This was built and played with two guns on a Mac. **The Linux and Windows parts have not been tried with a real gun yet**; `docs/testing/lightguns-pc.md` says what to check first.

- **Players.** The switches on the gun decide who it is: SW1 off = player 1, SW1 on = player 2 (SW2 off for both). With both guns connected both players have a cursor in the game's menus from the title screen on, and either can choose there. Whoever picks a character plays, so the second gun can also play alone (as the game's player 2, on the right side of the screen). *Disconnect the second player* in the menu takes the second gun out until its front button is pressed or it is plugged in again. Guns set to player 3 or 4 are not used.
- **Permission.**
  - *macOS* asks for **Input Monitoring** the first time. Allow it (System Settings, Privacy & Security) and start the game again.
  - *Linux* needs a rule file that lets you use the guns. It lies beside the game (in the source: `scripts/linux`). Run `sudo cp 70-uc-lightgun.rules /etc/udev/rules.d/ && sudo udevadm control --reload && sudo udevadm trigger`, then plug the guns in again.
  - *Windows* 10 and 11 need nothing. Only one program at a time can have a gun's serial port: close MAMEHooker, DemulShooter and the like, or there is no recoil and no switch to controller mode.
- **Steam Deck.** The guns work with the desktop menu (Desktop Mode, or the game started with `--ui desktop`), not with the Deck's own menu in Game Mode.
- **Calibrate** the guns for your screen before you play, and again when you stand somewhere else or move the sensors: see below.
- **The mouse rests.** While player 1's gun is plugged in, the game ignores the mouse and shows the gun's controls. The in-game menu (**Tab**) still takes the mouse. Unplug the gun and the mouse aims again.

| Control | In the game |
|---|---|
| Trigger | Fire, confirm |
| Magazine release, then a palm strike | Reload |
| Little stick | Look around; press it for the next weapon |
| Front button on the side | Picks up the item you point at, and answers the game's button prompts. Anywhere else it is the knife: one stroke for each press |
| Rear button on the side | Grenade; back in the menus |
| Front and rear button together | Pause, and on with the game |
| Palm strike or a fast sweep | When the game asks you to shake |

**Calibration.** On the title screen, hold a gun's front button until the bar in the lower right corner is full. Or press **Calibrate the light guns** in the in-game menu (**Tab**), **Light guns**. The guns of player 1 and player 2 take their turns; guns set to player 3 or 4 are left alone.

1. Stand far enough back for the gun to see all four sensors and pull the trigger. The front button skips this gun.
2. Shoot the four targets: middle, top left, bottom right, top right. Keep aiming at the target after the shot until the next one appears: the gun measures just after the kick. You have 30 seconds.
3. The gun saves and restarts, which takes about three seconds. Leave it plugged in.
4. At the end each gun has a sight on the screen, to check the result. The front button or **Esc** goes back.

The game stands still meanwhile and no shot counts in it. The gun itself keeps the calibration, so it also holds in other programs. **Esc**, running out of time or unplugging before the last shot leaves the old one as it was. The slide kicks for each shot at a target, unless **Recoil** is off.

**Reload** is in the in-game menu (**Tab**), **Light guns**:

- For each player: **Drop the magazine, then slap it back in** (default), or **Just slap the magazine**.
- Off the screen, for each player: **Shoot off the screen**, or **Point below the screen** (the gun does this one itself). Off by default. The magazine works as well.

**Buttons.** The same page lists what each control does. Click an action and press a button on the gun, **+** adds a second one, **Clear all** removes them, and **Restore default bindings** brings the table above back. It applies at once, to both players' guns, and the prompts in the game follow. The stick always looks around, and the reload chosen above always works: a button for **Reload** is an extra. Joining as player 2 and calibrating stay on the front button. If you give **Interact** a button that is not the knife as well, holding that button brings back the original's gestures: sweep the gun for the knife, pull the trigger for a grenade.

**The pistol.** With a gun in your hand, every pull of the trigger is a shot. The original makes the handguns wait about a quarter of a second between shots, which loses pulls. To keep the balance, the reload takes longer by the time your quick shots saved, so a magazine and its reload last about as long as before. Other weapons keep their own pace.

**The game's own pages.** The training pages and the options name the controls you have in your hand: gun, mouse and keyboard, or gamepad. **Options**, **Controller Setup**, **Key Configuration** lists every control of each player and has three buttons per player:

| | A | B | the third button |
|---|---|---|---|
| Light gun | Magazine release and slap | Slap only | Shoot off the screen |
| Mouse and keyboard, gamepad | Standard buttons | Fire and Interact swapped | Reload by shooting at the edge (player 1 only) |

They change the same settings as the in-game menu. In a network game the texts name no device, only "the controller", because both players share them.

An empty weapon does not reload by itself. The trigger clicks, the game's "reload" flashes beside the sight, and the hand below it shows the next move.

**Slide and lights.** The five lights show how full the magazine is and the slide kicks with each shot. On empty the slide locks back until you have reloaded. To keep its magnet cool, the game never locks a gun's slide for more than 10 seconds in any 30. After that it closes, lights up and stays closed, even though the weapon is still empty. If the game crashes, a gun may stay under its control and stop kicking: start the game again and quit it normally. While the game runs, no other program can send commands to the guns.

**Looking around with two players.** Both sticks turn the view. Pushed the same way they are no faster, pushed against each other they cancel out. The game's own options let you give the camera to one player.

**Quiet play.** Switch **Recoil** off in the same menu and the slide never moves. The lights then stay as they are, because every light command also kicks the slide.

**Full screen.** The gun aims at the whole monitor, so the game goes to full screen as soon as it finds one. You can pick the monitor in the menu. Your own window setting comes back when you play without a gun.

## Reload by shooting at the edge of the screen

A light gun has no "off-screen reload". The game offers a replacement, in the same settings: **Reload by shooting at the screen edge** with **Corner** (a shot in a corner reloads) or **Edge** (a shot near any edge reloads), and the **Zone size** (1-20% of the window, 5% by default). The shot is not fired: the game sees a reload. It works in the mouse mode too and only while playing. It is off by default, because an enemy standing in the corner would not get your shot.

If your gun sends its own "off-screen" button (Sinden and GUN4IR can send a right click), bind **Reload** to that button on the Controls page instead.

## Per device

| Device | Mode to use | Notes |
|---|---|---|
| Sinden Lightgun | Light gun | Use windowed or borderless mode: the border the Sinden program draws over the screen must stay visible. Calibrate in the Sinden program. |
| GUN4IR | Light gun | Mouse mode of the gun. |
| Retro Shooter RS3 Reaper | no setting needed | See above. |
| Mayflash Dolphin Bar, mode 1 or 2 | Light gun | The Wii Remote's pointer moves the cursor. |
| Mayflash Dolphin Bar, mode 3 | (gamepad) | Looks like a gamepad: no pointer. |
| Mayflash Dolphin Bar, mode 4 | Wii Remote | See the Wii Remote part below. |

Gun buttons arrive as mouse buttons (the trigger is usually the left button, which the game binds to **Interact**; the right button fires by default). Rebind them on the **Controls** page: put **Fire** on the trigger and **Reload**, **Knife** and **Grenade** on the other buttons.

For two guns see [Two players on one computer](local-coop.md#two-mice-and-light-guns).

This mode (not the direct support for the RS3 Reaper) was written from the makers' documentation and could not be tried with real guns. Please report what works and what does not.

## Wii Remote

The game also talks to a Wii Remote directly: the pointer from its infrared camera, the buttons, a Nunchuk, and swings and shakes.

**Connecting**
- Bluetooth: in Windows, *Add a device*, hold **1** and **2** on the remote (or press the red SYNC button in the battery compartment) and choose to connect without a code. Windows shows it as an input device. The remote's light stays on while it is connected.
- Mayflash DolphinBar: set it to **mode 4** (the bar's MODE button; LED 4) and sync the remote with the bar's SYNC button.
- You need a sensor bar for the pointer (the DolphinBar has one built in; otherwise the Wii sensor bar, centred above or below the screen).
- Only one program can hold the remote. Close Dolphin, Steam Input or any other tool that uses it.

**In the game.** **Controllers** page, the **Wii Remote** button: the connected remote, a switch, pointer smoothing, how strong a swing must be, the Nunchuk stick's dead zone and every button. The on-screen prompts show the remote's buttons when it was the last device you used.

**Layout by default.** Point to aim; **B** (the trigger) fires, **A** interacts, **1** reloads, **2** throws a grenade, **+** and **-** (or the D-pad left and right) change weapon, **Home** pauses; with a Nunchuk the stick moves the camera, **Z** is the knife and **C** reloads. Hold **A** and swing the remote for the knife, shake the remote for the shake prompts. In the game's menus **A** confirms and **B** goes back.

**Rumble:** the game's vibration runs the remote's motor while you play with the remote (the Vibration setting at 0% turns it off; the motor has no strength).

**Not supported:** the Motion Plus gyro, the speaker, a second remote, the Classic Controller.

The Wii Remote code was written from the Wii Remote's published protocol and tested with a simulated remote only, not with real hardware. The signs of the swing directions and the pointer range may need a small correction: please report what you see.

## If something does not work

**Light gun**
- The crosshair drifts or jumps like a trackball: **Pointing device** is still on **Mouse**. Switch it to **Light gun (absolute pointer)**.
- The crosshair does not match where the gun points: calibrate in the gun's own program, and use windowed or borderless mode, not exclusive fullscreen. The game follows the Windows cursor, so if the cursor is in the right place, the crosshair is too.
- The crosshair shakes: raise **Aim smoothing** a little at a time.
- A shot in the corner does nothing or fires: check that **Reload by shooting at the screen edge** is on and make the zone bigger. The mode works only while playing, not in menus.
- The cursor is stuck in the window: that is the light gun mode. Switch back to **Mouse** to get the normal cursor, or press **Alt** in windowed mode.

**Wii Remote**
- The launcher says the remote is not connected: check that Windows lists it as an input device (Settings, Bluetooth and devices) and that its light is on. Press any button to wake it. The game looks for the remote again every couple of seconds, so it can be connected while the game runs.
- "The Wii Remote cannot be used": another program holds the remote (Dolphin, Steam Input, a DolphinBar helper). Close it. Some Bluetooth adapters and drivers do not talk to the remote at all; a DolphinBar in mode 4 works on any PC.
- Buttons work but there is no pointer: the camera needs to see the sensor bar. Put it centred above or below the screen, switch it on, point from 1 to 4 metres, and keep other bright lights and candles out of the remote's view.
- The pointer shakes: raise the remote's **smoothing** in its window. Swings fire too easily or never: change the swing strength.
- The launcher reads the remote only on the **Controllers** page and only while the game is not running. When you start the game, the launcher lets the remote go.

## Settings in `config.json`

The launcher and the in-game menu write these for you; they are listed for those who edit the file by hand.

| Key | Values |
|---|---|
| `pointer` | `"relative"` (mouse, default) or `"absolute"` (light gun); command line `--pointer relative|absolute` |
| `pointer_smoothing` | 0-90 (percent), 0 by default |
| `reload_zone` | `"off"` (default), `"corner"` or `"edge"` |
| `reload_zone_size` | 1-20 (percent of the window), 5 by default |
| `lightgun` | object, the RS3 Reaper: `reload` (`"magazine"` or `"button"`), `offscreen` (one per player: `"off"`, `"shoot"` or `"aim"`), `edge` (`"any"` or `"bottom"`), `edge_size` (1-20), `recoil` (`true` or `false`) |
| `wiimote` | object: `enabled`, `smoothing`, `swing_threshold`, `stick_dead_zone` and `bindings` |
