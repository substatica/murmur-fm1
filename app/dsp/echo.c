/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* murmur's delay, on the cloud (the wet signal): one mono line of int16, a power of two long, the caller's.
 *   TIME   10 ms .. the line's length; the read point glides to a new time (~60 ms), so turning it bends the
 *          echoes' pitch like tape instead of clicking
 *   FDBK   how much of the echo goes round again, up to 0.95, soft-limited in the loop
 *   TONE   a low-pass in the loop, dark (600 Hz) .. open (16 kHz): each repeat duller than the last
 *   MIX    how much of the echoes is added to the cloud
 * Stereo: the right channel reads 11 ms later than the left (a little width, the same rhythm).
 * Included by grain.c (one unit); soft_limit is grain.c's. */
#define EC_WIDE 485.0f                                   /* the right's extra delay: 11 ms */

typedef struct {
    int16_t *buf;
    uint32_t mask, w;
    float t;                                             /* the delay now (samples), gliding to the target */
    float lp;                                            /* the loop's low-pass state */
} ec_t;

static void ec_init(ec_t *E, int16_t *buf, uint32_t len_log2)
{
    uint32_t i, n = 1u << len_log2;
    E->buf = buf;
    E->mask = n - 1u;
    for (i = 0; i < n; i++)
        buf[i] = 0;
    E->w = 0;
    E->t = 4410.0f;
    E->lp = 0.0f;
}

static inline float ec_tap(const ec_t *E, float back)    /* the line `back` samples ago, linear between samples */
{
    uint32_t i = (uint32_t)back;
    float f = back - (float)i;
    float a = (float)E->buf[(E->w - 1u - i) & E->mask], b = (float)E->buf[(E->w - 2u - i) & E->mask];
    return (a + (b - a) * f) * (1.0f / 16384.0f);       /* (stored at x 16384: +-2 of headroom) */
}

/* l, r: n samples, +-1 (the cloud), the echoes added in place. time_s: seconds; fdbk, tone, mix: 0..1 */
static void ec_process(ec_t *E, float *l, float *r, uint32_t n, float time_s, float fdbk, float tone, float mix)
{
    float target = time_s * 44100.0f, maxt = (float)E->mask - EC_WIDE - 4.0f, k;
    uint32_t s;
    if (target < 441.0f)
        target = 441.0f;
    if (target > maxt)
        target = maxt;
    fdbk = fdbk * 0.95f;
    k = (600.0f + tone * tone * 15400.0f) * (6.2831853f / 44100.0f);   /* the loop's one-pole low-pass */
    if (k > 1.0f)
        k = 1.0f;
    for (s = 0; s < n; s++) {
        float yl, yr, x, v;
        int32_t q;
        E->t += (target - E->t) * 0.0004f;               /* ~60 ms glide */
        yl = ec_tap(E, E->t);
        yr = ec_tap(E, E->t + EC_WIDE);
        E->lp += (yl - E->lp) * k;
        x = 0.5f * (l[s] + r[s]) + fdbk * E->lp;          /* into the line: the cloud and the echo going round */
        x = soft_limit(x);
        v = x * 16384.0f;
        q = (int32_t)v;
        E->buf[E->w & E->mask] = (int16_t)(q < -32768 ? -32768 : q > 32767 ? 32767 : q);
        E->w++;
        l[s] += yl * mix;
        r[s] += yr * mix;
    }
}
