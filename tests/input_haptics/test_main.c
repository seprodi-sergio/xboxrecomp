/*
 * input_haptics test: see CMakeLists.txt.
 *
 * The numbers are the decision's (haptics_synth.h), written out here and not
 * taken from the code under test: the defaults' frequencies, the cross feed,
 * the follower's times, the thump's gap.
 */
#include "haptics_synth.h"
#include "haptics_sound.h"
#include "ds5_triggers.h"
#include "dualsense_report.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_fail, g_checks;

#define CHECK(cond, ...) do { \
    g_checks++; \
    if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                   printf(__VA_ARGS__); printf("\n"); } } while (0)

#define RATE_USB 48000.0      /* the USB audio interface */
#define RATE_BT  3000.0       /* the Bluetooth stream */
#define MAXF     96000

static float g_buf[2 * MAXF];

/* n frames after the levels are set. */
static void run(xbox_haptics_synth *s, double heavy, double light, int n)
{
    xbox_HapticsSetLevels(s, heavy, light);
    xbox_HapticsRender(s, g_buf, n);
}

static double rms(const float *b, int from, int n, int ch)
{
    double acc = 0.0;
    for (int i = from; i < from + n; i++)
        acc += (double)b[2 * i + ch] * b[2 * i + ch];
    return sqrt(acc / n);
}

static double peak(const float *b, int from, int n, int ch)
{
    double m = 0.0;
    for (int i = from; i < from + n; i++)
        if (fabs(b[2 * i + ch]) > m)
            m = fabs(b[2 * i + ch]);
    return m;
}

/* Sign changes on one channel, over n frames. */
static int crossings(const float *b, int from, int n, int ch)
{
    int c = 0;
    for (int i = from + 1; i < from + n; i++)
        if ((b[2 * i + ch] >= 0.0f) != (b[2 * (i - 1) + ch] >= 0.0f))
            c++;
    return c;
}

/* ── 1. nothing in, nothing out ───────────────────────────────────────── */

static void test_silence(void)
{
    xbox_haptics_synth s;

    xbox_HapticsInit(&s, RATE_USB, NULL);
    CHECK(xbox_HapticsIdle(&s), "a new synth is not idle");
    run(&s, 0.0, 0.0, 4800);
    CHECK(peak(g_buf, 0, 4800, 0) == 0.0 && peak(g_buf, 0, 4800, 1) == 0.0,
          "silence in, %.6f / %.6f out", peak(g_buf, 0, 4800, 0), peak(g_buf, 0, 4800, 1));
    CHECK(xbox_HapticsIdle(&s), "idle after silence");

    /* A fall to nothing ends: idle in well under a quarter of a second
     * (20 ms to 1e-4 is about 185 ms, the thump less). */
    run(&s, 1.0, 1.0, 4800);
    CHECK(!xbox_HapticsIdle(&s), "idle while playing");
    run(&s, 0.0, 0.0, 12000);
    CHECK(xbox_HapticsIdle(&s), "not idle 250 ms after the stop");
    CHECK(peak(g_buf, 11000, 1000, 0) == 0.0, "still moving after the stop");

    /* Garbage levels are no levels. */
    xbox_HapticsInit(&s, RATE_USB, NULL);
    run(&s, NAN, -3.0, 4800);
    CHECK(peak(g_buf, 0, 4800, 0) == 0.0 && xbox_HapticsIdle(&s), "NaN or a negative level played");
}

/* ── 2. inside the coil's range, whatever is asked ───────────────────── */

