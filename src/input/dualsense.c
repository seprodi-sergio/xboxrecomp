/**
 * dualsense -- see dualsense.h.
 */
#include "dualsense.h"
#include "dualsense_report.h"
#include "haptics_synth.h"
#include "haptics_sound.h"
#include "haptic_feed.h"
#include "input_backend.h"          /* XBOX_RUMBLE_EFFECT_MS, xbox_InputRumbleMuted */
#include "input_map.h"              /* xbox_InputHapticsSound */
#include "recomp_env.h"
#include "../platform/xr_log.h"     /* the print gate (also force-included) */

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct xbox_ds5 {
    int          usb;               /* 0: Bluetooth reports, 1: the sound card */
    SDL_atomic_t heavy, light;      /* host levels, 0..65535 */
    SDL_atomic_t stamp;             /* SDL_GetTicks when they were last given */
    SDL_atomic_t quit;              /* Bluetooth: the stream is to end */
    SDL_atomic_t waiting;           /* Bluetooth: the thread waits for a level */
    SDL_sem     *wake;
    SDL_Thread  *thread;
    SDL_hid_device *dev;
    int          hid_init;
    SDL_AudioDeviceID audio;
    int          channels;
    xbox_haptics_params params;
    /* The stream's own (the thread's, or the audio callback's). */
    xbox_haptics_synth synth;
    unsigned     fed[2];            /* the levels the synth was given last */
    /* The game's sound (haptics_sound.h), the stream's own too. */
    xbox_haptics_sound sound;
    haptic_feed_reader reader;
    int          decim;             /* feed frames a coil frame; 0: no sound here */
    int          want;              /* this pad holds a want on the feed */
    int          diag;              /* USB: RECOMP_LOG_DIAG (the callback's) */
    Uint32       stats_at;          /* the last diagnostics line */
    char         name[96];          /* the pad, for the log */
    /* Tests: the reports' way out in place of the device. */
    int        (*test_write)(void *ctx, const unsigned char *r, size_t n);
    void        *test_ctx;
};

/* The levels as they stand for the stream: the last ones given, or silence
 * once nobody has given them for XBOX_RUMBLE_EFFECT_MS (input_core.c gives a
 * held level again every XBOX_RUMBLE_REFRESH_MS; a pad poll that hangs, or a
 * title that is gone, falls silent here as SDL's rumble does). */
static void current(xbox_ds5 *h, unsigned *heavy, unsigned *light)
{
    *heavy = (unsigned)SDL_AtomicGet(&h->heavy);
    *light = (unsigned)SDL_AtomicGet(&h->light);
    if ((*heavy | *light)
            && (Uint32)(SDL_GetTicks() - (Uint32)SDL_AtomicGet(&h->stamp)) > XBOX_RUMBLE_EFFECT_MS)
        *heavy = *light = 0;
}

/* The synth takes a level only when it changes: a sudden rise is measured
 * against what plays (haptics_synth.h), once. */
static void feed(xbox_ds5 *h, unsigned heavy, unsigned light)
{
    if (heavy == h->fed[0] && light == h->fed[1])
        return;
    xbox_HapticsSetLevels(&h->synth, heavy / 65535.0, light / 65535.0);
    h->fed[0] = heavy;
    h->fed[1] = light;
}

void xbox_Ds5Levels(xbox_ds5 *h, unsigned heavy, unsigned light)
{
    if (!h)
        return;
    SDL_AtomicSet(&h->heavy, (int)(heavy > 65535u ? 65535u : heavy));
    SDL_AtomicSet(&h->light, (int)(light > 65535u ? 65535u : light));
    SDL_AtomicSet(&h->stamp, (int)SDL_GetTicks());
    /* After the levels: a thread that saw silence and is about to wait looks
     * at them once more first (bt_thread), so no level is missed. */
    if ((heavy | light) && h->wake && SDL_AtomicGet(&h->waiting))
        SDL_SemPost(h->wake);
}

