/*
 * haptic_feed.c -- see haptic_feed.h.
 */
#include "haptic_feed.h"

#include <math.h>
#include <string.h>

/* The writer's position is a 64-bit word stored and loaded whole: the hosts
 * the runtime targets (x86-64, arm64) do that in one instruction. The
 * barrier orders the frames before the position (writer) and the position
 * before the frames (reader). */
#if defined(_MSC_VER) && !defined(__clang__)
#  include <intrin.h>
#  define FEED_BARRIER()   _ReadWriteBarrier()
#  define FEED_ADD(p, v)   _InterlockedExchangeAdd((volatile long *)(p), (long)(v))
#else
#  define FEED_BARRIER()   __sync_synchronize()
#  define FEED_ADD(p, v)   __sync_fetch_and_add((p), (v))
#endif

#define MASK (HAPTIC_FEED_FRAMES - 1)

static float s_ring[HAPTIC_FEED_FRAMES][HAPTIC_FEED_CH];
static volatile uint64_t s_wpos;
static volatile long s_want;

void haptic_feed_want(int delta)
{
    FEED_ADD(&s_want, delta);
}

int haptic_feed_wanted(void)
{
    return s_want > 0;
}

void haptic_feed_write(const float (*frames)[HAPTIC_FEED_CH], int n)
{
    uint64_t w = s_wpos;

    for (int i = 0; i < n; i++)
        memcpy(s_ring[(w + (uint64_t)i) & MASK], frames[i], sizeof frames[i]);
    FEED_BARRIER();
    s_wpos = w + (uint64_t)n;
}

uint64_t haptic_feed_position(void)
{
    return s_wpos;
}

int haptic_feed_read(haptic_feed_reader *r, float (*out)[HAPTIC_FEED_CH], int n)
{
    uint64_t w = s_wpos, avail;
    int real;

    FEED_BARRIER();
    /* A start, a reader the writer has lapped (it would read frames being
     * overwritten), or a writer that started over: back to a short way
     * behind it. */
    if (!r->primed || r->pos > w || w - r->pos > HAPTIC_FEED_FRAMES / 2) {
        if (r->primed)
            r->resync++;
        r->pos = w > HAPTIC_FEED_LATENCY ? w - HAPTIC_FEED_LATENCY : 0;
        r->primed = 1;
    } else if (w - r->pos > (uint64_t)(2 * HAPTIC_FEED_LATENCY + n)) {
        /* A reader slower than the writer drifts behind: the latency stays
         * bounded rather than the feed playing ever later. */
        r->pos = w - HAPTIC_FEED_LATENCY;
        r->resync++;
    }
    avail = w - r->pos;
    if (avail < (uint64_t)n) {
        /* The writer is late (or stopped): this block is silence and takes
         * nothing, so what it writes meanwhile is a cushion again, not every
         * next block coming up short by a little. */
        memset(out, 0, sizeof out[0] * (size_t)n);
        r->under += (uint32_t)n;
        return 0;
    }
    real = n;
    for (int i = 0; i < real; i++)
        memcpy(out[i], s_ring[(r->pos + (uint64_t)i) & MASK], sizeof out[i]);
    r->pos += (uint64_t)real;
    return real;
}

/* ── roles ───────────────────────────────────────────────────────────── */

static double s_ms[HAPTIC_ROLES];           /* mean square, followed */
static double s_peak[HAPTIC_ROLES];         /* the loudest lately, RMS */
static volatile float s_level[HAPTIC_ROLES];
static volatile float s_db[HAPTIC_ROLES] = { -200.0f, -200.0f, -200.0f, -200.0f, -200.0f };
static int s_coef_frames;
static double s_follow, s_fall;

void haptic_feed_roles_frame(const double sumsq[HAPTIC_ROLES], int frames)
{
    static const double floor_lin = 0.015848931924611134;   /* -36 dB */

    if (frames <= 0)
        return;
    if (frames != s_coef_frames) {
        double dt = (double)frames / HAPTIC_FEED_RATE;
        s_follow = 1.0 - exp(-dt * 1000.0 / HAPTIC_ROLE_MS);
        s_fall = exp(-dt / HAPTIC_ROLE_PEAK_S);
        s_coef_frames = frames;
    }
    for (int r = 1; r < HAPTIC_ROLES; r++) {
        double ms = sumsq[r] / (2.0 * frames), rms, ref;

        if (!(ms >= 0.0))
            ms = 0.0;
        s_ms[r] += (ms - s_ms[r]) * s_follow;
        rms = sqrt(s_ms[r]);
        s_peak[r] *= s_fall;
        if (rms > s_peak[r])
            s_peak[r] = rms;
        ref = s_peak[r] > floor_lin ? s_peak[r] : floor_lin;
        s_level[r] = (float)(rms / ref > 1.0 ? 1.0 : rms / ref);
        s_db[r] = rms > 1e-10 ? (float)(20.0 * log10(rms)) : -200.0f;
    }
}

void haptic_feed_roles(float level[HAPTIC_ROLES], float db[HAPTIC_ROLES])
{
    for (int r = 0; r < HAPTIC_ROLES; r++) {
        if (level)
            level[r] = r ? s_level[r] : 0.0f;
        if (db)
            db[r] = r ? s_db[r] : -200.0f;
    }
}

void haptic_feed_reset(void)
{
    memset(s_ring, 0, sizeof s_ring);
    memset(s_ms, 0, sizeof s_ms);
    memset(s_peak, 0, sizeof s_peak);
    for (int r = 0; r < HAPTIC_ROLES; r++) {
        s_level[r] = 0.0f;
        s_db[r] = -200.0f;
    }
    FEED_BARRIER();
    s_wpos = 0;
}