static void test_bounded(void)
{
    static const double gains[] = { 1.0, 0.5 };

    for (int g = 0; g < 2; g++)
        for (int rate = 0; rate < 2; rate++) {
            xbox_haptics_params p = XBOX_HAPTICS_PARAMS_DEFAULT;
            xbox_haptics_synth s;
            double hz = rate ? RATE_BT : RATE_USB;
            double m = 0.0;

            p.gain = gains[g];
            p.punch = 1.0;
            p.cross = 1.0;
            xbox_HapticsInit(&s, hz, &p);
            /* Full, nothing, full: the thump on top of both motors. */
            for (int k = 0; k < 6; k++) {
                int n = (int)(hz / 5);
                run(&s, (k & 1) ? 0.0 : 1.0, (k & 1) ? 0.0 : 9.0, n);
                for (int ch = 0; ch < 2; ch++)
                    if (peak(g_buf, 0, n, ch) > m)
                        m = peak(g_buf, 0, n, ch);
            }
            CHECK(m <= gains[g] + 1e-6, "rate %.0f gain %.1f: peak %.4f", hz, gains[g], m);
            CHECK(m > 0.8 * gains[g], "rate %.0f gain %.1f: full is only %.4f", hz, gains[g], m);
        }
}

/* ── 3. each motor at its own frequency, on its own side ─────────────── */

static void test_frequency_and_sides(void)
{
    xbox_haptics_params p = XBOX_HAPTICS_PARAMS_DEFAULT;
    xbox_haptics_synth s;
    int n = (int)RATE_USB, c;

    p.punch = 0.0;            /* the motors alone */
    /* The heavy motor at full: 50 Hz, two crossings a cycle (the harmonic
     * adds none). Measured over the second half second, after the rise. */
    xbox_HapticsInit(&s, RATE_USB, &p);
    run(&s, 1.0, 0.0, n);
    c = crossings(g_buf, n / 2, n / 2, 0);
    CHECK(c >= 2 * 25 - 2 && c <= 2 * 25 + 2, "heavy at full: %d crossings in 0.5 s, want 50 Hz", c);
    /* The left coil has it, the right one `cross` of it (at 0.6, under the
     * soft clip's knee, where the ratio is the cross feed's alone). */
    xbox_HapticsInit(&s, RATE_USB, &p);
    run(&s, 0.6, 0.0, n);
    CHECK(fabs(rms(g_buf, n / 2, n / 2, 1) / rms(g_buf, n / 2, n / 2, 0) - 0.3) < 0.01,
          "heavy: right/left %.3f, want 0.3", rms(g_buf, n / 2, n / 2, 1) / rms(g_buf, n / 2, n / 2, 0));
    /* And its own coil gets heavy_amp of it: 0.6 * 0.8 of a sine with its
     * harmonic, rms sqrt(1 + H2^2) / sqrt(2). */
    CHECK(fabs(rms(g_buf, n / 2, n / 2, 0) - 0.48 * sqrt(1.04 / 2.0)) < 0.005,
          "heavy at 0.6: left rms %.4f, want %.4f", rms(g_buf, n / 2, n / 2, 0), 0.48 * sqrt(1.04 / 2.0));

    /* The light motor at full: 110 Hz, mostly right. */
    xbox_HapticsInit(&s, RATE_USB, &p);
    run(&s, 0.0, 1.0, n);
    c = crossings(g_buf, n / 2, n / 2, 1);
    CHECK(c >= 2 * 55 - 2 && c <= 2 * 55 + 2, "light at full: %d crossings in 0.5 s, want 110 Hz", c);
    xbox_HapticsInit(&s, RATE_USB, &p);
    run(&s, 0.0, 0.6, n);
    CHECK(fabs(rms(g_buf, n / 2, n / 2, 0) / rms(g_buf, n / 2, n / 2, 1) - 0.3) < 0.01,
          "light: left/right %.3f, want 0.3", rms(g_buf, n / 2, n / 2, 0) / rms(g_buf, n / 2, n / 2, 1));
    CHECK(fabs(rms(g_buf, n / 2, n / 2, 1) - 0.216 * sqrt(1.04 / 2.0)) < 0.005,
          "light at 0.6: right rms %.4f, want %.4f", rms(g_buf, n / 2, n / 2, 1), 0.216 * sqrt(1.04 / 2.0));

    /* Faint, it spins slower: the heavy motor at 0.25 is 34 + 16 * 0.25 = 38 Hz. */
    xbox_HapticsInit(&s, RATE_USB, &p);
    run(&s, 0.25, 0.0, n);
    c = crossings(g_buf, n / 2, n / 2, 0);
    CHECK(c >= 2 * 19 - 2 && c <= 2 * 19 + 2, "heavy at 0.25: %d crossings in 0.5 s, want 38 Hz", c);

    /* The same at the Bluetooth rate. */
    xbox_HapticsInit(&s, RATE_BT, &p);
    run(&s, 1.0, 0.0, (int)RATE_BT);
    c = crossings(g_buf, (int)RATE_BT / 2, (int)RATE_BT / 2, 0);
    CHECK(c >= 2 * 25 - 2 && c <= 2 * 25 + 2, "heavy at 3 kHz: %d crossings in 0.5 s", c);
}

