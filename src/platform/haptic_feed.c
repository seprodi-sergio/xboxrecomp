/*
 * haptic_feed.c -- see haptic_feed.h.
 */
#include "haptic_feed.h"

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

void haptic_feed_reset(void)
{
    memset(s_ring, 0, sizeof s_ring);
    FEED_BARRIER();
    s_wpos = 0;
}