const char *xbox_Ds5Link(const xbox_ds5 *h)
{
    return h && h->usb ? "USB" : "Bluetooth";
}

/* ── the game's sound ──────────────────────────────────────────────────── */

/* Feed frames read at once: a Bluetooth report's (32 x 16), a USB block's. */
#define DS5_FEED_BLOCK 512

/* The game's sound for the next block: its strength now (the setting; 0
 * while rumble is muted). The feed is wanted while the setting is above 0,
 * so the APU sums it only then. The stream's thread. */
static double sound_gain(xbox_ds5 *h)
{
    double g = h->decim ? xbox_InputHapticsSound() : 0.0;
    int want = g > 0.0;

    if (want != h->want) {
        haptic_feed_want(want ? 1 : -1);
        h->want = want;
        h->reader.primed = 0;
    }
    return want && !xbox_InputRumbleMuted() ? g : 0.0;
}

static void sound_release(xbox_ds5 *h)
{
    if (h->want) {
        haptic_feed_want(-1);
        h->want = 0;
    }
}

/* One block of the coils, n frames at the stream's rate, left and right
 * interleaved: the rumble's waveform and, at gain, the game's sound (its
 * frames read from the feed), clipped as one. Returns 1 when the block has
 * something to play. */
static int render_block(xbox_ds5 *h, float *out, int n, double gain)
{
    float in[DS5_FEED_BLOCK][HAPTIC_FEED_CH], snd[2 * DS5_FEED_BLOCK];
    int synth = !xbox_HapticsIdle(&h->synth), m = n * h->decim;
    double peak = 0.0;

    if (gain <= 0.0 || m > DS5_FEED_BLOCK) {
        xbox_HapticsRender(&h->synth, out, n);
        return synth;
    }
    xbox_HapticsRenderRaw(&h->synth, out, n);
    haptic_feed_read(&h->reader, in, m);
    memset(snd, 0, sizeof(float) * 2 * (size_t)n);
    xbox_HapticsSoundProcess(&h->sound, (const float (*)[4])in, m, snd, gain);
    for (int i = 0; i < 2 * n; i++) {
        double a = fabs(snd[i]);
        if (a > peak)
            peak = a;
        out[i] = (float)xbox_HapticsSoftClip((double)out[i] + snd[i]);
    }
    return synth || peak >= DS5_SOUND_QUIET;
}

/* RECOMP_LOG_DIAG: once a second while the sound plays, what it is made of. */
static void sound_stats(xbox_ds5 *h, int diag)
{
    double body, tex, peak;
    float lv[HAPTIC_ROLES], db[HAPTIC_ROLES];
    Uint32 now = SDL_GetTicks();

    if (!diag || !h->want || now - h->stats_at < 1000)
        return;
    h->stats_at = now;
    xbox_HapticsSoundStats(&h->sound, &body, &tex, &peak);
    haptic_feed_roles(lv, db);
    fprintf(stderr, "  [HAPTICS] %s: sound body %.0f dB, texture %.0f dB, out %.2f; "
            "engine %.2f (%.0f dB), boost %.2f, skid %.2f, impact %.2f; feed short %u, restarts %u\n",
            h->name, body, tex, peak, lv[HAPTIC_ROLE_ENGINE], db[HAPTIC_ROLE_ENGINE],
            lv[HAPTIC_ROLE_BOOST], lv[HAPTIC_ROLE_SKID], lv[HAPTIC_ROLE_IMPACT],
            (unsigned)h->reader.under, (unsigned)h->reader.resync);
}

/* ── Bluetooth: report 0x32 every 32/3000 s ────────────────────────────── */