/* ── 4. louder with the level, alike at both rates ───────────────────── */

static void test_loudness(void)
{
    xbox_haptics_params p = XBOX_HAPTICS_PARAMS_DEFAULT;
    double last = 0.0, usb, bt;
    xbox_haptics_synth s;

    p.punch = 0.0;
    for (int k = 1; k <= 10; k++) {
        double r;
        xbox_HapticsInit(&s, RATE_USB, &p);
        run(&s, k / 10.0, 0.0, 24000);
        r = rms(g_buf, 12000, 12000, 0);
        CHECK(r > last, "level %.1f: rms %.4f not above %.4f", k / 10.0, r, last);
        last = r;
    }
    xbox_HapticsInit(&s, RATE_USB, &p);
    run(&s, 0.6, 0.3, 48000);
    usb = rms(g_buf, 24000, 24000, 0);
    xbox_HapticsInit(&s, RATE_BT, &p);
    run(&s, 0.6, 0.3, 3000);
    bt = rms(g_buf, 1500, 1500, 0);
    CHECK(fabs(usb - bt) < 0.02, "48 kHz rms %.4f, 3 kHz rms %.4f", usb, bt);
}

/* ── 5. a step is no click ─────────────────────────────────────────── */

static void test_no_click(void)
{
    xbox_haptics_params p = XBOX_HAPTICS_PARAMS_DEFAULT;
    xbox_haptics_synth s;
    double worst = 0.0;

    p.punch = 0.0;
    xbox_HapticsInit(&s, RATE_USB, &p);
    /* Steps up and down at the title's pace (60 a second), and a frequency
     * that moves with them. At 48 kHz the heavy motor at full (50 Hz, 0.8,
     * with its harmonic) moves at most 0.8 * 1.4 * 2 pi 50 / 48000 = 0.007
     * a sample, the light one as little; a step played as it came would move
     * up to 0.8 at once. */
    for (int k = 0; k < 120; k++) {
        double lv = (k % 7) / 6.0;
        run(&s, lv, 1.0 - lv, 800);
        for (int ch = 0; ch < 2; ch++)
            for (int i = 1; i < 800; i++) {
                double d = fabs(g_buf[2 * i + ch] - g_buf[2 * (i - 1) + ch]);
                if (d > worst)
                    worst = d;
            }
    }
    CHECK(worst < 0.02, "largest move in one sample %.4f", worst);
}

/* ── 6. the thump: a sudden rise, not a gradual one ──────────────────── */

