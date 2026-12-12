/**
 * haptics_sound -- the game's sound (haptic_feed.h) as the coils play it.
 *
 * Pure arithmetic: dualsense.c reads the feed and gives it here, block by
 * block, at the feed's rate (48 kHz), and takes the coils' samples at its
 * own rate (3 kHz over Bluetooth: decim 16; 48 kHz on USB: decim 1).
 *
 *   body     the sound itself, low-passed (fourth order, SOUND_BODY_HZ): what
 *            a hand feels of an engine is its firing, of a crash its thud,
 *            and nothing above a few hundred Hz moves the coils anyway (it
 *            would only be heard, from the pad). The low-pass is also what
 *            keeps the decimation clean.
 *   texture  the sound's loudness above SOUND_TEXTURE_HP_HZ (a tyre's
 *            squeal, the wind of the boost), followed (5 ms up, 70 ms down)
 *            and played as a rough low buzz: noise low-passed at
 *            SOUND_NOISE_HZ, at that loudness. A squeal is too high to feel;
 *            its loudness is not.
 *
 * Left and right stay apart (the title's panning). The gains are where a
 * race's sound, as the title mixes it, gives the coils a clear but not
 * constant shake; gain scales both (the setting's strength).
 */
#ifndef XBOX_HAPTICS_SOUND_H
#define XBOX_HAPTICS_SOUND_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SOUND_BODY_HZ        220.0
#define SOUND_TEXTURE_HP_HZ  350.0
#define SOUND_NOISE_HZ       140.0
#define SOUND_ENV_ATTACK_MS  5.0
#define SOUND_ENV_RELEASE_MS 70.0
#define SOUND_BODY_GAIN      2.0
#define SOUND_TEXTURE_GAIN   3.0

typedef struct { double b0, b1, b2, a1, a2, z1, z2; } hs_biquad;

typedef struct xbox_haptics_sound {
    double rate;                        /* the feed's, frames a second */
    int    decim;                       /* feed frames to one coil frame */
    int    phase;                       /* feed frames into the current one */
    hs_biquad body[2][2];               /* [stage][side] */
    hs_biquad tex_hp[2];                /* [side] */
    hs_biquad noise_lp[2];              /* [side], at the coils' rate */
    double env[2], env_att, env_rel;
    double noise_norm;
    uint32_t seed;
    /* What passed since the last xbox_HapticsSoundStats (diagnostics). */
    double st_body_sq, st_env_max, st_out_max;
    long   st_n;
} xbox_haptics_sound;

/* rate: the feed's (HAPTIC_FEED_RATE); decim: feed frames per coil frame. */
void xbox_HapticsSoundInit(xbox_haptics_sound *s, double rate, int decim);

/* n feed frames (4 channels: body L R, texture L R; n a multiple of decim)
 * into n / decim coil frames, left and right interleaved, ADDED to out at
 * gain. */
void xbox_HapticsSoundProcess(xbox_haptics_sound *s, const float (*in)[4], int n,
                              float *out, double gain);

/* What passed since the last call: the body's RMS and the texture's
 * loudest (both before the gains, dBFS; -200 silence), the loudest coil
 * sample it added (after them); then starts over. */
void xbox_HapticsSoundStats(xbox_haptics_sound *s, double *body_db, double *texture_db,
                            double *out_peak);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_HAPTICS_SOUND_H */
