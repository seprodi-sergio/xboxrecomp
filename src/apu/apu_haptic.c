/*
 * apu_haptic.c -- see apu_haptic.h.
 */
#include "apu_haptic.h"
#include "apu_bus.h"            /* APU_BUS_MAX, APU_BUS_FRAME */
#include "haptic_feed.h"

#include <string.h>

/* Speakers as mcpx_apu_speaker_map_get numbers them (apu_speakers.h). */
enum { SPK_FL = 0, SPK_FR, SPK_C, SPK_LFE, SPK_SL, SPK_SR };

static apu_haptic_bus s_bus[APU_BUS_MAX];
static int s_any;                       /* a bus has anything */
static int8_t s_map[32];
static float s_frame[APU_BUS_FRAME][HAPTIC_FEED_CH];
static double s_sumsq[HAPTIC_ROLES];

void apu_haptic_set_buses(const apu_haptic_bus *buses, int n)
{
    memset(s_bus, 0, sizeof s_bus);
    s_any = 0;
    for (int i = 0; i < n && i < APU_BUS_MAX; i++) {
        s_bus[i] = buses[i];
        if (!(s_bus[i].body > 0.0f))
            s_bus[i].body = 0.0f;
        if (!(s_bus[i].texture > 0.0f))
            s_bus[i].texture = 0.0f;
        if (s_bus[i].role <= HAPTIC_ROLE_NONE || s_bus[i].role >= HAPTIC_ROLES)
            s_bus[i].role = HAPTIC_ROLE_NONE;
        s_any |= s_bus[i].body > 0.0f || s_bus[i].texture > 0.0f || s_bus[i].role;
    }
}

int apu_haptic_frame_begin(const int8_t spk_map[32])
{
    if (!s_any || !haptic_feed_wanted())
        return 0;
    memcpy(s_map, spk_map, sizeof s_map);
    memset(s_frame, 0, sizeof s_frame);
    memset(s_sumsq, 0, sizeof s_sumsq);
    return 1;
}

void apu_haptic_sides(const int8_t spk_map[32], const int bin[8], const float g[8],
                      float gl[8], float gr[8])
{
    for (int b = 0; b < 8; b++) {
        int spk = bin[b] >= 0 && bin[b] < 32 ? spk_map[bin[b]] : -1;

        gl[b] = gr[b] = 0.0f;
        switch (spk) {
        case SPK_FL: case SPK_SL: gl[b] = g[b]; break;
        case SPK_FR: case SPK_SR: gr[b] = g[b]; break;
        case SPK_C:  case SPK_LFE: gl[b] = gr[b] = 0.5f * g[b]; break;
        default: break;                 /* an effect's bin: not a speaker */
        }
    }
}

void apu_haptic_voice(int bus, const float (*samples)[2], unsigned channels,
                      const int bin[8], const float g[8])
{
    const apu_haptic_bus *hb;
    float gl[8], gr[8], cl[2] = { 0.0f, 0.0f }, cr[2] = { 0.0f, 0.0f };

    if (bus < 0 || bus >= APU_BUS_MAX || !channels)
        return;
    hb = &s_bus[bus];
    if (hb->body <= 0.0f && hb->texture <= 0.0f && !hb->role)
        return;
    /* Send b plays channel b % channels (apu_vp.c's mix): the sends' side
     * gains summed by the channel they play, two products a sample. */
    apu_haptic_sides(s_map, bin, g, gl, gr);
    for (int b = 0; b < 8; b++) {
        cl[(unsigned)b % channels % 2] += gl[b];
        cr[(unsigned)b % channels % 2] += gr[b];
    }
    if (cl[0] == 0.0f && cl[1] == 0.0f && cr[0] == 0.0f && cr[1] == 0.0f)
        return;                         /* only effect sends (a GP input) */
    for (int i = 0; i < APU_BUS_FRAME; i++) {
        const float s0 = samples[i][0], s1 = channels > 1 ? samples[i][1] : s0;
        const float l = cl[0] * s0 + cl[1] * s1, r = cr[0] * s0 + cr[1] * s1;

        s_frame[i][0] += hb->body * l;
        s_frame[i][1] += hb->body * r;
        s_frame[i][2] += hb->texture * l;
        s_frame[i][3] += hb->texture * r;
        if (hb->role)
            s_sumsq[hb->role] += (double)l * l + (double)r * r;
    }
}

void apu_haptic_frame_end(void)
{
    haptic_feed_write((const float (*)[HAPTIC_FEED_CH])s_frame, APU_BUS_FRAME);
    haptic_feed_roles_frame(s_sumsq, APU_BUS_FRAME);
}
