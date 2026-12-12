/*
 * input_haptics_stream test: see CMakeLists.txt.
 *
 * The times are generous: the stream's own grid keeps the rate, but a busy
 * machine may wake its thread late. The numbers the checks rest on are the
 * protocol's (32 frames at 3 kHz: 93.75 reports a second) and dualsense.h's
 * (DS5_IDLE_MS, DS5_END_REPORTS, DS5_WRITE_FAILS), with input_backend.h's
 * XBOX_RUMBLE_EFFECT_MS for a level nobody renews.
 */
/* Our own main, not SDL's (SDL2main) on Windows. */
#define SDL_MAIN_HANDLED
#include "dualsense.h"
#include "dualsense_report.h"
#include "haptic_feed.h"
#include "haptics_sound.h"
#include "input_backend.h"
#include "input_map.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail, g_checks;

#define CHECK(cond, ...) do { \
    g_checks++; \
    if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                   printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Every report the stream sent, with when. */
#define MAXREC 4000
static struct rec { Uint32 ms; unsigned char r[XBOX_DS5_BT_HAPTICS_SIZE]; } g_rec[MAXREC];
static int g_n, g_calls, g_fail_writes;
static SDL_mutex *g_lock;

static int catch_report(void *ctx, const unsigned char *r, size_t n)
{
    (void)ctx;
    SDL_LockMutex(g_lock);
    g_calls++;
    if (n == XBOX_DS5_BT_HAPTICS_SIZE && g_n < MAXREC && !g_fail_writes) {
        g_rec[g_n].ms = SDL_GetTicks();
        memcpy(g_rec[g_n].r, r, n);
        g_n++;
    }
    SDL_UnlockMutex(g_lock);
    return g_fail_writes ? -1 : (int)n;
}

static int count(void)
{
    int n;
    SDL_LockMutex(g_lock);
    n = g_n;
    SDL_UnlockMutex(g_lock);
    return n;
}

/* Reports sent from ms on. */
static int since(Uint32 ms)
{
    int c = 0;
    SDL_LockMutex(g_lock);
    for (int i = 0; i < g_n; i++)
        c += (Sint32)(g_rec[i].ms - ms) >= 0;
    SDL_UnlockMutex(g_lock);
    return c;
}

static int peak_of(const struct rec *x, int ch)
{
    int m = 0;
    for (int f = 0; f < XBOX_DS5_BT_HAPTICS_FRAMES; f++) {
        int v = (signed char)x->r[XBOX_DS5_BT_HAPTICS_PCM_AT + 2 * f + ch];
        if (v < 0)
            v = -v;
        if (v > m)
            m = v;
    }
    return m;
}

/* Hold a level for ms, given again every 50 ms as input_core.c does (every
 * XBOX_RUMBLE_REFRESH_MS). */
static void hold(xbox_ds5 *h, unsigned heavy, unsigned light, Uint32 ms)
{
    Uint32 t0 = SDL_GetTicks();
    while (SDL_GetTicks() - t0 < ms) {
        xbox_Ds5Levels(h, heavy, light);
        SDL_Delay(50);
    }
}

/* Every report so far well formed, counted on by one from the first. */
static void check_reports(void)
{
    static const unsigned char config[8] = { 0x91, 0x07, 0xFE, 0x00, 0x00, 0x00, 0x00, 0xFF };
    int bad = 0, gaps = 0;

    SDL_LockMutex(g_lock);
    for (int i = 0; i < g_n; i++) {
        const unsigned char *r = g_rec[i].r;
        uint32_t crc = (uint32_t)r[138] | (uint32_t)r[139] << 8 | (uint32_t)r[140] << 16
                     | (uint32_t)r[141] << 24;
        if (r[0] != 0x32 || memcmp(&r[2], config, 8) || r[11] != 0x92 || r[12] != 0x40
                || crc != xbox_Ds5BtCrc(r, XBOX_DS5_BT_HAPTICS_CRC_AT))
            bad++;
        if (i && (r[10] != (unsigned char)(g_rec[i - 1].r[10] + 1)
                  || (r[1] >> 4) != (((g_rec[i - 1].r[1] >> 4) + 1) & 15)))
            gaps++;
    }
    SDL_UnlockMutex(g_lock);
    CHECK(!bad, "%d reports badly formed", bad);
    CHECK(!gaps, "%d reports not counted on by one", gaps);
}

/* The APU's part (apu_haptic.c), at the wall clock's pace: an engine's
 * 50 Hz on the left body channel at g_feed_amp / 1000, in blocks of 480
 * frames as an audio callback would ask for them. ENGINE_AMP: the amplitude
 * that plays at 0.4 on the coil. */
static SDL_atomic_t g_feed_run, g_feed_amp;
#define ENGINE_AMP ((int)(1000.0 * 0.4 / SOUND_BODY_GAIN))

