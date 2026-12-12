# xbox_input — Xbox Gamepad to XInput

Maps the Xbox controller API to Windows XInput. The original Xbox used `XInputGetState` with a slightly different structure layout than the XInput API on Windows. This layer translates between them.

## Files

| File | Purpose |
|------|---------|
| `xinput_xbox.h` | Public header: types, button constants, function prototypes |
| `input_map.h`, `input_map.c` | The host → Xbox mapping table, the pure map and deadzone helpers |
| `pad_glyphs.h`, `pad_glyphs.c` | Which button prompts go with the pad in use (`input.glyphs`): a pad's family from SDL's type and its USB ids, the glyph set from the setting, the family and the face layout. Pure, plus the state a title listens to |
| `rumble_curve.h`, `rumble_curve.c` | A title's motor speed to a host motor's level: peak, gate, strength, release. Pure |
| `haptics_synth.h`, `haptics_synth.c` | The two motor levels as two voice-coil waveforms, for a DualSense's HD haptics. Pure |
| `haptics_sound.h`, `haptics_sound.c` | The game's own sound (`src/platform/haptic_feed.h`) as the coils play it: body and texture. Pure |
| `ds5_triggers.h`, `ds5_triggers.c` | A DualSense's adaptive triggers from what the game sounds like: the plan and SDL's effect payload. Pure |
| `dualsense_report.h`, `dualsense_report.c` | The DualSense's Bluetooth haptics report (0x32): layout, samples, CRC. Pure |
| `dualsense.h`, `dualsense.c` | A DualSense's HD haptics: the report stream over Bluetooth, its sound card over USB (SDL hosts) |
| `input_core.c` | The public API: connection cache, probe backoff, keyboard merge, shutdown |
| `input_backend.h` | The seam between `input_core.c` and a host backend (tests swap it) |
| `xinput_device.c` | Host backends: XInput (Windows, Proton) and SDL2 GameController |
| `keyboard.c` | The key table and the one key map, every host |
| `keyboard_sdl.c` | The SDL window's key and focus events into that table (POSIX) |
| `touch_pad.h`, `touch_pad.c` | The on-screen controls (Android): two layouts, fingers, auto-hide, port 0's touch state. Pure |
| `touch_pad_sdl.c` | The SDL window's fingers into them, and the controller and key events that hide them |

## Quick Start

```c
#include "xinput_xbox.h"

// Initialize input system
xbox_InputInit();

// Poll controller state (port 0-3)
XBOX_INPUT_STATE state;
if (xbox_InputGetState(0, &state) == 0) {
    // Digital buttons
    if (state.Gamepad.wButtons & XBOX_GAMEPAD_START)
        pause_game();

    // Analog buttons (0-255 pressure)
    uint8_t trigger_r = state.Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER];
    if (trigger_r > XBOX_ANALOG_BUTTON_THRESHOLD)
        accelerate(trigger_r / 255.0f);

    // Stick axes (-32768 to +32767)
    float steer = state.Gamepad.sThumbLX / 32768.0f;
}

// Vibration feedback
XBOX_VIBRATION vib = { .wLeftMotorSpeed = 32000, .wRightMotorSpeed = 16000 };
xbox_InputSetState(0, &vib);
```

## API

```c
// Initialize (idempotent; the other calls do it lazily)
void xbox_InputInit(void);

// Stop every motor (also run at exit)
void xbox_InputShutdown(void);

// Poll controller state (returns 0 on success, non-zero if disconnected)
DWORD xbox_InputGetState(DWORD dwPort, XBOX_INPUT_STATE *pState);

// Set vibration motors
DWORD xbox_InputSetState(DWORD dwPort, const XBOX_VIBRATION *pVibration);

// Check if controller is connected
BOOL xbox_InputIsConnected(DWORD dwPort);

// Query controller capabilities
DWORD xbox_InputGetCapabilities(DWORD dwPort, DWORD dwFlags, XBOX_INPUT_CAPABILITIES *pCaps);
```

## Types

