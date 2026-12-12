/**
 * haptics_synth -- see haptics_synth.h.
 */
#include "haptics_synth.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TWO_PI 6.283185307179586

/* NaN is 0 too: a level is never what makes the output blow up. */
static double clamp01(double v)
{
    return v > 0.0 ? (v < 1.0 ? v : 1.0) : 0.0;
}

/* The share of the way a one-pole follower goes in one sample, for a time
 * constant of ms. */
static double follow(double rate, double ms)
{
    return 1.0 - exp(-1000.0 / (rate * ms));
}

void xbox_HapticsInit(xbox_haptics_synth *s, double rate, const xbox_haptics_params *p)
{
    static const xbox_haptics_params def = XBOX_HAPTICS_PARAMS_DEFAULT;

    memset(s, 0, sizeof *s);
    s->rate = rate >= 100.0 ? rate : 100.0;
    s->p = p ? *p : def;
    s->att = follow(s->rate, XBOX_HAPTICS_ATTACK_MS);
    s->rel = follow(s->rate, XBOX_HAPTICS_RELEASE_MS);
    s->decay = exp(-1000.0 / (s->rate * XBOX_HAPTICS_THUMP_MS));
}

void xbox_HapticsSetLevels(xbox_haptics_synth *s, double heavy, double light)
{
    double want[2], rise = 0.0;

    want[0] = clamp01(heavy);
    want[1] = clamp01(light);
    for (int i = 0; i < 2; i++) {
        /* Over what is playing, not over what was asked last: a level
         * stepped up a little at a time (an engine) never thumps. */
        double r = want[i] - s->level[i];
        if (r > rise)
            rise = r;
        s->target[i] = want[i];
    }
    if (rise >= XBOX_HAPTICS_PUNCH_RISE && s->gap <= 0 && s->p.punch > 0.0) {
        /* A thump starts at zero. One from before is at most e^-6 of its
         * start by now (the gap is six of its time constants): no step. */
        s->thump = s->p.punch * rise;
        s->thump_phase = 0.0;
        s->gap = (long)(s->rate * XBOX_HAPTICS_THUMP_GAP_MS / 1000.0);
    }
}

/* A cycle of the oscillator at phase ph (0..1). */
static double shape(double ph)
{
    double x = TWO_PI * ph;
    return sin(x) + XBOX_HAPTICS_H2 * sin(2.0 * x);
}

/* Linear to the knee, then bent towards 1 with the same slope at the knee. */
double xbox_HapticsSoftClip(double x)
{
    const double k = XBOX_HAPTICS_KNEE;
    double a = fabs(x);

    if (a <= k)
        return x;
    a = k + (1.0 - k) * tanh((a - k) / (1.0 - k));
    return x < 0.0 ? -a : a;
}

static void render(xbox_haptics_synth *s, float *out, int frames, int clip);

void xbox_HapticsRender(xbox_haptics_synth *s, float *out, int frames)
{
    render(s, out, frames, 1);
}

void xbox_HapticsRenderRaw(xbox_haptics_synth *s, float *out, int frames)
{
    render(s, out, frames, 0);
}

static void render(xbox_haptics_synth *s, float *out, int frames, int clip)
{
    const xbox_haptics_params *p = &s->p;
    const double lo[2] = { p->heavy_lo, p->light_lo };
    const double hi[2] = { p->heavy_hi, p->light_hi };
    const double amp[2] = { clamp01(p->heavy_amp), clamp01(p->light_amp) };
    const double gain = clamp01(p->gain), cross = clamp01(p->cross);

    for (int n = 0; n < frames; n++) {
        double w[2], t = 0.0, l, r;

        for (int i = 0; i < 2; i++) {
            double d = s->target[i] - s->level[i];

            s->level[i] += d * (d > 0.0 ? s->att : s->rel);
            if (s->target[i] == 0.0 && s->level[i] < XBOX_HAPTICS_FLOOR)
                s->level[i] = 0.0;
            w[i] = 0.0;
            if (s->level[i] > 0.0) {
                double f = lo[i] + (hi[i] - lo[i]) * s->level[i];
                s->phase[i] += f / s->rate;
                s->phase[i] -= floor(s->phase[i]);
                w[i] = amp[i] * s->level[i] * shape(s->phase[i]);
            }
        }
        if (s->thump > 0.0) {
            t = s->thump * sin(TWO_PI * s->thump_phase);
            s->thump_phase += XBOX_HAPTICS_THUMP_HZ / s->rate;
            s->thump_phase -= floor(s->thump_phase);
            s->thump *= s->decay;
            if (s->thump < XBOX_HAPTICS_FLOOR)
                s->thump = 0.0;
        }
        if (s->gap > 0)
            s->gap--;
        l = w[0] + cross * w[1] + t;
        r = w[1] + cross * w[0] + t;
        if (clip) {
            out[2 * n]     = (float)(gain * xbox_HapticsSoftClip(l));
            out[2 * n + 1] = (float)(gain * xbox_HapticsSoftClip(r));
        } else {
            out[2 * n]     = (float)(gain * l);
            out[2 * n + 1] = (float)(gain * r);
        }
    }
}

int xbox_HapticsIdle(const xbox_haptics_synth *s)
{
    return s->target[0] == 0.0 && s->target[1] == 0.0
        && s->level[0] == 0.0 && s->level[1] == 0.0 && s->thump == 0.0;
}

/* One entry of the tune string; 1 when it read. */
static int tune_entry(xbox_haptics_params *p, const char *k, const char *v)
{
    char *end;
    double a, b;

    if (!strcmp(k, "heavy") || !strcmp(k, "light")) {
        /* LO:HI, or one value for both (a frequency that does not move). */
        a = strtod(v, &end);
        if (end == v)
            return 0;
        b = a;
        if (*end == ':') {
            const char *v2 = end + 1;
            b = strtod(v2, &end);
            if (end == v2)
                return 0;
        }
        if (*end || !(a >= 10.0 && b <= 1000.0 && a <= b))
            return 0;
        if (k[0] == 'h') {
            p->heavy_lo = a;
            p->heavy_hi = b;
        } else {
            p->light_lo = a;
            p->light_hi = b;
        }
        return 1;
    }
    a = strtod(v, &end);
    if (end == v || *end || !(a >= 0.0 && a <= 1.0))
        return 0;
    if (!strcmp(k, "heavy_amp"))
        p->heavy_amp = a;
    else if (!strcmp(k, "light_amp"))
        p->light_amp = a;
    else if (!strcmp(k, "cross"))
        p->cross = a;
    else if (!strcmp(k, "punch"))
        p->punch = a;
    else if (!strcmp(k, "gain"))
        p->gain = a;
    else
        return 0;
    return 1;
}

static int tune_sep(char c)
{
    return c == ';' || c == ' ' || c == '\t';
}

int xbox_HapticsParseTune(xbox_haptics_params *p, const char *text)
{
    int bad = 0;
    const char *c = text;

    if (!c)
        return 0;
    for (;;) {
        char key[16], val[48];
        size_t kn = 0, vn = 0;

        while (tune_sep(*c))
            c++;
        if (!*c)
            break;
        while (*c && *c != '=' && !tune_sep(*c)) {
            if (kn < sizeof key - 1)
                key[kn++] = *c;
            c++;
        }
        key[kn] = '\0';
        if (*c != '=') {
            bad++;
            continue;
        }
        c++;
        while (*c && !tune_sep(*c)) {
            if (vn < sizeof val - 1)
                val[vn++] = *c;
            c++;
        }
        val[vn] = '\0';
        if (!tune_entry(p, key, val))
            bad++;
    }
    return bad;
}
