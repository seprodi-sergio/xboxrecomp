/**
 * haptics_synth -- a title's two rumble motors as two voice-coil waveforms.
 *
 * Pure arithmetic, no platform and no clock but the samples it is asked
 * for: dualsense.c owns the device, the thread and the sample rate,
 * tests/input_haptics checks the numbers.
 *
 * The Duke's motors are eccentric masses, the left one heavy and slow, the
 * right one light and quick, each spinning faster the more it is given. The
 * DualSense has no mass to spin: its two voice coils (one in each grip) move
 * as the signal says, at any frequency the signal has. Each motor is played
 * here as an oscillator whose frequency rises with its level, the way the
 * motor spins up, and whose amplitude is the level:
 *
 *   heavy (left motor)  heavy_lo..heavy_hi Hz, heavy_amp at full, on the left
 *                       coil, and `cross` of it on the right one
 *   light (right motor) light_lo..light_hi Hz, light_amp at full, on the right
 *                       coil, and `cross` of it on the left one
 *   punch               a sudden rise of either motor adds a short thump to
 *                       both coils (a crash): a motor could not spin up that
 *                       fast, a coil can
 *   gain, soft clip     the output's full scale; everything at once stays
 *                       inside it
 *
 * The defaults follow the one rumble-to-coil mapping that has been tuned on
 * a DualSense in the open (dsz, MIT: its haptics/synth.rs): the heavy motor
 * a low sine on the left, 34-50 Hz, the light one a quieter, higher sine on
 * the right, 85-110 Hz, where the coils answer most (their resonance is in
 * the tens of Hz to a hundred or so), hence its lower amplitude. Added here:
 * a little of each on the other coil, the thump, and a second harmonic.
 *
 * The levels are the host motor levels input_core.c works out (the rumble
 * curve, rumble_curve.h: peak, gate, strength, release), 0..1; the strength
 * already lifts a weak rumble. They come in steps, at the title's pace; here
 * they are followed sample by sample (5 ms up, 20 ms down), so a step is no
 * click. Each oscillator keeps its phase through any change of frequency,
 * for the same reason.
 */
#ifndef XBOX_HAPTICS_SYNTH_H
#define XBOX_HAPTICS_SYNTH_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xbox_haptics_params {
    double heavy_lo, heavy_hi;  /* Hz, the heavy motor faint and at full */
    double light_lo, light_hi;  /* Hz, the light motor faint and at full */
    double heavy_amp, light_amp;/* 0..1: each motor at full, on its own coil */
    double cross;               /* 0..1: each motor on the other coil */
    double punch;               /* 0..1: the thump of a sudden rise */
    double gain;                /* 0..1: the output's full scale */
} xbox_haptics_params;

/* Starting points, to be tuned on a pad in the hand:
 * RECOMP_INPUT_HAPTICS_TUNE (xbox_HapticsParseTune). */
#define XBOX_HAPTICS_PARAMS_DEFAULT \
    { 34.0, 50.0, 85.0, 110.0, 0.8, 0.36, 0.3, 0.5, 1.0 }

/* The second harmonic each oscillator carries, of its fundamental: the
 * heavy motor's 34-50 Hz is under where the coils answer best, and its
 * harmonic is in it. The zero crossings stay two a cycle (sin x (1 + 2 H2
 * cos x) is zero only where sin x is, for H2 < 0.5). */
#define XBOX_HAPTICS_H2           0.2
/* A rise of a motor's level by this much over what is playing is sudden. */
#define XBOX_HAPTICS_PUNCH_RISE   0.3
/* The thump: a sine starting at zero, decaying with this time constant. */
#define XBOX_HAPTICS_THUMP_HZ     45.0
#define XBOX_HAPTICS_THUMP_MS     25.0
/* No second thump this soon after one. */
#define XBOX_HAPTICS_THUMP_GAP_MS 150.0
/* How fast a level is followed: up, and down (input_core.c has already let
 * a fall go over its 90 ms; this only smooths its steps). */
#define XBOX_HAPTICS_ATTACK_MS    5.0
#define XBOX_HAPTICS_RELEASE_MS   20.0
/* The soft clip's knee: linear up to here, then bent to 1. */
#define XBOX_HAPTICS_KNEE         0.75
/* Under this everything is silence (xbox_HapticsIdle). */
#define XBOX_HAPTICS_FLOOR        1e-4

typedef struct xbox_haptics_synth {
    double rate;                /* samples a second */
    xbox_haptics_params p;
    double target[2];           /* heavy, light: as last set, 0..1 */
    double level[2];            /* followed, sample by sample */
    double phase[2];            /* 0..1 */
    double thump, thump_phase;  /* the thump's envelope and phase */
    double att, rel, decay;     /* per-sample coefficients */
    long   gap;                 /* samples before another thump may start */
} xbox_haptics_synth;

/* A synth at rest for `rate` samples a second. NULL params: the defaults. */
void xbox_HapticsInit(xbox_haptics_synth *s, double rate, const xbox_haptics_params *p);

/* The motors' levels from now on, 0..1 each: heavy is the title's left motor,
 * light its right one. Values outside 0..1 are clamped. */
void xbox_HapticsSetLevels(xbox_haptics_synth *s, double heavy, double light);

/* `frames` samples of the two coils, interleaved left, right, each in
 * -gain..gain. */
void xbox_HapticsRender(xbox_haptics_synth *s, float *out, int frames);
/* The same before the soft clip (gain times the sum): for a caller that adds
 * more and clips the whole (dualsense.c, with the game's sound). */
void xbox_HapticsRenderRaw(xbox_haptics_synth *s, float *out, int frames);

/* 1 when the output is silence and stays so until a level is set: both
 * levels 0, nothing left of a fall or of a thump. */
int xbox_HapticsIdle(const xbox_haptics_synth *s);

/* The soft clip the synth ends with (linear to XBOX_HAPTICS_KNEE, then bent
 * towards 1 with the same slope at the knee): for a mix of it and more. */
double xbox_HapticsSoftClip(double x);

/* RECOMP_INPUT_HAPTICS_TUNE: entries "key=value" separated by ';' or ' ',
 * over *p: heavy=LO:HI and light=LO:HI (Hz, 10..1000, LO <= HI; one value
 * for both is a frequency that does not move), heavy_amp=, light_amp=,
 * cross=, punch=, gain= (0..1). An entry that does not read is skipped and
 * counted. Returns the number skipped (0: all read). NULL or "" changes
 * nothing. */
int xbox_HapticsParseTune(xbox_haptics_params *p, const char *text);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_HAPTICS_SYNTH_H */
