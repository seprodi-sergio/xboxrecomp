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
#include "input_backend.h"

#include <SDL.h>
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

    printf("input_haptics_stream: %d checks, %d failed\n", g_checks, g_fail);
    SDL_DestroyMutex(g_lock);
    SDL_Quit();
    return g_fail ? 1 : 0;
}
