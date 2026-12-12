/**
 * ds5_triggers -- a DualSense's adaptive triggers, from what the game sounds like.
 *
 * Pure: xinput_device.c asks this, on the window's thread at most every
 * DS5_TRIG_PERIOD_MS, what the triggers should do now and sends it when it
 * changed (SDL_GameControllerSendEffect: the payload is SDL2's
 * DS5EffectsState_t, its two trigger blocks and the bits that say they
 * changed); tests/input_haptics checks the plan and the bytes.
 *
 * A trigger takes one effect at a time; three of its modes, as SDL's own
 * test program drives them (SDL2 test/testgamecontroller.c, zlib):
 *
 *   05                 off: the trigger moves freely
 *   01 start force     resistance from start (0..255 of the travel) on
 *   06 hz amp start    a vibration of hz, amplitude amp (0..255), from start on
 *
 * The title says nothing of the throttle or the brakes, but its sound does
 * (haptic_feed.h, roles): the player's engine as loud as it has been this
 * race is "flat out", the boost and the tyres skidding have their sounds,
 * an impact its own.
 *
 *   R2 (throttle)  resistance growing with the engine: light off the line,
 *                  stiff flat out; a buzz while the boost sounds
 *   L2 (brake)     firmer, growing with the engine too (a fast car brakes
 *                  harder); a judder while it is pressed and the tyres skid
 *   both           a knock on a hard impact
 *
 * A buzz or a judder starts at its role's _ON level and ends under its _OFF
 * one (the plan before is given): a level that hovers does not flip the
 * trigger between two effects.
 *
 * Nothing (both off) while the engine is silent (the menus, a pause, a
 * replay with the sound down) or rumble is muted (the overlay, the window in
 * the background). strength (the setting, 0..2) scales forces and
 * amplitudes; values are stepped by DS5_TRIG_STEP so a plan only changes
 * when the feel would.
 */
#ifndef XBOX_DS5_TRIGGERS_H
#define XBOX_DS5_TRIGGERS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DS5_TRIG_PAYLOAD     47         /* sizeof DS5EffectsState_t */
#define DS5_TRIG_RIGHT_AT    10         /* its rgucRightTriggerEffect */
#define DS5_TRIG_LEFT_AT     21         /* its rgucLeftTriggerEffect */
#define DS5_TRIG_ENABLE      (0x04 | 0x08)  /* ucEnableBits1: right, left trigger */

#define DS5_TRIG_PERIOD_MS   50
#define DS5_TRIG_STEP        16
#define DS5_TRIG_ENGINE_ON_DB (-50.0)   /* the engine heard at all: driving */
#define DS5_TRIG_R2_BASE     30         /* force: idle */
#define DS5_TRIG_R2_SPAN     110        /* more, flat out */
#define DS5_TRIG_L2_BASE     80
#define DS5_TRIG_L2_SPAN     80
#define DS5_TRIG_BOOST_ON    0.35       /* role level: the boost is on */
#define DS5_TRIG_BOOST_OFF   0.25
#define DS5_TRIG_BOOST_HZ    40
#define DS5_TRIG_SKID_ON     0.45
#define DS5_TRIG_SKID_OFF    0.30
#define DS5_TRIG_SKID_HZ     25
#define DS5_TRIG_BRAKE_ON    0.25       /* L2 pressed this far: braking */
#define DS5_TRIG_IMPACT_ON   0.6
#define DS5_TRIG_IMPACT_OFF  0.45
#define DS5_TRIG_IMPACT_HZ   12

typedef struct xbox_ds5_trigger_in {
    float  engine, boost, skid, impact;     /* role levels, 0..1 (haptic_feed_roles) */
    float  engine_db;                       /* the engine's loudness, dBFS */
    float  brake;                           /* L2 as pressed now, 0..1 */
    int    muted;                           /* xbox_InputRumbleMuted */
    double strength;                        /* the setting, 0..2 */
} xbox_ds5_trigger_in;

typedef struct xbox_ds5_triggers {
    uint8_t right[11], left[11];
} xbox_ds5_triggers;

/* Both triggers free. */
void xbox_Ds5TriggersOff(xbox_ds5_triggers *t);
/* What they should do for in; prev: the plan before (NULL: none). */
void xbox_Ds5TriggersPlan(const xbox_ds5_trigger_in *in, const xbox_ds5_triggers *prev,
                          xbox_ds5_triggers *t);
/* SDL's effect payload for t: zero but the enable bits and the two blocks
 * (so the lights, the rumble and the rest stay as SDL has them). */
void xbox_Ds5TriggersPayload(const xbox_ds5_triggers *t, uint8_t payload[DS5_TRIG_PAYLOAD]);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_DS5_TRIGGERS_H */