static int SDLCALL bt_thread(void *arg)
{
    xbox_ds5 *h = arg;
    const double freq = (double)SDL_GetPerformanceFrequency();
    const double period = freq * XBOX_DS5_BT_HAPTICS_FRAMES / XBOX_DS5_BT_HAPTICS_RATE;
    const int diag = recomp_env(RENV_INPUT_DIAG) != NULL;
    float frames[2 * XBOX_DS5_BT_HAPTICS_FRAMES];
    uint8_t r[XBOX_DS5_BT_HAPTICS_SIZE];
    xbox_ds5_counters ctr = { 0, 0 };
    double next = 0.0;
    /* ticking: the 32/3000 s grid runs (blocks are made); streaming: they
     * are sent. The grid runs without sending while the game's sound may
     * start a stream: its frames are read in step, and a block with
     * something in it starts one. */
    int ticking = 0, streaming = 0, quiet = 0, tail = 0, fails = 0, dead = 0;
    unsigned long sent = 0, late = 0;
    Uint32 quiet_since = 0, still_since = 0;
    uint64_t seen = 0;

    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
    for (;;) {
        int quit = SDL_AtomicGet(&h->quit), audible;
        unsigned hv, lt;
        double sg;

        current(h, &hv, &lt);
        if (quit || dead)
            hv = lt = 0;
        feed(h, hv, lt);
        sg = quit || dead ? 0.0 : sound_gain(h);

        if (!ticking) {
            int moving = 0;
            if (quit)
                break;
            if (sg > 0.0) {
                uint64_t w = haptic_feed_position();
                moving = w != seen;
                seen = w;
            }
            if (dead || (!(hv | lt) && !moving)) {
                /* Nothing to play: wait for a level (or the end); with the
                 * game's sound on, look at the feed again before long. */
                SDL_AtomicSet(&h->waiting, 1);
                current(h, &hv, &lt);
                if (dead || (!(hv | lt) && !SDL_AtomicGet(&h->quit)))
                    SDL_SemWaitTimeout(h->wake, sg > 0.0 ? DS5_LISTEN_MS : 100);
                SDL_AtomicSet(&h->waiting, 0);
                continue;
            }
            ticking = 1;
            still_since = SDL_GetTicks();
            h->reader.primed = 0;       /* from a short way behind the writer */
            next = (double)SDL_GetPerformanceCounter();
        }

        audible = render_block(h, frames, XBOX_DS5_BT_HAPTICS_FRAMES, sg);
        if (!streaming && audible && !quit) {
            streaming = 1;
            quiet = tail = 0;
            if (diag)
                fprintf(stderr, "  [HAPTICS] %s: stream on\n", h->name);
        }
        if (streaming) {
            xbox_Ds5BtHapticsReport(r, frames, &ctr);
            /* Windows pads a write to the longest output report (547 bytes
             * over Bluetooth) and answers with that length: only < 0 is a
             * failure. */
            if ((h->test_write ? h->test_write(h->test_ctx, r, sizeof r)
                               : SDL_hid_write(h->dev, r, sizeof r)) < 0) {
                if (++fails == DS5_WRITE_FAILS) {
                    const char *e = SDL_GetError();
                    XR_NOTICE("[INPUT] %s: HD haptics stopped, the controller takes no more reports%s%s%s\n",
                              h->name, *e ? " (" : "", e, *e ? ")" : "");
                    dead = 1;
                    streaming = ticking = 0;
                    sound_release(h);
                    continue;
                }
            } else {
                fails = 0;
                sent++;
            }

            /* The end of a stream: silent for DS5_IDLE_MS (the silent
             * reports sent meanwhile leave the pad's own buffer silent). At
             * the end of all, the fall plays out first, DS5_END_REPORTS at
             * most. */
            if (quit) {
                if (!audible || ++tail >= DS5_END_REPORTS) {
                    streaming = ticking = 0;
                    continue;
                }
            } else if (!audible) {
                if (!quiet) {
                    quiet = 1;
                    quiet_since = SDL_GetTicks();
                }
                if (SDL_GetTicks() - quiet_since >= DS5_IDLE_MS) {
                    streaming = 0;
                    if (diag)
                        fprintf(stderr, "  [HAPTICS] %s: stream off (%lu reports, %lu late)\n",
                                h->name, sent, late);
                }
            } else {
                quiet = 0;
            }
        }
        if (!streaming) {
            /* Not sending: the grid runs on only while the game's sound may
             * start a stream, that is while it is on and the feed moves
             * (a game whose sound stopped is looked at again later). */
            uint64_t w = haptic_feed_position();
            if (w != seen) {
                seen = w;
                still_since = SDL_GetTicks();
            }
            if (quit || sg <= 0.0 || SDL_GetTicks() - still_since > 4 * DS5_LISTEN_MS) {
                ticking = 0;
                continue;
            }
        }
        sound_stats(h, diag);

        /* The next block's time, on the grid from the first: the average
         * stays 93.75 a second whatever SDL_Delay rounds to. A block more
         * than two periods late (a write that stalled) starts the grid
         * again: the time lost is dropped, not caught up in a burst. */
        next += period;
        {
            double now = (double)SDL_GetPerformanceCounter(), ahead = next - now;
            if (ahead < -2.0 * period) {
                next = now;
                late++;
            } else if (ahead > 0.0) {
                Uint32 ms = (Uint32)(ahead * 1000.0 / freq);
                if (ms)
                    SDL_Delay(ms);
            }
        }
    }
    sound_release(h);
    return 0;
}

