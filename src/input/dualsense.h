/**
 * dualsense -- HD haptics on a DualSense: the title's rumble on its coils.
 *
 * The SDL backend (xinput_device.c) owns each one's life, on the window's
 * thread: started when a PS5 pad is opened with input.haptics on (or the
 * setting is turned on), stopped when the pad goes, the setting is turned
 * off or the run ends. In between, set_state hands the host motor levels
 * here instead of to SDL's rumble, and SDL's rumble stays at zero for that
 * pad: any rumble there makes SDL tell the pad to put its coils back on its
 * own imitation of two motors ("disable audio haptics").
 *
 * The waveform is haptics_synth.h's, from the levels input_core.c works out
 * (the rumble curve, the strength, the release), and with it, while
 * input.haptics_sound is above 0, the game's own sound as the coils play it
 * (haptics_sound.h, from haptic_feed.h: the engine, the tyres, the boost,
 * impacts, as the title's port weighted the mixer's buses), at that
 * strength, silent while rumble is muted. The two are summed and soft
 * clipped as one. How it reaches the coils depends on the link:
 *
 *   Bluetooth  report 0x32 (dualsense_report.h), 32 frames at 3 kHz, every
 *              32/3000 s from a thread of its own, on a second HID handle
 *              to the same device (SDL_hid_open_path on the path SDL gives
 *              for the pad; SDL keeps its own handle and its own reports).
 *              Only while there is something to play: after DS5_IDLE_MS of
 *              silence the stream stops and the radio is left alone (how
 *              the pad ends a stream that stops is not documented: it is
 *              always silent by then). The pad has to be in its enhanced
 *              reports, which SDL2 turns on over Bluetooth only with
 *              SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE (xinput_device.c sets it).
 *   USB        the pad is a sound card of four channels too, the third and
 *              fourth its coils: an SDL audio device opened on that card
 *              plays them at 48 kHz, the first two (its speaker) silent. Only
 *              with exactly one such card (which card is which pad is not
 *              known otherwise) and the card at four channels: with two, the
 *              system would fold the coils into the speaker (Windows: the
 *              controller's speakers set to Quadraphonic).
 *
 * Only a pad SDL drives itself (its HIDAPI driver) is taken: another driver
 * (Linux's evdev without hidraw access, Apple's GameController framework)
 * gives no device to write to, and the pad rumbles as before.
 */
#ifndef XBOX_DUALSENSE_H
#define XBOX_DUALSENSE_H

#include <SDL.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xbox_ds5 xbox_ds5;

/* Silence this long and the Bluetooth stream stops (dsz: 400 ms); the
 * silent reports sent meanwhile leave the pad's own buffer silent. */
#define DS5_IDLE_MS        300
/* At the end (the pad going, the setting turned off, the run's end) a level
 * that plays falls for at most this many reports (128 ms) before the stream
 * stops: from full, its 8-bit samples are all zero after about 110 ms. */
#define DS5_END_REPORTS    12
/* Writes failing in a row before the stream gives up (the pad is going). */
#define DS5_WRITE_FAILS    25
/* USB: the sound card's rate and the audio callback's frames. */
#define DS5_USB_RATE       48000
#define DS5_USB_FRAMES     256
/* The game's sound: under this (half an 8-bit step) a block is silent; the
 * Bluetooth stream looks at the feed this often while nothing plays and the
 * game makes no sound. */
#define DS5_SOUND_QUIET    (1.0 / 254.0)
#define DS5_LISTEN_MS      20

/* HD haptics on an open controller: NULL when this pad cannot have them, with
 * the reason in why (for the log). Window thread. */
xbox_ds5 *xbox_Ds5Open(SDL_GameController *c, char *why, size_t n);

/* The host motor levels from now on (0..65535 each: the title's left, heavy
 * motor and its right, light one, after the rumble curve). A level not given
 * again for XBOX_RUMBLE_EFFECT_MS falls silent, as SDL's rumble does. Any
 * thread; never blocks. */
void xbox_Ds5Levels(xbox_ds5 *h, unsigned heavy, unsigned light);

/* Silence, then the end: the stream stops, the handle or the sound card is let
 * go, h is freed. Waits for the stream's last reports (tens of ms). Any thread
 * but the stream's own; NULL does nothing. */
void xbox_Ds5Close(xbox_ds5 *h);

/* "Bluetooth" or "USB", for the log. */
const char *xbox_Ds5Link(const xbox_ds5 *h);

/* Tests (tests/input_haptics_stream): a Bluetooth stream with no pad, whose
 * reports go to write(ctx, report, size) instead of a device (a result < 0 is
 * a failed write). The rest is the stream as a pad gets it. */
xbox_ds5 *xbox_Ds5OpenTest(int (*write)(void *ctx, const unsigned char *r, size_t n), void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_DUALSENSE_H */