```c
typedef struct {
    WORD  wButtons;                     // Digital button bitmask
    BYTE  bAnalogButtons[8];            // Analog button pressure (0-255)
    SHORT sThumbLX, sThumbLY;           // Left stick (-32768 to +32767)
    SHORT sThumbRX, sThumbRY;           // Right stick
} XBOX_GAMEPAD;

typedef struct {
    DWORD dwPacketNumber;               // Increments on state change
    XBOX_GAMEPAD Gamepad;
} XBOX_INPUT_STATE;

typedef struct {
    WORD wLeftMotorSpeed;               // 0-65535
    WORD wRightMotorSpeed;              // 0-65535
} XBOX_VIBRATION;
```

## Button Constants

### Digital Buttons (wButtons bitmask)

```c
XBOX_GAMEPAD_DPAD_UP         0x0001
XBOX_GAMEPAD_DPAD_DOWN       0x0002
XBOX_GAMEPAD_DPAD_LEFT       0x0004
XBOX_GAMEPAD_DPAD_RIGHT      0x0008
XBOX_GAMEPAD_START            0x0010
XBOX_GAMEPAD_BACK             0x0020
XBOX_GAMEPAD_LEFT_THUMB       0x0040    // Left stick click
XBOX_GAMEPAD_RIGHT_THUMB      0x0080    // Right stick click
```

### Analog Buttons (bAnalogButtons[] indices)

The original Xbox had pressure-sensitive face buttons (0-255):

```c
XBOX_BUTTON_A          0    // Also used for "boost" in racing games
XBOX_BUTTON_B          1
XBOX_BUTTON_X          2
XBOX_BUTTON_Y          3
XBOX_BUTTON_BLACK      4    // Right shoulder (RB) on a modern pad
XBOX_BUTTON_WHITE      5    // Left shoulder (LB) on a modern pad
XBOX_BUTTON_LTRIGGER   6    // Left trigger
XBOX_BUTTON_RTRIGGER   7    // Right trigger

XBOX_ANALOG_BUTTON_THRESHOLD  30   // Recommended press threshold
```

### Host controller → Xbox mapping

One table in `input_map.c` drives both backends (XInput on Windows and
Proton, SDL2 GameController elsewhere); `tests/input_map` checks every row
and fails if the table below and the code disagree. Regenerate it with
`INPUT_MAP_README_OUT=<file>` set when running the test.

- White is the left shoulder (LB) and Black the right shoulder (RB):
  Microsoft's own Xbox 360 convention, and xemu's default.
- Face buttons and shoulders are digital on a modern pad, so the guest sees
  255 or 0; the Duke's pressure sensitivity is not available. A title that
  thresholds at `XBOX_ANALOG_BUTTON_THRESHOLD` (30) sees no difference.
- Sticks pass at the host's full range with no deadzone (the title applies
  its own). `RECOMP_PAD_DEADZONE=N` (0..32767, default 0) adds a radial
  deadzone of N, rescaled so full deflection still reads full, for pads
  that drift.
- SDL's stick Y points down and is inverted as `-1 - v`, so -32768 and
  32767 swap exactly (an SDL stick at rest reads -1 on Y).