static void test_punch(void)
{
    xbox_haptics_params p = XBOX_HAPTICS_PARAMS_DEFAULT;
    xbox_haptics_params flat = XBOX_HAPTICS_PARAMS_DEFAULT;
    xbox_haptics_synth s, t;
    double with, without;

    flat.punch = 0.0;
    /* A crash: nothing, then the light motor at full at once. With the
     * thump, both coils move further in the first 40 ms. */
    xbox_HapticsInit(&s, RATE_USB, &p);
    xbox_HapticsInit(&t, RATE_USB, &flat);
    run(&s, 0.0, 1.0, 1920);
    with = peak(g_buf, 0, 1920, 0);
    run(&t, 0.0, 1.0, 1920);
    without = peak(g_buf, 0, 1920, 0);
    CHECK(with > without + 0.15, "a sudden rise: left peak %.3f with the thump, %.3f without", with, without);

    /* An engine winding up: the same level in steps of 0.05 a frame never
     * thumps (each step is far under 0.3 over what plays). */
    xbox_HapticsInit(&s, RATE_USB, &p);
    xbox_HapticsInit(&t, RATE_USB, &flat);
    for (int k = 1; k <= 20; k++) {
        float a[2 * 800];
        run(&s, k * 0.05, 0.0, 800);
        memcpy(a, g_buf, sizeof a);
        run(&t, k * 0.05, 0.0, 800);
        CHECK(memcmp(a, g_buf, sizeof a) == 0, "a gradual rise thumped at step %d", k);
    }

    /* Two crashes 50 ms apart: one thump. Measured against a synth whose
     * second crash comes after the gap. */
    xbox_HapticsInit(&s, RATE_USB, &p);
    run(&s, 1.0, 0.0, 2400);              /* 50 ms */
    run(&s, 0.0, 0.0, 1);                 /* dropped in a frame... */
    s.level[0] = 0.0;                     /* ...all the way (the test's shortcut) */
    xbox_HapticsSetLevels(&s, 1.0, 0.0);  /* and back up: inside the gap */
    CHECK(s.thump < 0.5 * 0.5 * 0.5, "a second thump %.3f inside 150 ms", s.thump);
    xbox_HapticsRender(&s, g_buf, 7200); /* 150 ms more */
    s.level[0] = 0.0;
    xbox_HapticsSetLevels(&s, 1.0, 0.0);
    CHECK(fabs(s.thump - 0.5) < 1e-9, "no thump %.3f after the gap", s.thump);

    /* Punch 0 is none. */
    xbox_HapticsInit(&s, RATE_USB, &flat);
    xbox_HapticsSetLevels(&s, 1.0, 1.0);
    CHECK(s.thump == 0.0, "punch 0 thumped");
}

/* ── 7. RECOMP_INPUT_HAPTICS_TUNE ───────────────────────────────────── */

static void test_tune(void)
{
    static const xbox_haptics_params def = XBOX_HAPTICS_PARAMS_DEFAULT;
    xbox_haptics_params p = def;

    CHECK(xbox_HapticsParseTune(&p, NULL) == 0 && !memcmp(&p, &def, sizeof p), "NULL changed something");
    CHECK(xbox_HapticsParseTune(&p, "") == 0 && !memcmp(&p, &def, sizeof p), "\"\" changed something");
    CHECK(xbox_HapticsParseTune(&p, "heavy=40:80; light=150:250 cross=0.2;punch=0 gain=0.8"
                                    "  heavy_amp=0.9;light_amp=0.5") == 0,
          "a good string did not read");
    CHECK(p.heavy_lo == 40 && p.heavy_hi == 80 && p.light_lo == 150 && p.light_hi == 250
          && p.cross == 0.2 && p.punch == 0.0 && p.gain == 0.8 && p.heavy_amp == 0.9
          && p.light_amp == 0.5, "values not taken");
    CHECK(xbox_HapticsParseTune(&p, "heavy=60") == 0 && p.heavy_lo == 60 && p.heavy_hi == 60,
          "one frequency for both");
    p = def;
    /* Bad entries are counted and leave their value alone; the good ones in
     * the same string are taken. */
    CHECK(xbox_HapticsParseTune(&p, "heavy=80:40;light=5:100;cross=2;punch=x;gain;wobble=1;"
                                    "light_amp=-1;gain=0.5") == 7,
          "bad entries not counted");
    CHECK(p.heavy_lo == def.heavy_lo && p.light_hi == def.light_hi && p.cross == def.cross
          && p.punch == def.punch && p.light_amp == def.light_amp && p.gain == 0.5,
          "a bad entry changed a value");
}

/* ── 8. the Bluetooth report around the frames ─────────────────────── */

