/*
 * apu_haptic test: see CMakeLists.txt.
 */
#include "apu_haptic.h"
#include "apu_bus.h"
#include "haptic_feed.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_fail, g_checks;

#define CHECK(cond, ...) do { \
    g_checks++; \
    if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                   printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The speakers of the first six mixbins, as the console has them; the rest
 * effect bins. */
static int8_t g_map[32];

static void map_init(void)
{
    memset(g_map, -1, sizeof g_map);
    for (int i = 0; i < 6; i++)
        g_map[i] = (int8_t)i;           /* FL FR C LFE SL SR */
}

static void test_feed(void)
{
    float w[100][HAPTIC_FEED_CH], r[2000][HAPTIC_FEED_CH];
    haptic_feed_reader rd;
    int n;

    haptic_feed_reset();
    CHECK(!haptic_feed_wanted(), "wanted at the start");
    haptic_feed_want(1);
    haptic_feed_want(1);
    haptic_feed_want(-1);
    CHECK(haptic_feed_wanted(), "one want left, not wanted");
    haptic_feed_want(-1);
    CHECK(!haptic_feed_wanted(), "no want left, still wanted");

    /* 3000 frames, each its own number. */
    for (int k = 0; k < 30; k++) {
        for (int i = 0; i < 100; i++)
            for (int c = 0; c < HAPTIC_FEED_CH; c++)
                w[i][c] = (float)(k * 100 + i) + 0.25f * (float)c;
        haptic_feed_write((const float (*)[HAPTIC_FEED_CH])w, 100);
    }
    CHECK(haptic_feed_position() == 3000, "position %llu", (unsigned long long)haptic_feed_position());

    /* A reader starts HAPTIC_FEED_LATENCY behind the writer and reads on in
     * order. */
    memset(&rd, 0, sizeof rd);
    n = haptic_feed_read(&rd, r, 500);
    CHECK(n == 500 && r[0][0] == (float)(3000 - HAPTIC_FEED_LATENCY) && r[499][3] == (float)(3000 - HAPTIC_FEED_LATENCY + 499) + 0.75f,
          "first read: %d frames from %g", n, r[0][0]);
    /* More than the writer has: a silent block, counted, nothing taken. */
    n = haptic_feed_read(&rd, r, 1000);
    CHECK(n == 0 && r[0][0] == 0.0f && r[999][3] == 0.0f, "a read past the writer: %d real", n);
    CHECK(rd.under == 1000 && rd.resync == 0, "under %u resync %u", rd.under, rd.resync);
    /* What it has is still there to read, and then what it writes next. */
    n = haptic_feed_read(&rd, r, HAPTIC_FEED_LATENCY - 500);
    CHECK(n == HAPTIC_FEED_LATENCY - 500 && r[0][0] == (float)(3000 - HAPTIC_FEED_LATENCY + 500)
          && r[n - 1][0] == 2999.0f, "after a silent block: %d from %g", n, r[0][0]);
    for (int i = 0; i < 100; i++)
        w[i][0] = 5000.0f + (float)i;
    haptic_feed_write((const float (*)[HAPTIC_FEED_CH])w, 100);
    n = haptic_feed_read(&rd, r, 100);
    CHECK(n == 100 && r[0][0] == 5000.0f && r[99][0] == 5099.0f, "after a wait: %d from %g", n, r[0][0]);

    /* A reader the writer laps starts again a short way behind it. */
    for (int k = 0; k < HAPTIC_FEED_FRAMES / 100 + 2; k++)
        haptic_feed_write((const float (*)[HAPTIC_FEED_CH])w, 100);
    n = haptic_feed_read(&rd, r, 10);
    CHECK(n == 10 && rd.resync == 1 && haptic_feed_position() - rd.pos == HAPTIC_FEED_LATENCY - 10,
          "lapped: resync %u, behind %llu", rd.resync,
          (unsigned long long)(haptic_feed_position() - rd.pos));
    /* A writer that starts over (a reset): the reader follows. */
    haptic_feed_reset();
    haptic_feed_write((const float (*)[HAPTIC_FEED_CH])w, 100);
    n = haptic_feed_read(&rd, r, 100);
    CHECK(n == 100 && r[0][0] == 5000.0f && rd.resync == 2, "after a reset: %d from %g", n, r[0][0]);
}

