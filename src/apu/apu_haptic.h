/*
 * apu_haptic.h -- the title's sound into the haptic feed (platform/haptic_feed.h).
 *
 * A title's port says, once, how much of each mixer bus (apu_bus.h) a pad's
 * haptics play and what the bus is to them (apu_haptic_set_buses): the
 * player's engine as "body" (its low end is felt as it is), a tyre's squeal
 * as "texture" (its loudness becomes a rough buzz), the boost as a role the
 * triggers follow. Music, speech and the menus stay out by having nothing.
 *
 * The APU frame thread (apu_vp.c) asks apu_haptic_frame_begin each frame:
 * while no pad wants the feed it answers 0 and nothing else runs. While one
 * does, every voice it mixes is also given here with its bus (the mixer's
 * classifier, apu_bus_voice_bus: it runs for this even with the mixer off,
 * and the sound is mixed as before), and its samples go into the frame's
 * feed with the title's own gains: what is heard is what is felt, left and
 * right as the title panned it (by the speaker each of its sends lands on).
 */
#ifndef APU_HAPTIC_H
#define APU_HAPTIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct apu_haptic_bus {
    float body;                         /* 0..: the sound itself */
    float texture;                      /* 0..: its loudness, as a buzz */
    int   role;                         /* HAPTIC_ROLE_* (haptic_feed.h) */
} apu_haptic_bus;

/* The title's port, before the sound starts: one entry per bus, in the
 * bus order of apu_bus_set_names; buses past n have nothing. */
void apu_haptic_set_buses(const apu_haptic_bus *buses, int n);

/* ── the frame thread (apu_vp.c) ── */
/* 1 when this frame feeds the pads; spk_map: the speaker of each mixbin
 * (FL FR C LFE SL SR, -1 none: mcpx_apu_speaker_map_get). */
int  apu_haptic_frame_begin(const int8_t spk_map[32]);
/* One voice, as the VP mixes it: g[b] its gain into bin[b]. */
void apu_haptic_voice(int bus, const float (*samples)[2], unsigned channels,
                      const int bin[8], const float g[8]);
/* The frame into the feed. */
void apu_haptic_frame_end(void);

/* A voice's left and right gains from its sends (pure; tests): each send's
 * gain to the side of its speaker, the centre and LFE to both halves. */
void apu_haptic_sides(const int8_t spk_map[32], const int bin[8], const float g[8],
                      float gl[8], float gr[8]);

#ifdef __cplusplus
}
#endif

#endif /* APU_HAPTIC_H */