/* The stream's waiting and its thread, once its way out is there. */
static int bt_start(xbox_ds5 *h, char *why, size_t n)
{
    h->wake = SDL_CreateSemaphore(0);
    if (!h->wake) {
        snprintf(why, n, "SDL_CreateSemaphore: %s", SDL_GetError());
        return 0;
    }
    xbox_HapticsInit(&h->synth, XBOX_DS5_BT_HAPTICS_RATE, &h->params);
    h->decim = HAPTIC_FEED_RATE / XBOX_DS5_BT_HAPTICS_RATE;
    xbox_HapticsSoundInit(&h->sound, HAPTIC_FEED_RATE, h->decim);
    h->thread = SDL_CreateThread(bt_thread, "ds5-haptics", h);
    if (!h->thread) {
        snprintf(why, n, "SDL_CreateThread: %s", SDL_GetError());
        return 0;
    }
    return 1;
}

static int bt_open(xbox_ds5 *h, SDL_GameController *c, char *why, size_t n)
{
#if SDL_VERSION_ATLEAST(2, 24, 0)
    const char *p = SDL_GameControllerPath(c);
#else
    const char *p = NULL;
    (void)c;
#endif
    char path[512];

    if (!p || !*p) {
        snprintf(why, n, "SDL gives no device path for it");
        return 0;
    }
    /* Copied at once: SDL may free its string when the device goes. */
    snprintf(path, sizeof path, "%s", p);
    if (SDL_hid_init() != 0) {
        snprintf(why, n, "SDL_hid_init: %s", SDL_GetError());
        return 0;
    }
    h->hid_init = 1;
    h->dev = SDL_hid_open_path(path, 0);
    if (!h->dev) {
        snprintf(why, n, "cannot open %s: %s", path, SDL_GetError());
        return 0;
    }
    return bt_start(h, why, n);
}

/* ── USB: the pad's sound card, channels 3 and 4 ───────────────────────── */

static void SDLCALL usb_callback(void *ud, Uint8 *stream, int len)
{
    xbox_ds5 *h = ud;
    float *out = (float *)stream, buf[2 * DS5_USB_FRAMES];
    int ch = h->channels, frames = len / (int)(sizeof(float) * (size_t)ch);
    unsigned hv, lt;
    double sg;

    memset(stream, 0, (size_t)len);
    current(h, &hv, &lt);
    feed(h, hv, lt);
    sg = sound_gain(h);
    if (!(hv | lt) && xbox_HapticsIdle(&h->synth) && sg <= 0.0)
        return;
    while (frames > 0) {
        int k = frames < DS5_USB_FRAMES ? frames : DS5_USB_FRAMES;
        render_block(h, buf, k, sg);
        for (int i = 0; i < k; i++, out += ch) {
            out[2] = buf[2 * i];        /* left coil */
            out[3] = buf[2 * i + 1];    /* right coil */
        }
        frames -= k;
    }
    sound_stats(h, h->diag);
}