/* f frames of APU_BUS_FRAME with each role's RMS as given. */
static void roles_run(const double rms[HAPTIC_ROLES], int frames)
{
    double sumsq[HAPTIC_ROLES];

    for (int r = 0; r < HAPTIC_ROLES; r++)
        sumsq[r] = rms[r] * rms[r] * 2.0 * APU_BUS_FRAME;     /* left and right */
    for (int f = 0; f < frames; f++)
        haptic_feed_roles_frame(sumsq, APU_BUS_FRAME);
}

static void test_roles(void)
{
    double rms[HAPTIC_ROLES] = { 0 };
    float lv[HAPTIC_ROLES], db[HAPTIC_ROLES];
    const int second = HAPTIC_FEED_RATE / APU_BUS_FRAME;

    haptic_feed_reset();
    haptic_feed_roles(lv, db);
    CHECK(lv[HAPTIC_ROLE_ENGINE] == 0.0f && db[HAPTIC_ROLE_ENGINE] == -200.0f, "not silent at the start");
    /* An engine at 0.2 RMS: as loud as it has been, so 1; its dB. */
    rms[HAPTIC_ROLE_ENGINE] = 0.2;
    roles_run(rms, second);
    haptic_feed_roles(lv, db);
    CHECK(fabsf(lv[HAPTIC_ROLE_ENGINE] - 1.0f) < 0.01f && fabsf(db[HAPTIC_ROLE_ENGINE] - 20.0f * log10f(0.2f)) < 0.1f,
          "engine %.3f, %.2f dB", lv[HAPTIC_ROLE_ENGINE], db[HAPTIC_ROLE_ENGINE]);
    CHECK(lv[HAPTIC_ROLE_BOOST] == 0.0f, "the boost moved with the engine");
    /* Half as loud: half (the peak falls over HAPTIC_ROLE_PEAK_S, slowly). */
    rms[HAPTIC_ROLE_ENGINE] = 0.1;
    roles_run(rms, second / 2);
    haptic_feed_roles(lv, db);
    CHECK(lv[HAPTIC_ROLE_ENGINE] > 0.48f && lv[HAPTIC_ROLE_ENGINE] < 0.53f, "half: %.3f", lv[HAPTIC_ROLE_ENGINE]);
    /* The loudness follows over HAPTIC_ROLE_MS, not in one frame; a sound
     * louder than it has been is at 1 at once (its own peak). */
    rms[HAPTIC_ROLE_BOOST] = 0.3;
    roles_run(rms, 1);
    haptic_feed_roles(lv, db);
    CHECK(db[HAPTIC_ROLE_BOOST] < 20.0f * log10f(0.3f) - 6.0f && lv[HAPTIC_ROLE_BOOST] > 0.99f,
          "boost after a frame: %.2f dB, %.3f", db[HAPTIC_ROLE_BOOST], lv[HAPTIC_ROLE_BOOST]);
    roles_run(rms, second / 4);
    haptic_feed_roles(lv, db);
    CHECK(fabsf(db[HAPTIC_ROLE_BOOST] - 20.0f * log10f(0.3f)) < 0.1f, "boost after 250 ms: %.2f dB",
          db[HAPTIC_ROLE_BOOST]);
    /* A role that was never loud is measured against the floor. */
    haptic_feed_reset();
    memset(rms, 0, sizeof rms);
    rms[HAPTIC_ROLE_SKID] = pow(10.0, -50.0 / 20.0);
    roles_run(rms, second);
    haptic_feed_roles(lv, NULL);
    CHECK(fabsf(lv[HAPTIC_ROLE_SKID] - powf(10.0f, -14.0f / 20.0f)) < 0.01f, "quiet skid: %.3f", lv[HAPTIC_ROLE_SKID]);
    /* Silence: nothing, and -200 dB once it has died away. */
    rms[HAPTIC_ROLE_SKID] = 0.0;
    roles_run(rms, 3 * second);
    haptic_feed_roles(lv, db);
    CHECK(lv[HAPTIC_ROLE_SKID] < 1e-3f && db[HAPTIC_ROLE_SKID] == -200.0f, "silence: %.4f, %.1f dB",
          lv[HAPTIC_ROLE_SKID], db[HAPTIC_ROLE_SKID]);
}

