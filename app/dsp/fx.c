/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* murmur's DRIVE and CHORUS, on the cloud (the wet signal). Included by grain.c after echo.c (one unit).
 *
 * DRIVE (before the delay and the reverb, so they carry it):
 *   DRIVE  how hard: the cloud x 1 .. 40 into the shaper (BITS: how coarse)
 *   TYPE   SOFT (a smooth saturation), HARD (clipped), FOLD (a wavefolder: past full scale it folds back, again and
 *          again, brighter as it is pushed), BITS (fewer bits and a lower rate: a sample-and-hold crusher)
 *   TONE   a low-pass after it, dark (800 Hz) .. open (16 kHz)
 *   LEVEL  the driven sound against the clean, 0 .. all driven
 *
 * CHORUS (after the delay, before the reverb): two taps of the delay's own line (echo.c: it holds the cloud, and its
 * repeats going round), each 12 ms back give or take DEPTH (up to 8 ms), swept by one sine at RATE, the right a
 * quarter turn on from the left: a widening shimmer, no buffer of its own.
 *   RATE   0.05 .. 5 Hz     DEPTH  how far the taps sweep     MIX  how much of them is added */
#define DR_SOFT 0
#define DR_HARD 1
#define DR_FOLD 2
#define DR_BITS 3

typedef struct {
    float lp_l, lp_r;                                    /* TONE's low-pass */
    float hold_l, hold_r, hold_n;                        /* BITS: the held samples, and how long they have been */
    float ch_ph;                                         /* CHORUS's sweep, 0 .. 1 */
} fx_t;

static float fx_exp2(float y)                            /* 2^y, -24 < y < 24: whole and fraction */
{
    int32_t i = (int32_t)y - (y < 0.0f ? 1 : 0);
    float f = (y - (float)i) * 0.69314718f, m = 1.0f + f * (1.0f + f * (0.5f + f * (1.0f / 6.0f + f * (1.0f / 24.0f))));
    return i >= 0 ? m * (float)(1u << i) : m / (float)(1u << -i);
}

static void fx_init(fx_t *D)
{
    D->lp_l = D->lp_r = D->hold_l = D->hold_r = D->hold_n = 0.0f;
    D->ch_ph = 0.0f;
}

static inline float dr_shape(float x, uint32_t type)
{
    switch (type) {
    case DR_HARD:
        return x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x;
    case DR_FOLD: {                                      /* a triangle fold: -1 .. 1, period 4 */
        float t = (x + 1.0f) * 0.25f;
        t -= (float)(int32_t)t - (t < 0.0f && t != (float)(int32_t)t ? 1.0f : 0.0f);   /* (t mod 1) */
        return 4.0f * (t < 0.5f ? t : 1.0f - t) - 1.0f;
    }
    default:                                             /* SOFT: x / (1 + |x|), its slope 1 at 0 */
        return x / (1.0f + (x < 0.0f ? -x : x));
    }
}

/* DRIVE: l, r (+-1) in place. drive, tone, mix: 0..1 */
static void fx_drive(fx_t *D, float *l, float *r, uint32_t n, float drive, uint32_t type, float tone, float mix)
{
    float k = (800.0f + tone * tone * 15200.0f) * (6.2831853f / 44100.0f), g = 1.0f + 39.0f * drive * drive;
    uint32_t s;
    if (mix <= 0.0001f)
        return;
    k = k > 1.0f ? 1.0f : k;
    for (s = 0; s < n; s++) {
        float yl, yr;
        if (type == DR_BITS) {                           /* 12 .. 3 bits, held 1 .. 24 samples */
            float q = 2048.0f * fx_exp2(-9.0f * drive), hold = 1.0f + 23.0f * drive;
            if (++D->hold_n >= hold) {
                D->hold_n = 0.0f;
                D->hold_l = (float)(int32_t)(l[s] * q + (l[s] < 0.0f ? -0.5f : 0.5f)) / q;
                D->hold_r = (float)(int32_t)(r[s] * q + (r[s] < 0.0f ? -0.5f : 0.5f)) / q;
            }
            yl = D->hold_l;
            yr = D->hold_r;
        } else {
            float c = type == DR_HARD ? 0.5f : 0.6f;     /* (about as loud as clean, driven) */
            yl = dr_shape(l[s] * g, type) * c;
            yr = dr_shape(r[s] * g, type) * c;
        }
        D->lp_l += (yl - D->lp_l) * k;
        D->lp_r += (yr - D->lp_r) * k;
        l[s] += (D->lp_l - l[s]) * mix;
        r[s] += (D->lp_r - r[s]) * mix;
    }
}

/* CHORUS: taps of the delay's line E added to l, r. rate, depth, mix: 0..1 */
static void fx_chorus(fx_t *D, const ec_t *E, float *l, float *r, uint32_t n, float rate, float depth, float mix)
{
    float hz = 0.05f * fx_exp2(rate * 6.6439f), ph0 = D->ch_ph, ph1, sl0, sl1, sr0, sr1, base = 529.0f;
    float dep = depth * 353.0f, dry = 1.0f - 0.3f * mix;
    uint32_t s;
    ph1 = ph0 + hz * (float)n / 44100.0f;
    if (ph1 >= 1.0f)
        ph1 -= 1.0f;
    D->ch_ph = ph1;
    if (mix <= 0.0001f)
        return;
    sl0 = fl_sin(ph0 * 6.2831853f - 3.14159265f);        /* (the sweep at the chunk's ends, lines between) */
    sl1 = fl_sin(ph1 * 6.2831853f - 3.14159265f);
    sr0 = fl_sin(ph0 * 6.2831853f - 1.5707963f);
    sr1 = fl_sin(ph1 * 6.2831853f - 1.5707963f);
    if (ph1 < ph0)                                       /* (wrapped: the same sine, one turn on) */
        ph1 += 1.0f;
    for (s = 0; s < n; s++) {
        float f = (float)s / (float)n;
        float dl = base + dep * (sl0 + (sl1 - sl0) * f), dr = base + dep * (sr0 + (sr1 - sr0) * f);
        float tl = ec_tap(E, dl), tr = ec_tap(E, dr);
        l[s] = l[s] * dry + tl * mix * 0.8f;
        r[s] = r[s] * dry + tr * mix * 0.8f;
    }
}