static void test_report(void)
{
    /* The expected CRCs are zlib.crc32(b'\xa2' + report[:138]), worked out
     * with Python's zlib, not with the code under test. */
    static const uint8_t head[13] = { 0x32, 0x00, 0x91, 0x07, 0xFE, 0x00, 0x00, 0x00,
                                      0x00, 0xFF, 0x00, 0x92, 0x40 };
    static const uint8_t pcm12[12] = { 0x81, 0x9a, 0xb4, 0xcd, 0xe7, 0x00,
                                       0x19, 0x33, 0x4c, 0x66, 0x7f, 0x81 };
    float frames[2 * XBOX_DS5_BT_HAPTICS_FRAMES];
    uint8_t r[XBOX_DS5_BT_HAPTICS_SIZE];
    xbox_ds5_counters c = { 0, 0 };
    int zero_tail = 1;
    uint32_t crc;

    /* The CRC is zlib's: its check value, and the register SAxense starts
     * from (~0xEADA2D49) is the one after the header byte. */
    CHECK(xbox_Ds5Crc32(0, (const uint8_t *)"123456789", 9) == 0xCBF43926u, "crc32 check value");
    CHECK(xbox_Ds5Crc32(0, (const uint8_t *)"\xa2", 1) == 0xEADA2D49u, "crc32 of the header byte");

    /* Silence, a fresh stream. */
    memset(frames, 0, sizeof frames);
    xbox_Ds5BtHapticsReport(r, frames, &c);
    CHECK(!memcmp(r, head, sizeof head), "the head of a silent report");
    for (int i = 13; i < XBOX_DS5_BT_HAPTICS_CRC_AT; i++)
        zero_tail &= r[i] == 0;
    CHECK(zero_tail, "silence is zero bytes, and so is the padding");
    crc = (uint32_t)r[138] | (uint32_t)r[139] << 8 | (uint32_t)r[140] << 16 | (uint32_t)r[141] << 24;
    CHECK(crc == 0x26E20C96u, "silent report crc %08x", crc);
    CHECK(c.seq == 1 && c.counter == 1, "the counters moved to %u/%u", c.seq, c.counter);

    /* A pattern, the sequence at 5 and the counter at 200: -1, -0.8 .. 1 is
     * -127, -102, -76, -51, -25, 0 .. 127 (no ties to round). */
    for (int i = 0; i < 2 * XBOX_DS5_BT_HAPTICS_FRAMES; i++)
        frames[i] = (float)(i % 11 - 5) / 5.0f;
    c.seq = 5;
    c.counter = 200;
    xbox_Ds5BtHapticsReport(r, frames, &c);
    CHECK(r[1] == 0x50 && r[10] == 200, "seq byte %02x, counter %u", r[1], r[10]);
    CHECK(!memcmp(&r[XBOX_DS5_BT_HAPTICS_PCM_AT], pcm12, sizeof pcm12), "the samples as signed bytes");
    crc = (uint32_t)r[138] | (uint32_t)r[139] << 8 | (uint32_t)r[140] << 16 | (uint32_t)r[141] << 24;
    CHECK(crc == 0x97FBDD3Du, "pattern report crc %08x", crc);
    CHECK(crc == xbox_Ds5BtCrc(r, XBOX_DS5_BT_HAPTICS_CRC_AT), "the CRC helper disagrees");

    /* Both counters wrap: the sequence at 16, the counter at 256. */
    c.seq = 15;
    c.counter = 255;
    xbox_Ds5BtHapticsReport(r, frames, &c);
    CHECK(r[1] == 0xF0 && r[10] == 255 && c.seq == 0 && c.counter == 0, "the counters did not wrap");

    /* The sample: symmetric, clipped, NaN silence. */
    CHECK(xbox_Ds5Sample8(1.0f) == 127 && xbox_Ds5Sample8(-1.0f) == -127, "full scale");
    CHECK(xbox_Ds5Sample8(3.0f) == 127 && xbox_Ds5Sample8(-3.0f) == -127, "clipping");
    CHECK(xbox_Ds5Sample8(NAN) == 0 && xbox_Ds5Sample8(0.0f) == 0, "NaN or zero");
    CHECK(xbox_Ds5Sample8(0.5f) == -xbox_Ds5Sample8(-0.5f), "not symmetric");
}