static void test_sides(void)
{
    const int bin[8] = { 0, 1, 2, 3, 4, 5, 17, 40 };
    const float g[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    float gl[8], gr[8];

    map_init();
    apu_haptic_sides(g_map, bin, g, gl, gr);
    CHECK(gl[0] == 1 && gr[0] == 0 && gl[1] == 0 && gr[1] == 2, "front left and right");
    CHECK(gl[2] == 1.5f && gr[2] == 1.5f && gl[3] == 2 && gr[3] == 2, "centre and LFE");
    CHECK(gl[4] == 5 && gr[4] == 0 && gl[5] == 0 && gr[5] == 6, "rears");
    CHECK(gl[6] == 0 && gr[6] == 0 && gl[7] == 0 && gr[7] == 0, "an effect bin or none");
}

static void test_voices(void)
{
    apu_haptic_bus buses[4];
    float s[APU_BUS_FRAME][2], r[APU_BUS_FRAME][HAPTIC_FEED_CH];
    const int front[8] = { 0, 1, 17, 17, 17, 17, 17, 17 };    /* FL, FR; the rest an effect */
    const int fx[8] = { 17, 18, 17, 18, 17, 18, 17, 18 };
    const float g[8] = { 0.5f, 0.25f, 1, 1, 1, 1, 1, 1 };
    haptic_feed_reader rd;
    float lv[HAPTIC_ROLES];

    map_init();
    haptic_feed_reset();
    memset(buses, 0, sizeof buses);
    buses[1].body = 1.0f;                       /* bus 1: the engine */
    buses[1].role = HAPTIC_ROLE_ENGINE;
    buses[2].texture = 0.5f;                    /* bus 2: tyres */
    buses[2].role = HAPTIC_ROLE_SKID;
    apu_haptic_set_buses(buses, 4);
    /* Nobody wants it: no frame. Wanted: a frame. */
    CHECK(!apu_haptic_frame_begin(g_map), "a frame nobody wants");
    haptic_feed_want(1);
    CHECK(apu_haptic_frame_begin(g_map), "no frame though wanted");

    /* A mono voice on bus 1 (FL at 0.5, FR at 0.25), one on bus 0 (nothing),
     * a stereo one on bus 2, one on bus 1 that only feeds an effect. */
    for (int i = 0; i < APU_BUS_FRAME; i++) {
        s[i][0] = 0.4f;
        s[i][1] = -0.8f;
    }
    apu_haptic_voice(1, (const float (*)[2])s, 1, front, g);
    apu_haptic_voice(0, (const float (*)[2])s, 1, front, g);
    apu_haptic_voice(2, (const float (*)[2])s, 2, front, g);
    apu_haptic_voice(1, (const float (*)[2])s, 1, fx, g);
    apu_haptic_voice(APU_BUS_BYPASS, (const float (*)[2])s, 1, front, g);
    apu_haptic_frame_end();

    memset(&rd, 0, sizeof rd);
    CHECK(haptic_feed_read(&rd, r, APU_BUS_FRAME) == APU_BUS_FRAME, "the frame is not in the feed");
    /* Body: the engine's mono 0.4 at its two gains. Texture: the tyres'
     * left channel on FL, their right on FR, at half. */
    CHECK(fabsf(r[5][0] - 0.2f) < 1e-6f && fabsf(r[5][1] - 0.1f) < 1e-6f,
          "body %g %g", r[5][0], r[5][1]);
    CHECK(fabsf(r[5][2] - 0.5f * 0.5f * 0.4f) < 1e-6f && fabsf(r[5][3] - 0.5f * 0.25f * -0.8f) < 1e-6f,
          "texture %g %g", r[5][2], r[5][3]);
    /* The roles: as heard, without the buses' weights. */
    haptic_feed_roles(lv, NULL);
    CHECK(lv[HAPTIC_ROLE_ENGINE] > 0.0f && lv[HAPTIC_ROLE_SKID] > 0.0f && lv[HAPTIC_ROLE_BOOST] == 0.0f,
          "roles %.3f %.3f %.3f", lv[HAPTIC_ROLE_ENGINE], lv[HAPTIC_ROLE_SKID], lv[HAPTIC_ROLE_BOOST]);
    haptic_feed_want(-1);

    /* A port with no bus weighted: never a frame. */
    apu_haptic_set_buses(NULL, 0);
    haptic_feed_want(1);
    CHECK(!apu_haptic_frame_begin(g_map), "a frame with no bus weighted");
    haptic_feed_want(-1);
}

int main(void)
{
    test_feed();
    test_roles();
    test_sides();
    test_voices();
    printf("apu_haptic: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
