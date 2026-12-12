/*
 * haptic_feed.h -- the game's own sound, as a pad's haptics hear it.
 *
 * A pad with haptics that can play a waveform (the DualSense: src/input/
 * dualsense.h) can play more than the title's rumble: the engine, the tyres,
 * the boost, an impact, from the sound the title already makes. The APU's
 * frame thread (src/apu/apu_haptic.c) sums the voices of the buses a title's
 * port weighted (apu_haptic_set_buses) into this feed, 48 kHz, and the pads
 * read it (each at its own pace: the feed is broadcast, not consumed).
 *
 * Four channels a frame: "body" left and right, the sound itself (what is
 * felt of it is its low end: the engine's firing, a thud), and "texture"
 * left and right, sound whose loudness is what is felt (a tyre's squeal, the
 * wind of the boost), which the pad turns into a rough buzz of that
 * loudness (haptics_sound.h). Left and right follow the title's own panning.
 *
 * Nothing is summed while no pad wants the feed: the APU looks at
 * haptic_feed_wanted() once a frame. One writer (the APU frame thread), any
 * number of readers, no lock: the writer publishes its position after the
 * frames, a reader that falls behind the ring (or starts) is put back to a
 * short way behind the writer.
 */
#ifndef XBOX_HAPTIC_FEED_H
#define XBOX_HAPTIC_FEED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HAPTIC_FEED_RATE     48000
#define HAPTIC_FEED_CH       4          /* body L, body R, texture L, texture R */
#define HAPTIC_FEED_FRAMES   8192       /* the ring: 170 ms */
/* Where a reader (re)starts: this far behind the writer. 25 ms: two of the
 * APU's audio blocks, so a reader at the wall clock's pace finds frames. */
#define HAPTIC_FEED_LATENCY  1200

/* A reader asks for the feed (+1) or no longer (-1). Any thread. */
void haptic_feed_want(int delta);
/* Someone wants it: the writer sums nothing otherwise. Any thread. */
int  haptic_feed_wanted(void);

/* The writer (one thread): n frames of HAPTIC_FEED_CH channels. */
void haptic_feed_write(const float (*frames)[HAPTIC_FEED_CH], int n);
/* Frames written so far (for a reader to see the feed move). */
uint64_t haptic_feed_position(void);

typedef struct haptic_feed_reader {
    uint64_t pos;                       /* the next frame to read */
    int primed;                         /* 0: start where the writer is */
    uint32_t under, resync;             /* frames short; restarts */
} haptic_feed_reader;

/* n frames into out, from where r is. When the writer has not written n yet
 * (it is late, or stopped), the block is zeros and nothing is taken: the
 * pad plays silence once and finds a cushion again (r->under counts such
 * frames). A reader too far behind (or a first read) starts again
 * HAPTIC_FEED_LATENCY behind the writer (r->resync counts the restarts).
 * Returns n, or 0 for a silent block. */
int  haptic_feed_read(haptic_feed_reader *r, float (*out)[HAPTIC_FEED_CH], int n);

/* The writer's state back to silence (tests; a title that stops its sound). */
void haptic_feed_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_HAPTIC_FEED_H */