<!-- input_map:begin (generated from src/input/input_map.c; tests/input_map checks it) -->
| Host control | Guest field | Guest value | XInput | SDL2 |
|---|---|---|---|---|
| A | `bAnalogButtons[A]` | 255 held, 0 released | `A` | `A` |
| B | `bAnalogButtons[B]` | 255 held, 0 released | `B` | `B` |
| X | `bAnalogButtons[X]` | 255 held, 0 released | `X` | `X` |
| Y | `bAnalogButtons[Y]` | 255 held, 0 released | `Y` | `Y` |
| Left shoulder (LB) | `bAnalogButtons[WHITE]` | 255 held, 0 released | `LEFT_SHOULDER` | `LEFTSHOULDER` |
| Right shoulder (RB) | `bAnalogButtons[BLACK]` | 255 held, 0 released | `RIGHT_SHOULDER` | `RIGHTSHOULDER` |
| Start / Menu | `wButtons START` | bit set while held | `START` | `START` |
| Back / View | `wButtons BACK` | bit set while held | `BACK` | `BACK` |
| Left stick click | `wButtons LEFT_THUMB` | bit set while held | `LEFT_THUMB` | `LEFTSTICK` |
| Right stick click | `wButtons RIGHT_THUMB` | bit set while held | `RIGHT_THUMB` | `RIGHTSTICK` |
| D-pad up | `wButtons DPAD_UP` | bit set while held | `DPAD_UP` | `DPAD_UP` |
| D-pad down | `wButtons DPAD_DOWN` | bit set while held | `DPAD_DOWN` | `DPAD_DOWN` |
| D-pad left | `wButtons DPAD_LEFT` | bit set while held | `DPAD_LEFT` | `DPAD_LEFT` |
| D-pad right | `wButtons DPAD_RIGHT` | bit set while held | `DPAD_RIGHT` | `DPAD_RIGHT` |
| Left trigger | `bAnalogButtons[LTRIGGER]` | 0..255 | `bLeftTrigger` | `TRIGGERLEFT` |
| Right trigger | `bAnalogButtons[RTRIGGER]` | 0..255 | `bRightTrigger` | `TRIGGERRIGHT` |
| Left stick X | `sThumbLX` | -32768..32767, right positive | `sThumbLX` | `LEFTX` |
| Left stick Y | `sThumbLY` | -32768..32767, up positive | `sThumbLY` | `LEFTY` as `-1 - v` |
| Right stick X | `sThumbRX` | -32768..32767, right positive | `sThumbRX` | `RIGHTX` |
| Right stick Y | `sThumbRY` | -32768..32767, up positive | `sThumbRY` | `RIGHTY` as `-1 - v` |
<!-- input_map:end -->

### Keyboard → Xbox mapping

The keyboard is a pad on port 0, on by default (`RECOMP_KEYBOARD=0` turns it
off; on Android it is off unless `RECOMP_KEYBOARD=1`, because a handheld's
own buttons can arrive as key events too), merged on top of a controller there: a real pad keeps working and the
keys only add (buttons OR, triggers the larger, a held key sets its stick
axis). The map is fixed; there is no remapping. One map in `keyboard.c`
serves every host: the Win32 windows (GDI and D3D11, under Proton too) record
Windows virtual-key codes, and the SDL window on macOS and Linux
turns SDL keycodes into the same codes (`keyboard_sdl.c`). `tests/input_keyboard`
checks every row and fails if the table below and the code disagree;
regenerate it with `INPUT_KEYBOARD_README_OUT=<file>` set when running the
test.

- The arrows are the d-pad (menus) and also steer, accelerate and brake like
  A D W S: one press of an arrow is the d-pad and the stick (or trigger)
  at once. F1 (and Cmd+, on a Mac) are the settings
  overlay's, not the pad's. While the overlay is open the title reads a
  neutral pad and no keys (`xbox_InputSetBlocked`), and after it closes the
  keys held stay neutral until they are let go.
- A key of the map going down makes the keyboard the device in use for the
  button prompts (`XBOX_PAD_FAMILY_KEYBOARD`, `pad_glyphs.h`); the next
  button of a pad takes the prompts back.
- Keys are read only while the game's window has the focus. Losing the
  focus (and on SDL, hiding or minimising the window) releases every key.
- Letters follow the keyboard layout (the key labelled W), not the physical
  position. Auto-repeat is ignored, and on macOS Cmd+key is left to the
  system (Cmd going down releases the held keys). Shift and Ctrl are either
  side's key. macOS keeps Ctrl+arrow for Mission Control, so Y with an arrow
  steer is better done with A and D there.
- Face buttons, shoulders and triggers read 255 held, 0 released; stick keys
  give full deflection, and opposite keys cancel.
- `RECOMP_KEY_TRACE=1` logs the first 40 key-downs as `[KEY] down vk=0x..`.

<!-- keyboard_map:begin (generated from src/input/keyboard.c; tests/input_keyboard checks it) -->
| Key | Guest control |
|---|---|
| Up arrow | D-pad up |
| Down arrow | D-pad down |
| Left arrow | D-pad left |
| Right arrow | D-pad right |
| Enter | START |
| Esc | BACK |
| Space | A |
| Backspace | B |
| Shift | X |
| Ctrl | Y |
| Q | White |
| E | Black |
| W or Up arrow | Right trigger |
| S or Down arrow | Left trigger |
| A or Left arrow | Left stick left |
| D or Right arrow | Left stick right |
<!-- keyboard_map:end -->