static int SDLCALL feed_thread(void *arg)
{
    static float blk[480][HAPTIC_FEED_CH];
    const double freq = (double)SDL_GetPerformanceFrequency();
    const Uint64 t0 = SDL_GetPerformanceCounter();
    double ph = 0.0;
    uint64_t written = 0;

    (void)arg;
    while (SDL_AtomicGet(&g_feed_run)) {
        uint64_t due = (uint64_t)((double)(SDL_GetPerformanceCounter() - t0) / freq * HAPTIC_FEED_RATE);
        while (written <= due) {
            double amp = SDL_AtomicGet(&g_feed_amp) / 1000.0;
            memset(blk, 0, sizeof blk);
            for (int i = 0; i < 480; i++) {
                blk[i][0] = (float)(amp * sin(ph));
                ph += 2.0 * 3.14159265358979323846 * 50.0 / HAPTIC_FEED_RATE;
            }
            haptic_feed_write((const float (*)[HAPTIC_FEED_CH])blk, 480);
            written += 480;
        }
        SDL_Delay(5);
    }
    return 0;
}

/* Reports from ms on that are loud on the left (an s8 peak over 30) and
 * silent on the right. */
static int left_only(Uint32 ms)
{
    int c = 0;
    SDL_LockMutex(g_lock);
    for (int i = 0; i < g_n; i++)
        if ((Sint32)(g_rec[i].ms - ms) >= 0 && peak_of(&g_rec[i], 0) > 30 && peak_of(&g_rec[i], 1) == 0)
            c++;
    SDL_UnlockMutex(g_lock);
    return c;
}