/* ── the game's sound on the coils (haptics_sound.h) ── */

#define FEED_RATE 48000
#define DECIM_BT  16          /* 48 kHz feed, 3 kHz coils */
static float g_in[FEED_RATE][4];

/* One second of a sine of hz at amp on feed channel ch, the others silent. */
static void sine_in(int ch, double hz, double amp)
{
    memset(g_in, 0, sizeof g_in);
    for (int i = 0; i < FEED_RATE; i++)
        g_in[i][ch] = (float)(amp * sin(2.0 * 3.14159265358979323846 * hz * i / FEED_RATE));
}

/* That second through a fresh processor into g_buf (cleared), in blocks of a
 * Bluetooth report's 512 feed frames; the coil frames made. */
static int sound_run(int decim, double gain)
{
    xbox_haptics_sound hs;
    int out = 0;

    xbox_HapticsSoundInit(&hs, FEED_RATE, decim);
    memset(g_buf, 0, sizeof g_buf);
    for (int i = 0; i + 512 <= FEED_RATE; i += 512) {
        xbox_HapticsSoundProcess(&hs, (const float (*)[4])&g_in[i], 512, &g_buf[2 * out], gain);
        out += 512 / decim;
    }
    return out;
}

static void test_sound(void)
{
    xbox_haptics_sound hs;
    int n = sound_run(DECIM_BT, 1.0), half;
    double body_db, tex_db, op, r60, r2k, buzz, quiet;

    half = n / 2;
    /* Silence in, nothing added: what was there stays. */
    memset(g_in, 0, sizeof g_in);
    CHECK(n == 93 * 32 && peak(g_buf, 0, n, 0) == 0.0 && peak(g_buf, 0, n, 1) == 0.0,
          "silence made %d frames, peak %g", n, peak(g_buf, 0, n, 0));
    xbox_HapticsSoundInit(&hs, FEED_RATE, DECIM_BT);
    for (int i = 0; i < 64; i++)
        g_buf[i] = 0.25f;
    xbox_HapticsSoundProcess(&hs, (const float (*)[4])g_in, 512, g_buf, 1.0);
    CHECK(g_buf[0] == 0.25f && g_buf[63] == 0.25f, "the output was not added to");

    /* Body: an engine's 60 Hz passes as it is (the low-pass at 220 Hz), on
     * its own side, at SOUND_BODY_GAIN; 2 kHz does not. */
    sine_in(0, 60.0, 0.1);
    n = sound_run(DECIM_BT, 1.0);
    r60 = rms(g_buf, half, n - half, 0);
    CHECK(fabs(r60 - SOUND_BODY_GAIN * 0.1 / sqrt(2.0)) < 0.02 * SOUND_BODY_GAIN * 0.1,
          "60 Hz body: rms %.4f", r60);
    CHECK(rms(g_buf, half, n - half, 1) < 1e-6, "the left's body reached the right");
    sine_in(1, 2000.0, 0.1);
    n = sound_run(DECIM_BT, 1.0);
    r2k = rms(g_buf, half, n - half, 1);
    CHECK(r2k < 0.002 * r60, "2 kHz body passed: rms %.5f", r2k);
    /* The gain is a plain scale. */
    sine_in(0, 60.0, 0.1);
    n = sound_run(DECIM_BT, 2.0);
    CHECK(fabs(rms(g_buf, half, n - half, 0) - 2.0 * r60) < 1e-3 * r60, "gain 2 is not twice");
    /* USB: the same body at 48 kHz, every feed frame a coil frame. */
    n = sound_run(1, 1.0);
    CHECK(n == 93 * 512 && fabs(rms(g_buf, n / 2, n / 2, 0) - r60) < 0.02 * r60,
          "USB body: %d frames, rms %.4f", n, rms(g_buf, n / 2, n / 2, 0));

    /* Texture: a squeal's loudness as a low buzz on its side; a low tone on
     * the texture channels is not one (the high-pass at 350 Hz). */
    sine_in(2, 3000.0, 0.2);
    n = sound_run(DECIM_BT, 1.0);
    buzz = rms(g_buf, half, n - half, 0);
    CHECK(buzz > SOUND_TEXTURE_GAIN * 0.4 * 0.2 * 0.55 && buzz < SOUND_TEXTURE_GAIN * 0.4 * 0.2 * 1.05,
          "3 kHz texture: buzz rms %.4f", buzz);
    CHECK(rms(g_buf, half, n - half, 1) < 1e-6, "the texture crossed sides");
    CHECK(crossings(g_buf, half, n - half, 0) < 2 * 260 * (n - half) / (FEED_RATE / DECIM_BT),
          "the buzz is not low: %d crossings", crossings(g_buf, half, n - half, 0));
    sine_in(3, 60.0, 0.2);
    n = sound_run(DECIM_BT, 1.0);
    quiet = rms(g_buf, half, n - half, 1);
    CHECK(quiet < 0.1 * buzz, "60 Hz on the texture made a buzz: rms %.4f", quiet);

    /* The statistics: the body's RMS and the texture's loudest, before the
     * gains, then afresh. */
    xbox_HapticsSoundInit(&hs, FEED_RATE, DECIM_BT);
    sine_in(0, 60.0, 0.5);
    for (int i = 0; i < FEED_RATE; i += 512)
        xbox_HapticsSoundProcess(&hs, (const float (*)[4])&g_in[i], 512, g_buf, 1.0);
    xbox_HapticsSoundStats(&hs, &body_db, &tex_db, &op);
    /* Two sides, one of them silent: the mean square is half the sine's. */
    CHECK(fabs(body_db - 20.0 * log10(0.5 / sqrt(2.0)) + 3.01) < 0.5, "body %.2f dB", body_db);
    CHECK(tex_db < -150.0 && op > 0.5 * SOUND_BODY_GAIN * 0.5, "texture %.1f dB, out %.3f", tex_db, op);
    xbox_HapticsSoundStats(&hs, &body_db, &tex_db, &op);
    CHECK(body_db < -150.0 && op == 0.0, "the statistics did not start over");
}