/* A sound card that is a DualSense (or a DualShock 4: the same name on
 * Windows, which is why there must be one only). */
static int ds5_card(const char *name)
{
    static const char *const marks[] = { "dualsense", "wireless controller" };
    char low[256];
    size_t i;

    for (i = 0; name[i] && i < sizeof low - 1; i++)
        low[i] = (char)tolower((unsigned char)name[i]);
    low[i] = '\0';
    for (i = 0; i < sizeof marks / sizeof marks[0]; i++)
        if (strstr(low, marks[i]))
            return 1;
    return 0;
}

static int usb_open(xbox_ds5 *h, char *why, size_t n)
{
    SDL_AudioSpec want, have;
    char card[256] = "";
    int found = -1, matches = 0, count;

    /* SDL's audio as the game's sound left it, or brought up here and left up
     * for good: the game's sound (apu_sdl2.c) takes a subsystem it finds up
     * as it is, so a pad unplugged must not take it down under the game. The
     * pads open before the game's threads run (fb_present_sdl.c), so this is
     * never at the same time as the game's own start of it. */
    if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        snprintf(why, n, "no sound: %s", SDL_GetError());
        return 0;
    }
    count = SDL_GetNumAudioDevices(0);
    for (int i = 0; i < count; i++) {
        const char *nm = SDL_GetAudioDeviceName(i, 0);
        if (nm && ds5_card(nm)) {
            if (!matches++)
                snprintf(card, sizeof card, "%s", nm);
            found = i;
        }
    }
    if (!matches) {
        snprintf(why, n, "USB, but no DualSense sound card (is the controller's audio device enabled?)");
        return 0;
    }
    if (matches > 1) {
        snprintf(why, n, "USB, and %d controller sound cards: which one is this controller's is not known",
                 matches);
        return 0;
    }
#if SDL_VERSION_ATLEAST(2, 0, 16)
    {
        SDL_AudioSpec dev;
        if (SDL_GetAudioDeviceSpec(found, 0, &dev) == 0 && dev.channels > 0 && dev.channels < 4) {
            snprintf(why, n, "USB, but its sound card \"%s\" is set to %d channels: the haptics are "
                     "channels 3 and 4 (Windows: set the controller's speakers to Quadraphonic)",
                     card, dev.channels);
            return 0;
        }
    }
#else
    (void)found;
#endif
    SDL_zero(want);
    want.freq = DS5_USB_RATE;
    want.format = AUDIO_F32SYS;
    want.channels = 4;
    want.samples = DS5_USB_FRAMES;
    want.callback = usb_callback;
    want.userdata = h;
    /* The rate may move (the synth follows it); the channels may not: four
     * converted to two would play the coils on the speaker. */
    h->audio = SDL_OpenAudioDevice(card, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (!h->audio) {
        snprintf(why, n, "cannot open its sound card \"%s\": %s", card, SDL_GetError());
        return 0;
    }
    h->channels = have.channels >= 4 ? have.channels : 4;
    xbox_HapticsInit(&h->synth, have.freq > 0 ? have.freq : DS5_USB_RATE, &h->params);
    /* The game's sound at the card's rate when that is the feed's or a
     * whole part of it (a USB block is at most DS5_FEED_BLOCK feed frames). */
    if (have.freq > 0 && HAPTIC_FEED_RATE % have.freq == 0
            && DS5_USB_FRAMES * (HAPTIC_FEED_RATE / have.freq) <= DS5_FEED_BLOCK) {
        h->decim = HAPTIC_FEED_RATE / have.freq;
        xbox_HapticsSoundInit(&h->sound, HAPTIC_FEED_RATE, h->decim);
    } else {
        XR_NOTICE("[INPUT] %s: the game's sounds are not played on the coils at %d Hz\n",
                  h->name, have.freq);
    }
    h->diag = recomp_env(RENV_INPUT_DIAG) != NULL;
    snprintf(h->name + strlen(h->name), sizeof h->name - strlen(h->name), " (sound card \"%.40s\")", card);
    SDL_PauseAudioDevice(h->audio, 0);
    return 1;
}

