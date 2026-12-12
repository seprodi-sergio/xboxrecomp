/**
 * haptics_sound -- see haptics_sound.h.
 */
#include "haptics_sound.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265358979323846

/* The audio cookbook's second-order sections (R. Bristow-Johnson). */
static void biquad(hs_biquad *q, double rate, double hz, double qf, int high)
{
    double w = 2.0 * PI * hz / rate, c = cos(w), al = sin(w) / (2.0 * qf);
    double a0 = 1.0 + al;

    if (high) {
        q->b0 = (1.0 + c) / 2.0 / a0;
        q->b1 = -(1.0 + c) / a0;
    } else {
        q->b0 = (1.0 - c) / 2.0 / a0;
        q->b1 = (1.0 - c) / a0;
    }
    q->b2 = q->b0;
    q->a1 = -2.0 * c / a0;
    q->a2 = (1.0 - al) / a0;
    q->z1 = q->z2 = 0.0;
}

static double step(hs_biquad *q, double x)
{
    double y = q->b0 * x + q->z1;

    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

static double white(uint32_t *s)
{
    uint32_t x = *s;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return (double)x / 2147483648.0 - 1.0;          /* -1..1 */
}

void xbox_HapticsSoundInit(xbox_haptics_sound *s, double rate, int decim)
{
    hs_biquad probe;
    uint32_t seed = 0x2545F491u;
    double out_rate, sq = 0.0;

    memset(s, 0, sizeof *s);
    s->rate = rate > 1000.0 ? rate : 48000.0;
    s->decim = decim >= 1 ? decim : 1;
    out_rate = s->rate / s->decim;
    for (int side = 0; side < 2; side++) {
        /* Fourth-order Butterworth: two sections, Q 0.541 and 1.307. */
        biquad(&s->body[0][side], s->rate, SOUND_BODY_HZ, 0.5411961001461970, 0);
        biquad(&s->body[1][side], s->rate, SOUND_BODY_HZ, 1.3065629648763766, 0);
        biquad(&s->tex_hp[side], s->rate, SOUND_TEXTURE_HP_HZ, 0.7071067811865476, 1);
        biquad(&s->noise_lp[side], out_rate, SOUND_NOISE_HZ, 0.7071067811865476, 0);
    }
    s->env_att = 1.0 - exp(-1000.0 / (s->rate * SOUND_ENV_ATTACK_MS));
    s->env_rel = 1.0 - exp(-1000.0 / (s->rate * SOUND_ENV_RELEASE_MS));
    /* The buzz's RMS at 0.4, whatever the coils' rate makes of the filter:
     * measured on the same noise, not worked out. */
    probe = s->noise_lp[0];
    for (int i = 0; i < 8192; i++) {
        double y = step(&probe, white(&seed));
        if (i >= 1024)
            sq += y * y;
    }
    s->noise_norm = sq > 0.0 ? 0.4 / sqrt(sq / (8192 - 1024)) : 0.0;
    s->seed = 0x9E3779B9u;
}

void xbox_HapticsSoundProcess(xbox_haptics_sound *s, const float (*in)[4], int n,
                              float *out, double gain)
{
    const int room = n / s->decim;
    double body[2] = { 0.0, 0.0 };
    int k = 0;

    for (int i = 0; i < n; i++) {
        for (int side = 0; side < 2; side++) {
            double y = step(&s->body[0][side], in[i][side]);
            double h = fabs(step(&s->tex_hp[side], in[i][2 + side]));

            y = step(&s->body[1][side], y);
            body[side] = y;
            s->env[side] += (h - s->env[side]) * (h > s->env[side] ? s->env_att : s->env_rel);
            s->st_body_sq += y * y;
            if (s->env[side] > s->st_env_max)
                s->st_env_max = s->env[side];
        }
        s->st_n++;
        if (++s->phase < s->decim)
            continue;
        s->phase = 0;
        if (k >= room)
            continue;                   /* a block that was not a multiple of decim */
        for (int side = 0; side < 2; side++) {
            double buzz = step(&s->noise_lp[side], white(&s->seed)) * s->noise_norm;
            double v = gain * (SOUND_BODY_GAIN * body[side]
                               + SOUND_TEXTURE_GAIN * s->env[side] * buzz);
            out[2 * k + side] += (float)v;
            if (fabs(v) > s->st_out_max)
                s->st_out_max = fabs(v);
        }
        k++;
    }
}

void xbox_HapticsSoundStats(xbox_haptics_sound *s, double *body_db, double *texture_db,
                            double *out_peak)
{
    double ms = s->st_n ? s->st_body_sq / (2.0 * (double)s->st_n) : 0.0;

    if (body_db)
        *body_db = ms > 1e-20 ? 10.0 * log10(ms) : -200.0;
    if (texture_db)
        *texture_db = s->st_env_max > 1e-10 ? 20.0 * log10(s->st_env_max) : -200.0;
    if (out_peak)
        *out_peak = s->st_out_max;
    s->st_body_sq = s->st_env_max = s->st_out_max = 0.0;
    s->st_n = 0;
}