/* ── the adaptive triggers (ds5_triggers.h) ── */

static xbox_ds5_trigger_in trig_in(float engine)
{
    xbox_ds5_trigger_in in;

    memset(&in, 0, sizeof in);
    in.engine = engine;
    in.engine_db = -20.0f;
    in.strength = 1.0;
    return in;
}

static int is_off(const uint8_t e[11])
{
    for (int i = 1; i < 11; i++)
        if (e[i])
            return 0;
    return e[0] == 0x05;
}

static void test_triggers(void)
{
    xbox_ds5_trigger_in in = trig_in(0.2f);
    xbox_ds5_triggers t, lo, hi, prev;
    uint8_t pl[DS5_TRIG_PAYLOAD];

    /* Off: muted, the setting at 0, the engine not heard. */
    in.muted = 1;
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    CHECK(is_off(t.right) && is_off(t.left), "muted: not off");
    in = trig_in(0.2f);
    in.strength = 0.0;
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    CHECK(is_off(t.right) && is_off(t.left), "strength 0: not off");
    in = trig_in(0.2f);
    in.engine_db = -80.0f;
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    CHECK(is_off(t.right) && is_off(t.left), "silent engine: not off");

    /* Resistance from the top, stiffer with the engine, in steps; the brake
     * firmer than the throttle. */
    in = trig_in(0.2f);
    xbox_Ds5TriggersPlan(&in, NULL, &lo);
    in = trig_in(1.0f);
    xbox_Ds5TriggersPlan(&in, NULL, &hi);
    CHECK(lo.right[0] == 0x01 && lo.right[1] == 0 && hi.right[0] == 0x01, "R2 is not a resistance");
    CHECK(lo.right[2] < hi.right[2] && lo.right[2] > 0, "R2 %d idle, %d flat out", lo.right[2], hi.right[2]);
    CHECK(hi.right[2] == (DS5_TRIG_R2_BASE + DS5_TRIG_R2_SPAN) / DS5_TRIG_STEP * DS5_TRIG_STEP,
          "R2 flat out %d", hi.right[2]);
    CHECK(lo.right[2] % DS5_TRIG_STEP == 0 && lo.left[2] % DS5_TRIG_STEP == 0, "not in steps");
    CHECK(lo.left[0] == 0x01 && lo.left[2] > lo.right[2] && hi.left[2] >= hi.right[2] - DS5_TRIG_STEP,
          "L2 %d/%d against R2 %d/%d", lo.left[2], hi.left[2], lo.right[2], hi.right[2]);
    /* The strength scales them: twice, and clamped to a byte. */
    in = trig_in(1.0f);
    in.strength = 2.0;
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    CHECK(t.right[2] == 240 && t.left[2] == 240, "strength 2: R2 %d L2 %d", t.right[2], t.left[2]);
    in.strength = 0.5;
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    CHECK(t.right[2] == 64, "strength 0.5: R2 %d", t.right[2]);

    /* The boost: R2 buzzes at DS5_TRIG_BOOST_HZ, L2 stays a resistance;
     * between _OFF and _ON a buzz goes on and none starts. */
    in = trig_in(0.8f);
    in.boost = 0.9f;
    xbox_Ds5TriggersPlan(&in, NULL, &prev);
    CHECK(prev.right[0] == 0x06 && prev.right[1] == DS5_TRIG_BOOST_HZ && prev.right[2] > 0
          && prev.left[0] == 0x01, "boost: R2 %02x %d, L2 %02x", prev.right[0], prev.right[1], prev.left[0]);
    in.boost = 0.3f;
    xbox_Ds5TriggersPlan(&in, &prev, &t);
    CHECK(t.right[0] == 0x06, "the boost's buzz ended above its _OFF");
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    CHECK(t.right[0] == 0x01, "a buzz started under its _ON");
    in.boost = 0.1f;
    xbox_Ds5TriggersPlan(&in, &prev, &t);
    CHECK(t.right[0] == 0x01, "the boost's buzz went on under its _OFF");

    /* Skids: L2 judders only while it is pressed. */
    in = trig_in(0.8f);
    in.skid = 0.9f;
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    CHECK(t.left[0] == 0x01, "L2 judders with the brake up");
    in.brake = 0.8f;
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    CHECK(t.left[0] == 0x06 && t.left[1] == DS5_TRIG_SKID_HZ && t.right[0] == 0x01,
          "braking in a skid: L2 %02x %d", t.left[0], t.left[1]);

    /* An impact: both knock, alike. */
    in = trig_in(0.8f);
    in.impact = 0.9f;
    in.boost = 0.9f;
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    CHECK(t.right[0] == 0x06 && t.right[1] == DS5_TRIG_IMPACT_HZ && !memcmp(t.right, t.left, 11),
          "impact: R2 %02x %d", t.right[0], t.right[1]);

    /* The payload: SDL's DS5EffectsState_t with only the two triggers'
     * bits and blocks. */
    in = trig_in(0.5f);
    in.boost = 0.9f;
    xbox_Ds5TriggersPlan(&in, NULL, &t);
    xbox_Ds5TriggersPayload(&t, pl);
    CHECK(pl[0] == 0x0C && pl[1] == 0, "enable bits %02x %02x", pl[0], pl[1]);
    CHECK(!memcmp(&pl[10], t.right, 11) && !memcmp(&pl[21], t.left, 11), "the blocks are misplaced");
    {
        int zero = 1;
        for (int i = 2; i < 10; i++) zero &= pl[i] == 0;
        for (int i = 32; i < DS5_TRIG_PAYLOAD; i++) zero &= pl[i] == 0;
        CHECK(zero, "the payload sets more than the triggers");
    }
    xbox_Ds5TriggersOff(&t);
    CHECK(is_off(t.right) && is_off(t.left), "Off is not off");
}

int main(void)
{
    test_silence();
    test_bounded();
    test_frequency_and_sides();
    test_loudness();
    test_no_click();
    test_punch();
    test_tune();
    test_report();
    test_sound();
    test_triggers();
    printf("input_haptics: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