/* ── open, close ───────────────────────────────────────────────────────── */

xbox_ds5 *xbox_Ds5Open(SDL_GameController *c, char *why, size_t n)
{
    static const xbox_haptics_params def = XBOX_HAPTICS_PARAMS_DEFAULT;
    static int tune_said;
    SDL_Joystick *j = c ? SDL_GameControllerGetJoystick(c) : NULL;
    const char *nm;
    xbox_ds5 *h;
    int ok, bad;

    if (!j || SDL_GameControllerGetType(c) != SDL_CONTROLLER_TYPE_PS5) {
        snprintf(why, n, "not a DualSense");
        return NULL;
    }
#if !SDL_VERSION_ATLEAST(2, 24, 0)
    /* The pad's device path and the GUID's driver byte came with 2.24. */
    snprintf(why, n, "this build's SDL is older than 2.24");
    return NULL;
#endif
    /* The GUID's driver byte: 'h' is SDL's HIDAPI driver, the one with a HID
     * device under the pad. */
    if (SDL_JoystickGetGUID(j).data[14] != 'h') {
        snprintf(why, n, "SDL reads it through another driver than its own (HIDAPI), with no device to write to");
        return NULL;
    }
    h = calloc(1, sizeof *h);
    if (!h) {
        snprintf(why, n, "out of memory");
        return NULL;
    }
    h->params = def;
    bad = xbox_HapticsParseTune(&h->params, recomp_env(RENV_INPUT_HAPTICS_TUNE));
    if (bad && !tune_said++)
        XR_NOTICE("[INPUT] RECOMP_INPUT_HAPTICS_TUNE: %d entr%s not read and left at the default\n",
                  bad, bad == 1 ? "y" : "ies");
    nm = SDL_GameControllerName(c);
    snprintf(h->name, sizeof h->name, "\"%s\"", nm ? nm : "DualSense");
    /* SDL's PS5 driver calls a pad on USB wired from the moment it opens,
     * and one on Bluetooth by its battery (SDL_hidapi_ps5.c); the GUID's bus
     * field says USB for both in SDL2. */
    h->usb = SDL_JoystickCurrentPowerLevel(j) == SDL_JOYSTICK_POWER_WIRED;
    ok = h->usb ? usb_open(h, why, n) : bt_open(h, c, why, n);
    if (ok)
        return h;
    xbox_Ds5Close(h);
    return NULL;
}

xbox_ds5 *xbox_Ds5OpenTest(int (*write)(void *ctx, const unsigned char *r, size_t n), void *ctx)
{
    static const xbox_haptics_params def = XBOX_HAPTICS_PARAMS_DEFAULT;
    char why[128];
    xbox_ds5 *h = calloc(1, sizeof *h);

    if (!h || !write) {
        free(h);
        return NULL;
    }
    h->params = def;
    h->test_write = write;
    h->test_ctx = ctx;
    snprintf(h->name, sizeof h->name, "\"test stream\"");
    if (bt_start(h, why, sizeof why))
        return h;
    xbox_Ds5Close(h);
    return NULL;
}

void xbox_Ds5Close(xbox_ds5 *h)
{
    if (!h)
        return;
    if (h->thread) {
        SDL_AtomicSet(&h->quit, 1);
        SDL_SemPost(h->wake);
        SDL_WaitThread(h->thread, NULL);
    }
    if (h->dev)
        SDL_hid_close(h->dev);
    if (h->hid_init)
        SDL_hid_exit();
    if (h->wake)
        SDL_DestroySemaphore(h->wake);
    if (h->audio)
        SDL_CloseAudioDevice(h->audio);
    sound_release(h);               /* the thread's or the callback's, now theirs no more */
    free(h);
}