The table is the defaults. Twelve of the rows (every one but the four arrows)
can be rebound in the overlay's Controls page, two keys each, a key to one
button; see the rebinding section of `keyboard.h`. The bindings are saved as
text in settings.toml (`input.keys`) and can be given in `RECOMP_KEYBOARD_KEYS`.
The page has no key rows on a Steam Deck or under gamescope (BO-327: a pad's
place); the keys still work there, and the file or the variable changes them.

## The first controller's player

`input.first_pad` (settings.toml, the overlay's Controls page as
"First controller", `RECOMP_INPUT_FIRST_PAD=player1|player2`; not on Android).
`player1`, the default: a controller takes the lowest free port at its first
button press, so the first one is player 1 and the keyboard adds to it on
port 0. `player2`: port 0 is the keyboard's alone and controllers take ports
from 1 up, so a keyboard and a controller are two players (split screen).
The XInput backend reads host pad `port - 1` then. A change frees the ports
already taken; each controller takes one again at its next button press.

## A title's second control scheme

`input.control_scheme` (settings.toml, the overlay's Controls page as "Driving
controls", `RECOMP_INPUT_CONTROL_SCHEME=xbox|ps2`) is a choice the toolkit
only keeps: `xbox_InputControlScheme()` is 0 for the title's own layout and 1
for an alternative that the title's host code provides, and the overlay shows
the row once that code has called `xbox_InputOfferControlScheme(1)`. What the
alternative is, and when it holds, is the title's business, because only the
title knows when it is in a menu: it rewrites the pad state its game has just
read (Burnout 3: `src/game/controls.c` there, the PS2 version's driving
controls, only while driving). Two things here serve that code:

- `xbox_InputSources(port)`: whether the port's last state came from a
  controller (`XBOX_INPUT_SRC_PAD`) and whether a keyboard key was held in it
  (`XBOX_INPUT_SRC_KEYS`), so the keys can keep their documented buttons;
- `xbox_InputScriptedPads()`: the pads a pad script drives, so a script's
  `rt` means the same on every machine whatever the player's setting.

The Nintendo face layout (`input.face_layout`) is applied before this, as the
host pad is read.

## Connection state and rumble

`xbox_InputGetState` reads a connected port at every call. A port last seen
disconnected is not asked again until a second has passed since its last
probe (XInput's guidance); `xbox_InputIsConnected` answers from the same
cache and refreshes it under the same rule, so a pad plugged in later
appears within a second. Port N is XInput user index N, or the Nth SDL game
controller found at init. `xbox_InputSetState` reaches only connected ports;
`xbox_InputShutdown` (also registered with `atexit` by `xbox_InputInit`)
stops every motor.

### The rumble curve

A title's motor speeds were written for the Duke's and the S pad's
eccentric-mass motors. What a host motor is given is worked out in one place,
`input_core.c` with the arithmetic in `rumble_curve.c`, before any backend
sees it: an SDL pad, Windows XInput and an Android device's own vibrator all
get the same level.

```
u    = min(1, speed / peak)     peak: RECOMP_INPUT_RUMBLE_PEAK, the title's own
                                strongest speed (default 65535)
gate : 0 while speed < 800; once off, on again only from 1200 (per motor)
out  = u ^ (1 / strength)       strength: RECOMP_INPUT_RUMBLE_GAIN, the
                                overlay's "Rumble strength"; 1.0 the title's
                                speeds as the console played them, 0 off
time : a rise is immediate; a fall follows down exponentially, release
       about 90 ms (37 % of a step left after 90 ms), and ends in a zero
```

The strength is the exponent, never a multiplier before a clip: only the
peak is full, at any strength, so a strong rumble and a weak one stay apart.
Above 1 it lifts the low speeds (a pad whose motors barely answer them, a
phone's vibrator); the setting goes from 0 to 3 in steps of 0.25. The gate is
the console motors' start-up threshold: an idle hum of a hundredth of full
did not turn them. The release is their spin-down.

The release needs a clock: `xbox_InputRumbleTick(port)`, which
`xbox_InputGetState` calls and the emulated USB pad calls at every poll
(`src/usb/usb_gamepad.c`). The same tick gives a held rumble to the host
again every 150 ms (SDL's rumble runs for a set time) and writes a falling
level to the pad at most every 16 ms.

Nothing is sent, the refresh included, while the settings overlay is open
(`xbox_InputSetBlocked`) or the window is not in front
(`xbox_InputSetBackground`, from the window's focus events): a zero goes out
first, and what the title last asked for plays again after.

### Overlay hotkey (Back+Start)

With the overlay on (`xbox_InputSetComboGuard`), each pad's Back reaches the
title a moment late, so that Back+Start can open the settings without the
title seeing either button. This is SpeedBreaker's behaviour: a tap arrives
when you let go, a hold after a quarter of a second. Per port, on the pad's
buttons before the keyboard is merged (the keyboard is not touched); several
pads are independent. In `xbox_InputGetState`:

| Pad | The title sees |
|---|---|
| Back down | nothing of Back, and Start is hidden while it is down |
| Start comes with Back down | neither; nothing of the pair until both are let go |
| Back let go alone | Back pressed for `XBOX_INPUT_BACK_TAP_MS` (50 ms), at least `XBOX_INPUT_BACK_TAP_POLLS` (2) reads, then released |
| Back down `XBOX_INPUT_BACK_DELAY_MS` (250 ms), no Start | a held Back from then on; Start still hidden |
| Start first, Back after | Start at once (no grace: it would delay every pause); the overlay opens |

Where this changes the buttons without the pad having, the packet number
moves on too, since the title records edges by it. While the overlay is open
(or its port is latched) a Back press is swallowed whole. The same combo closes
the overlay; View+Menu on a Steam Deck arrive as Back+Start.

### A pad is never left shaking

What ends a run, and what stops the motors then:

| End | Stop |
|---|---|
| the window closed, Cmd+Q, the overlay's quit | the window's thread calls `xbox_InputShutdown` before SDL is taken down |
| `exit()`, a return from `main`, the title's own quit | `atexit` (POSIX); the exit hooks before `ExitProcess` (Windows, `recomp_exit_hook.h`) |
| SIGTERM, SIGINT, SIGHUP | a handler wakes a thread that calls `xbox_InputShutdown`, waits up to 150 ms, and the signal then ends the process as before (only where the signal had its default action) |
| a crash | the host's crash handler calls `xbox_InputPanicStop` (signal-safe: the same thread does the work) |
| the pad poll hangs, the process alive | the host's rumble effect runs `XBOX_RUMBLE_EFFECT_MS` (250 ms) and is renewed every `XBOX_RUMBLE_REFRESH_MS` (100 ms) only by the poll: SDL ends it at its next update |
| SIGKILL, power | nothing here can run. SDL's rumble time is kept by SDL in this process, not by the pad: what the pad does with its last report is the pad's own, and not measured here |

`xbox_InputShutdown` sets every motor to zero, then the backend's `shutdown`
writes the stop out (rumble and trigger rumble at zero, 40 ms for SDL's
HIDAPI rumble queue, which a process that ends at once would take with it
unwritten) and closes every controller. A pad that played a rumble in the
last 600 ms gets SDL's updates for up to 150 ms first: SDL's Xbox One driver
(a Series pad over Bluetooth on macOS) writes one rumble packet per 50 ms and
keeps a newer one, the stop included, until its next update, and a pad closed
with the stop still held back plays its last level on its own (its packet
loops) until it is switched off. The first end that runs prints one line,
`[INPUT] rumble stopped on N pads (quit|atexit|exit hook|signal)`, in every
log. After it nothing reaches a pad
again: the title's threads run on until the process is gone, and the USB pad
would otherwise give its held speeds back 150 ms later, to a pad whose SDL
timer no longer runs. The overlay, the window out of focus, a pad unplugged
(SDL stops a pad it closes) each stop the motors as before; a pad plugged in
again gets the held level at the next refresh.

`RECOMP_TRACE=input_diag` prints each change handed to the host, with the
title's speeds beside it; it runs without a pad too (`(no pad)`).

On Android SDL2 cannot rumble a pad (2.32's joystick driver has no rumble):
the first pad's rumble goes to the device's own vibrator when that pad is the
device's built-in one (`android_vibration.c`, `RECOMP_ANDROID_VIBRATION`),
and an external pad does not rumble.

### A DualSense over Bluetooth, and SDL2

A DualSense on Bluetooth starts in its simple reports, and SDL2's PS5 driver
sends it nothing there, rumble included (`UpdateEffects` answers Unsupported
until the enhanced reports are on). SDL2 turns them on only with
`SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE`, whose default is the PS4 hint's, off,
or when another program has switched the pad already (Steam does). The SDL
backend sets the hint to 1 before any pad opens (`sdl_init`), so the Windows
build (real SDL2 2.32.10) gets the enhanced reports too, which HD haptics
need (below); sdl2-compat over SDL3, the macOS and Linux packages, has them
on by default (`SDL_HINT_JOYSTICK_ENHANCED_REPORTS`). That a DualSense on
Bluetooth also takes the ordinary rumble on Windows now follows from SDL's
code; it has not been confirmed on a pad yet. The switch lasts until the pad is
turned off: meanwhile a program reading it through DirectInput sees the
enhanced reports. `SDL_JOYSTICK_HIDAPI_PS5_RUMBLE=0` in the environment
leaves the pad as it was.

### HD haptics (DualSense)

`input.haptics` (settings.toml; the overlay's Controls page as "HD haptics
(DualSense)", not on Android; `RECOMP_INPUT_HAPTICS=1`), off by default. On,
a DualSense plays the title's rumble on its two voice coils as a waveform
instead of through the controller's own imitation of two motors. Other pads
rumble as before either way.

The levels are the rumble curve's, as every backend gets them (the strength
applies). `haptics_synth.c` makes each motor an oscillator whose frequency
rises with its level, the way a motor spins up:

| | Coil | Frequency, faint to full | Amplitude at full |
|---|---|---|---|
| heavy (the title's left motor) | left, 0.3 of it on the right | 34 to 50 Hz, with its second harmonic | 0.8 |
| light (the title's right motor) | right, 0.3 of it on the left | 85 to 110 Hz, with its second harmonic | 0.36 |
| thump | both | 45 Hz, decaying in 25 ms | 0.5 of a sudden rise of either motor (0.3 or more over what plays), at most one per 150 ms |

A level is followed sample by sample (5 ms up, 20 ms down) and the phases
carry on through a change of frequency, so a step is no click; a soft clip
keeps everything at once inside full scale. The motors' mapping is dsz's
(MIT, tuned on a DualSense; its `haptics/synth.rs`): the heavy motor low on
the left, the light one higher and quieter on the right, where the coils
answer most. The cross feed, the thump and the harmonic are this port's.
`RECOMP_INPUT_HAPTICS_TUNE` moves every number of the first two rows for
tuning on a pad, as `key=value` entries separated by `;` or spaces:
`heavy=34:50;light=85:110;heavy_amp=0.8;light_amp=0.36;cross=0.3;punch=0.5;gain=1`
are the defaults (a frequency `heavy=40` does not move with the level).

How the samples reach the pad (`dualsense.c`) depends on its link, which SDL
tells by the pad's power level: wired from the moment it opens on USB, its
battery on Bluetooth (the GUID's bus field says USB for both in SDL2):

- Bluetooth: output report 0x32, 32 stereo frames of signed bytes at 3 kHz,
  so one every 32/3000 s (`dualsense_report.h` has the layout, as SAxense
  worked it out; written from that description, no code taken), from a
  thread of its own on a second HID handle to the device (`SDL_hid_open_path`
  on the path SDL gives for the pad; SDL keeps its own handle and its own
  reports, and no lightbar or LED byte rides in these). The reports go out on
  a grid from the first, so the rate holds whatever `SDL_Delay` rounds to; a
  report two periods late starts the grid again rather than catching up in a
  burst. Only while there is something to play: after `DS5_IDLE_MS` (300 ms)
  of silence the stream stops and the radio is left alone. 25 failed writes
  in a row end it for good (`[INPUT] ...: HD haptics stopped`). It needs the
  enhanced reports above.
- USB: the pad is a sound card of four channels as well, its coils on the
  third and fourth. An SDL audio device opened on it plays them at 48 kHz,
  the first two (the speaker) silent. Only with exactly one controller sound
  card, since which card is which pad is not known otherwise (a DualShock 4
  has the same name on Windows), and only with the card at four channels: at
  two the system would fold the coils into the speaker. On Windows that is
  the controller's speakers set to Quadraphonic in Sound settings; the card's
  volume there is the haptics' strength too.

SDL's rumble stays at zero for a pad with HD haptics: with any rumble there
SDL tells the pad to give its coils back to its imitation ("disable audio
haptics"), and any 0x32 report takes them from it, so the two would fight.
A pad SDL reads through another driver than HIDAPI (Linux evdev without
hidraw access, Apple's GameController framework) has no device to write
to and rumbles as before. The log says what each DualSense got:
`[INPUT] controller "..." ...: HD haptics over Bluetooth`, or `no HD haptics
(why); it rumbles as before`; `RECOMP_TRACE=input_diag` adds
`[HAPTICS] ...: stream on` and `stream off (N reports, N late)`.

The window's thread starts and stops them, as it opens and closes the pads:
at a pad's open with the setting on, and at a change of the setting
(`xbox_InputPadTick`, once a turn of its loop, by
`xbox_InputHapticsGeneration`). A pad unplugged ends its stream before SDL
closes it; `xbox_InputShutdown` ends every stream first, a level that plays
falling for at most `DS5_END_REPORTS` (128 ms). A level nobody gives again
for `XBOX_RUMBLE_EFFECT_MS` falls silent, as SDL's effect does; a process
that dies stops sending, and what the pad does then is its own (not
documented, and not measured here). Not tried on a Mac: no 0x32 sender is
known to run there.

Tried on 2026-12-12 on a Windows desktop (the Vulkan build, Burnout 3's PAL
disc) with a DualSense on Bluetooth, in races and the menus: the rumble plays
on the coils as above. Not tried yet: USB, Linux and the Steam Deck, a
DualSense Edge, two DualSense at once.

#### The game's sound

With HD haptics on, the coils also play what the game sounds like, at
`input.haptics_sound` (the overlay's "Game sounds on the haptics", under HD
haptics; `RECOMP_INPUT_HAPTICS_SOUND`, 0..2, 1 by default; 0 is the rumble
alone): the engine as it pulls, the tyres on the road and when they skid,
the boost, a crash. The title's rumble says little of those (Burnout 3's is
mostly crashes); its sound says all of them.

- The title's port weights the buses of the host mixer once
  (`apu_haptic_set_buses`, `src/apu/apu_haptic.h`): how much of a bus is
  "body" (the sound's low end as it is: the engine's firing, a crash's
  thud) and how much "texture" (its loudness as a rough buzz: a squeal, the
  boost's rush), and which bus is which role for the triggers below. A bus
  with nothing (music, speech, films, menus) is never felt.
- The APU's frame thread (`apu_vp.c`) gives each voice it mixes to
  `apu_haptic_voice` with its bus (the mixer's classifier, which runs for
  this with the mixer off too; the sound itself is mixed as before), only
  while a pad wants the feed: otherwise it is one branch a frame. Its samples
  go in with the title's own gains, left and right by the speaker each send
  lands on, into `haptic_feed` (`src/platform`): a 48 kHz ring of four
  channels (body and texture, left and right) that any number of pads read
  at their own pace, about 25 ms behind the writer. A writer that is late
  costs a reader one silent block, then it has a cushion again.
- The pad (`haptics_sound.c`): body low-passed at 220 Hz (fourth order: also
  what keeps the 3 kHz Bluetooth rate clean), texture high-passed at 350 Hz,
  followed (5 ms up, 70 ms down) and played as noise low-passed at 140 Hz at
  that loudness. Summed with the rumble's waveform and soft-clipped as one,
  at the setting's strength; silent while rumble is muted (the overlay, the
  window in the background).

A pad with the sound on keeps the feed wanted. Over Bluetooth its thread
reads the feed in step whenever the game makes any sound and sends reports
only while a block has something to play (the 300 ms idle stop as before);
over USB the sound card's callback does the same at 48 kHz.
`RECOMP_TRACE=input_diag` prints once a second the body's level, the
texture's, the loudest sample added, the roles' levels and the feed's
silent frames and restarts.

Tried on the same machine and pad on 2026-12-12: the stream ran through
races with the engine, the road and crashes in it (`input_diag`: the body
around -35 dBFS, the loudest sample added about 0.5), no silent frames.
Not tried: USB, 5.1 output (the sides come from the speaker each send lands
on), a title other than Burnout 3.

#### Adaptive triggers

`input.triggers` (the overlay's "Adaptive triggers (DualSense)", not on
Android; `RECOMP_INPUT_TRIGGERS`, 0..2, 0.5 by default, what felt right on a
pad; 0 is off) sets a DualSense's trigger effects from the same sound, at
that strength, through
`SDL_GameControllerSendEffect` (SDL 2.0.16 or later; SDL2's effect state:
`ds5_triggers.h` builds only its trigger blocks and their two enable bits),
independent of HD haptics:

Forces and amplitudes at 100% (the default, 50%, halves them):

| Trigger | Normally | And |
|---|---|---|
| R2 (accelerate) | resistance from the top, 30 at idle to 140 with the engine as loud as it has been this race | a 40 Hz buzz while the boost sounds |
| L2 (brake) | firmer: 80 to 160 | a 25 Hz judder while it is pressed (a quarter or more) and the tyres skid |
| both | | a 12 Hz knock on a hard impact |

The roles come from the feed: the APU measures each role's loudness as heard
(RMS over 50 ms) against the loudest it has been lately (falling over 20 s,
never under -36 dBFS), so "flat out" is this car's engine at full in this
race, whatever the mix. A buzz or a judder starts at its role's level 0.35
(boost) or 0.45 (skid) and ends under 0.25 or 0.30. The window's thread
plans at most every 50 ms and sends a plan only when it changed (forces in
steps of 16). Both triggers are let go while the engine is not heard (menus,
the pause), while rumble is muted, when the setting goes to 0, and at the
end of the run (SDL leaves a pad's triggers as they are when it closes it).

Tried on the same machine and pad on 2026-12-12: 50% is the strength that
felt right there, hence the default. Not tried: USB, a DualSense Edge.

`tests/input_haptics` checks the waveforms, the report (the CRCs against
zlib's), the game's sound on the coils and the triggers' plan and payload;
`tests/input_haptics_stream` the Bluetooth stream with its reports caught
(rate, layout, counters, the stop, a level nobody renews, the close, a pad
that takes nothing, the game's sound with no rumble); `tests/apu_haptic` the
APU's part and the feed (sides, gains, roles, a reader's start, gaps and
restarts).

## Touch controls (Android)

`touch_pad.c` draws nothing itself: the overlay asks it for the controls
(`xbox_InputTouchDrawList`) and draws them over the game while it is
closed. It answers port 0 like the keyboard (`XBOX_INPUT_SRC_TOUCH`):
merged on top of a pad, and the whole state when there is none, so a phone
has a player 1. The layout follows the title through a hook
(`xbox_InputTouchSetDrivingHook`): Burnout 3 gives a race layout (a floating
stick on the left half, GAS, BRAKE, BOOST, BREAKER, LOOK, VIEW) and a menu
layout (d-pad, A B X Y, LT RT); pause and the settings menu sit at the top, left of centre, in
both. Each finger keeps the control it went down on; a finger on a button
slides onto a neighbour (BOOST holds the accelerator too). The settings are
`input.touch_controls` (auto: hidden while a controller is used, back at the
next touch; always; off), `input.touch_opacity`, `input.touch_scale` and
`input.touch_auto_gas`, on the Controls page; only the Android table has them,
so on the other hosts touch stays off. The Android activity passes the
display cutout's safe insets in `RECOMP_TOUCH_INSETS`; the layout keeps out
of them. `tests/input_touch` covers the layouts, glide, the stick,
auto-hide, auto-gas and the merge.

## Ports

```c
#define XBOX_MAX_CONTROLLERS  4   // Ports 0-3
```

The Xbox supports 4 controllers. Each port can have a controller with optional memory units and other accessories. This layer only handles the gamepad; memory unit emulation is not needed for recompiled games.