int main(void)
{
    xbox_ds5 *h;
    Uint32 t0, t1;
    int n0, n1, loud, quiet_after;

    SDL_SetMainReady();
    if (SDL_Init(0) != 0) {
        printf("SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    g_lock = SDL_CreateMutex();
    h = xbox_Ds5OpenTest(catch_report, NULL);
    CHECK(h != NULL, "no test stream");
    if (!h)
        return 1;

    /* 1. Nothing to play: nothing sent. */
    SDL_Delay(200);
    CHECK(count() == 0, "%d reports with nothing to play", count());

    /* 2. The heavy motor held at full for a second: 93.75 reports a
     *    second, loud, on the left more than on the right. */
    t0 = SDL_GetTicks();
    hold(h, 65535, 0, 1000);
    n0 = since(t0 + 100) - since(t0 + 1000);
    CHECK(n0 >= 70 && n0 <= 95, "%d reports in 900 ms held, want about 84", n0);
    loud = 0;
    SDL_LockMutex(g_lock);
    for (int i = 0; i < g_n; i++)
        if ((Sint32)(g_rec[i].ms - (t0 + 100)) >= 0 && peak_of(&g_rec[i], 0) > 60
                && peak_of(&g_rec[i], 0) > 2 * peak_of(&g_rec[i], 1))
            loud++;
    SDL_UnlockMutex(g_lock);
    CHECK(loud > n0 / 2, "only %d of %d reports loud on the left", loud, n0);

    /* 3. The stop: the fall, silence, and after DS5_IDLE_MS of it no more
     *    reports. */
    t1 = SDL_GetTicks();
    xbox_Ds5Levels(h, 0, 0);
    SDL_Delay(1200);
    n1 = since(t1);
    CHECK(n1 >= 25 && n1 <= 75, "%d reports after the stop, want about 45 (the fall, then %d ms)",
          n1, DS5_IDLE_MS);
    CHECK(since(t1 + 800) == 0, "%d reports 800 ms after the stop", since(t1 + 800));
    quiet_after = 1;
    SDL_LockMutex(g_lock);
    for (int i = 0; i < g_n; i++)
        if ((Sint32)(g_rec[i].ms - (t1 + 250)) >= 0 && (peak_of(&g_rec[i], 0) || peak_of(&g_rec[i], 1)))
            quiet_after = 0;
    SDL_UnlockMutex(g_lock);
    CHECK(quiet_after, "a report 250 ms after the stop was not silent");
    check_reports();

    /* 4. A level given once and never again (the pad poll hangs): silent
     *    after XBOX_RUMBLE_EFFECT_MS and its fall, then no reports. */
    t0 = SDL_GetTicks();
    xbox_Ds5Levels(h, 65535, 65535);
    SDL_Delay(1500);
    CHECK(since(t0) > 20, "a level given once played only %d reports", since(t0));
    quiet_after = 1;
    SDL_LockMutex(g_lock);
    for (int i = 0; i < g_n; i++)
        if ((Sint32)(g_rec[i].ms - (t0 + XBOX_RUMBLE_EFFECT_MS + 250)) >= 0
                && (peak_of(&g_rec[i], 0) || peak_of(&g_rec[i], 1)))
            quiet_after = 0;
    SDL_UnlockMutex(g_lock);
    CHECK(quiet_after, "a level nobody renewed still played %d ms later", XBOX_RUMBLE_EFFECT_MS + 250);
    CHECK(since(t0 + 1100) == 0, "%d reports 1.1 s after a level nobody renewed", since(t0 + 1100));

    /* 5. Closed while playing: the fall, DS5_END_REPORTS at most, and then
     *    nothing. */
    hold(h, 0, 65535, 300);
    t0 = SDL_GetTicks();
    xbox_Ds5Close(h);
    t1 = SDL_GetTicks();
    n0 = count();
    CHECK(t1 - t0 < 400, "the close took %u ms", (unsigned)(t1 - t0));
    CHECK(since(t0) <= DS5_END_REPORTS + 1, "%d reports after the close began", since(t0));
    SDL_Delay(100);
    CHECK(count() == n0, "%d reports after the close returned", count() - n0);
    check_reports();

    /* 6. A pad that takes no report: given up after DS5_WRITE_FAILS in a
     *    row, and nothing is tried after that. */
    SDL_LockMutex(g_lock);
    g_calls = 0;
    g_fail_writes = 1;
    SDL_UnlockMutex(g_lock);
    h = xbox_Ds5OpenTest(catch_report, NULL);
    CHECK(h != NULL, "no second test stream");
    if (h) {
        hold(h, 65535, 65535, 1000);
        SDL_LockMutex(g_lock);
        n0 = g_calls;
        SDL_UnlockMutex(g_lock);
        CHECK(n0 == DS5_WRITE_FAILS, "%d writes tried, want %d", n0, DS5_WRITE_FAILS);
        t0 = SDL_GetTicks();
        xbox_Ds5Close(h);
        CHECK(SDL_GetTicks() - t0 < 300, "closing a given-up stream took %u ms",
              (unsigned)(SDL_GetTicks() - t0));
    }

    /* 7. The game's sound (haptic_feed.h), no rumble at all: the stream
     *    wants the feed while the setting is on, starts when what it reads
     *    has something to play, plays it on its side, stops when the game
     *    falls silent; at 0 the want goes and nothing plays. */
    SDL_LockMutex(g_lock);
    g_fail_writes = 0;
    g_n = 0;
    SDL_UnlockMutex(g_lock);
    xbox_InputSetHapticsSound(1.0);
    h = xbox_Ds5OpenTest(catch_report, NULL);
    CHECK(h != NULL, "no third test stream");
    if (h) {
        SDL_Thread *ft;
        SDL_Delay(100);
        CHECK(haptic_feed_wanted(), "the stream does not want the feed");
        CHECK(count() == 0, "%d reports before the game made a sound", count());
        SDL_AtomicSet(&g_feed_amp, ENGINE_AMP);
        SDL_AtomicSet(&g_feed_run, 1);
        ft = SDL_CreateThread(feed_thread, "feed", NULL);
        t0 = SDL_GetTicks();
        SDL_Delay(1000);
        n0 = since(t0 + 200);
        CHECK(n0 >= 60 && n0 <= 80, "%d reports in the sound's last 800 ms, want about 75", n0);
        CHECK(left_only(t0 + 200) > n0 * 3 / 4, "only %d of %d reports play the left alone",
              left_only(t0 + 200), n0);
        /* Silence: the filters' tail, DS5_IDLE_MS, then nothing. */
        SDL_AtomicSet(&g_feed_amp, 0);
        t1 = SDL_GetTicks();
        SDL_Delay(1000);
        CHECK(since(t1 + 700) == 0, "%d reports 700 ms into the game's silence", since(t1 + 700));
        check_reports();
        /* The setting at 0: the want goes, a sound plays nothing. */
        xbox_InputSetHapticsSound(0.0);
        SDL_Delay(150);
        CHECK(!haptic_feed_wanted(), "the feed still wanted at 0");
        SDL_AtomicSet(&g_feed_amp, ENGINE_AMP);
        t0 = SDL_GetTicks();
        SDL_Delay(400);
        CHECK(since(t0) == 0, "%d reports with the game's sound at 0", since(t0));
        /* Back on: it plays again; closed: the want is given back. */
        xbox_InputSetHapticsSound(1.0);
        t0 = SDL_GetTicks();
        SDL_Delay(500);
        CHECK(left_only(t0) > 20, "only %d reports once the sound was back on", left_only(t0));
        xbox_Ds5Close(h);
        CHECK(!haptic_feed_wanted(), "the feed still wanted after the close");
        SDL_AtomicSet(&g_feed_run, 0);
        SDL_WaitThread(ft, NULL);
    }

    printf("input_haptics_stream: %d checks, %d failed\n", g_checks, g_fail);
    SDL_DestroyMutex(g_lock);
    SDL_Quit();
    return g_fail ? 1 : 0;
}
