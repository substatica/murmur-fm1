/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* murmur's granular engine (grain.h). Built as an -O2 unit of the firmware (app/fm1.toml o2) and by the PC tests.
 *
 * Per 32-frame chunk:
 *   1. the input, summed to mono and at 16 bits, plus the feedback (as Clouds' GranularProcessor: in += fb x
 *      (SoftLimit(1.4 fb x cloud + in) - in), the cloud's low end taken out first, 20..120 Hz with the amount, as
 *      KARMA's cloud.c), is recorded at the quality's rate (1/1, 1/2, 1/4: samples averaged), unless frozen;
 *   2. the grains (cloud_dsp.c, Clouds' GranularSamplePlayer in fixed point) read the ring;
 *   3. dry and wet are crossfaded (equal-ish power) into the output.
 * Knob mapping after Clouds (and KARMA's port of it): DENSITY's noon is silence, the right half random grains, the
 * left half grains at a steady rate. Each grain's envelope is murmur's: FADE IN, FADE OUT and CURVE (cloud_dsp.c
 * CL_FADES), in place of Clouds' TEXTURE. */
#include "grain.h"

/* 64-bit multiplies out of line: on the FM-1 a 64-bit multiply the compiler inlines among 16-bit loads (the ring is
 * int16) can leave a register one bit off, and the firmware crashes (felucca-bsp docs/CPU.md). Each helper uses the
 * product at once, so the multiply completes before any load that follows. Every one in this unit goes through them
 * (cloud_dsp.c's by CL_MULS / CL_MULU); the build's check lists any that remain inlined */
static __attribute__((noinline)) int64_t mul64s(int64_t a, int64_t b) { return a * b; }
static __attribute__((noinline)) uint64_t mul64u(uint64_t a, uint64_t b) { return a * b; }
#define CL_MULS(a, b) mul64s((int64_t)(a), (int64_t)(b))
#define CL_MULU(a, b) mul64u((uint64_t)(a), (uint64_t)(b))

/* GR_FAR(fn): a call from the engine's RAM code (on the FM-1: tools/ram_engine.py) to code left in the flash, through
 * a pointer, as a direct call does not reach (fm1-base plat.h PLAT_FAR); elsewhere a plain call */
#ifndef GR_FAR
#ifdef GR_RAM_ENGINE
static inline __attribute__((always_inline)) void *gr_far_ptr(void *fn)
{
    void *volatile held = fn;           /* read back from memory: the compiler no longer knows the target */
    return held;
}
#define GR_FAR(fn) ((__typeof__(&(fn)))gr_far_ptr((void *)&(fn)))
#else
#define GR_FAR(fn) fn
#endif
#endif
#include "flock.c"
#define CL_NG GR_MAX_GRAINS
#define CL_CAP_MIN 1u                   /* turns on cloud_dsp.c's grain cap: cl_cap, from gr_params.grains */
static uint8_t cl_cap = CL_NG;
#define CL_FLOCK_NEXT(pos, pan, gain, slot) flock_next(&(pos), &(pan), &(gain), (slot))   /* each grain from the
                                                                                      * flock (flock.c) */
#define CL_FADES                        /* each grain's envelope: FADE IN, FADE OUT, CURVE (cloud_dsp.c) */
#define CL_RETUNE                       /* sounding grains follow the pitch as it glides (cloud_dsp.c) */
static uint32_t detune_ratio(uint32_t ratio);
static uint32_t grain_ratio(uint32_t ratio);
#define CL_GRAIN_RATIO(r) grain_ratio(r)    /* each grain's own speed: a held note's, and DETUNE */
#include "cloud_dsp.c"
#include "reverb.c"                     /* Clouds' reverb (MIT), ported to C */

#define CHUNK 32u                       /* cl_play's most */
#define WET_GAIN 1.2f                   /* Clouds' level after the grains */

static struct {
    float detune_cents;                 /* DETUNE's spread, this chunk */
    uint32_t note_ratio;                /* the next grain's speed, for a held note (0: the cloud's) */
    uint8_t arp_n, arp_i, arp_rand;     /* ARP: the pattern's steps (0: off), the one now, at random */
    int8_t arp[GR_ARP];
    float arp_hz, arp_ph;               /* .. its clock (0: a step a grain), and how far to the next step */
    uint32_t drng;                      /* its random numbers (apart from the flock's and the grains') */
    rv_t rv;
    uint8_t rv_on, ec_on;
    float rv_amount;                    /* smoothed */
} X;

static struct {
    int16_t *ring;
    uint32_t mask, len;
    uint32_t w;                         /* ring samples written (the head) */
    uint32_t filled;                    /* samples written since the ring was cleared, up to its length */
    int32_t acc;                        /* the samples of this down-sampled one */
    uint8_t cnt, quality;
    cl_t cl;
    uint32_t seed;
    float fb[CHUNK];                    /* the last chunk's wet mono (16-bit scale): the feedback's source */
    float fb_lp;                        /* its low end */
    float mix_s, fb_s, gain_s, lvl_s;   /* smoothed */
    float pitch_s;                      /* the pitch as it glides (semitones) */
    float center_s, width_s;            /* POSITION and WIDTH as they glide */
    int8_t nt[GR_NOTES];                /* the held notes being streamed (NOTE_NONE: a free place) .. */
    float nph[GR_NOTES];                /* .. each one's clock toward its next grain (1: due) */
    uint8_t ndue;                       /* .. and those due, a bit each, waiting for a chunk of their own */
    uint8_t nnext;                      /* (the next of them to look at first: round in turn) */
    uint8_t glide_set;                  /* 0: the glides take the first chunk's values as they are */
    int32_t in_peak, out_peak;
} G;

/* ------------------------------------------------------------ helpers --- */
static inline int32_t clamp16(int32_t v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }
static inline float fabs_(float x) { return x < 0.0f ? -x : x; }

/* SoftLimit of Clouds (stmlib): x (27 + x^2) / (27 + 9 x^2), for |x| <= 3; +-1 beyond */
static inline float soft_limit(float x)
{
    float x2;
    if (x > 3.0f)
        return 1.0f;
    if (x < -3.0f)
        return -1.0f;
    x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

/* the output's limiter: unchanged up to 0.75 of full scale (-2.5 dB), then SoftLimit's curve into the last quarter
 * (slope 1 at the knee: no corner), never past full scale */
static inline float out_limit(float x)
{
    float a = x < 0.0f ? -x : x;
    if (a <= 0.75f)
        return x;
    a = 0.75f + 0.25f * soft_limit((a - 0.75f) * 4.0f);
    return x < 0.0f ? -a : a;
}

/* -1..1 back to 24 bits (x 2^23: exact, so a dry signal comes out as it went in), full scale at most */
static inline int32_t to24(float x)
{
    int32_t v = (int32_t)(x * 8388608.0f);
    return v > 8388607 ? 8388607 : v < -8388608 ? -8388608 : v;
}

/* 2^(s / 12) in Q16 for s in semitones (-48..48), fractional: cl_ratio for the whole semitones, a short series for
 * the rest (< 1 semitone: error < 1e-6) */
static uint32_t ratio_q16(float s)
{
    int32_t whole;
    float f, x, m;
    if (s < -48.0f)
        s = -48.0f;
    if (s > 48.0f)
        s = 48.0f;
    whole = (int32_t)(s + 48.0f) - 48;            /* floor for s >= -48 */
    f = s - (float)whole;                         /* 0 .. 1 */
    x = f * 0.057762265f;                         /* f / 12 x ln 2 */
    m = 1.0f + x * (1.0f + x * (0.5f + x * (1.0f / 6.0f)));
    return (uint32_t)((float)cl_ratio(whole) * m + 0.5f);
}

/* SIZE's curve: 72.5^v (v 0..1), 1 .. 72.5, so 441 x it is 10 ms .. 32,000 samples (0.73 s). cloud_dsp.c keeps the
 * grains' recent size in Q16 (C->hint: size << 16), so a grain must stay under 32,768 samples */
#define SIZE_MAX_SAMPLES 32000
static float size_curve(float v)
{
    /* 72.5^v = 2^(v log2 72.5); 2^y by whole and fraction */
    float y = v * 6.1798f, f, m;
    int32_t i = (int32_t)y;
    f = y - (float)i;
    f *= 0.69314718f;
    m = 1.0f + f * (1.0f + f * (0.5f + f * (1.0f / 6.0f + f * (1.0f / 24.0f))));
    return (float)(1u << (i < 0 ? 0 : i > 7 ? 7 : i)) * m;
}

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

#include "echo.c"                       /* the delay (needs soft_limit) */
#include "fx.c"                         /* DRIVE, CHORUS (CHORUS reads the delay's line) */
static ec_t EC;
static fx_t FX;

/* a grain's speed with DETUNE: the ratio times 2^(c / 1200), c uniform in +-detune_cents (a short series: |c| <=
 * 100 cents, error < 1e-5) */
static uint32_t detune_ratio(uint32_t ratio)
{
    float c, x;
    if (X.detune_cents <= 0.01f)
        return ratio;
    X.drng = X.drng * 1664525u + 1013904223u;
    c = ((float)(int32_t)(X.drng >> 8) * (1.0f / 8388608.0f) - 1.0f) * X.detune_cents;
    x = c * 0.00057762265f;             /* c / 1200 x ln 2 */
    return (uint32_t)((float)ratio * (1.0f + x * (1.0f + x * 0.5f)) + 0.5f);
}

/* ARP's next step: in order, round, or any other at random */
static void arp_next(void)
{
    if (X.arp_rand && X.arp_n > 1u) {
        uint32_t k;
        X.drng = X.drng * 1664525u + 1013904223u;
        k = (X.drng >> 16) % (X.arp_n - 1u);
        X.arp_i = (uint8_t)((X.arp_i + 1u + k) % X.arp_n);   /* (never the same twice running) */
    } else {
        X.arp_i = (uint8_t)(X.arp_i + 1u >= X.arp_n ? 0u : X.arp_i + 1u);
    }
}

/* a grain's speed: a held note's (once, for the grain it was asked for), then ARP's next step (each grain the next,
 * round the pattern; at most 4 octaves up, as PITCH), then DETUNE */
static uint32_t grain_ratio(uint32_t ratio)
{
    if (X.note_ratio) {
        ratio = X.note_ratio;
        X.note_ratio = 0;
    }
    if (X.arp_n) {
        float r;
        if (X.arp_hz <= 0.0f)                         /* (a step a grain) */
            arp_next();
        if (X.arp_i >= X.arp_n)
            X.arp_i = 0;
        r = (float)ratio * (float)ratio_q16((float)X.arp[X.arp_i]) * (1.0f / 65536.0f);
        ratio = r > 1048576.0f ? 1048576u : r < 4096.0f ? 4096u : (uint32_t)r;
    }
    return detune_ratio(ratio);
}

/* the held notes: each one's clock runs at one grain every half SIZE (so about two of its grains sound at once; at
 * least every 12 ms), a new one's first grain at once, a let-go one forgotten. One grain a chunk is asked for: the
 * next due, in turn. Returns its place (or -1: none due) */
#define NOTE_NONE (-128)
static int32_t notes_step(const gr_params_t *p, float size_s, uint32_t n)
{
    uint32_t i, j, nn = p->nnotes < GR_NOTES ? p->nnotes : GR_NOTES;
    float every = size_s * 0.5f < 0.012f ? 0.012f : size_s * 0.5f, adv = (float)n / (44100.0f * every);
    for (i = 0; i < GR_NOTES; i++) {           /* the let-go ones */
        int held = 0;
        if (G.nt[i] == NOTE_NONE)
            continue;
        for (j = 0; j < nn; j++)
            held |= p->notes[j] == G.nt[i];
        if (!held) {
            G.nt[i] = NOTE_NONE;
            G.ndue &= (uint8_t)~(1u << i);
        }
    }
    for (j = 0; j < nn; j++) {                 /* the new ones: a place each, due now */
        int found = 0;
        for (i = 0; i < GR_NOTES; i++)
            found |= G.nt[i] == p->notes[j];
        for (i = 0; !found && i < GR_NOTES; i++)
            if (G.nt[i] == NOTE_NONE) {
                G.nt[i] = p->notes[j];
                G.nph[i] = 1.0f;
                found = 1;
            }
    }
    for (i = 0; i < GR_NOTES; i++) {           /* the clocks */
        if (G.nt[i] == NOTE_NONE)
            continue;
        G.nph[i] += G.nph[i] >= 1.0f ? 0.0f : adv;
        if (G.nph[i] >= 1.0f) {
            G.ndue |= (uint8_t)(1u << i);
            G.nph[i] -= G.nph[i] >= 1.0f ? 1.0f : 0.0f;
        }
    }
    for (i = 0; i < GR_NOTES; i++) {           /* one of the due, in turn */
        uint32_t k = (G.nnext + i) % GR_NOTES;
        if (G.ndue & (1u << k)) {
            G.ndue &= (uint8_t)~(1u << k);
            G.nnext = (uint8_t)((k + 1u) % GR_NOTES);
            return (int32_t)k;
        }
    }
    return -1;
}

/* ------------------------------------------------------------- the API --- */
void gr_defaults(gr_params_t *p)
{
    p->position = 0.25f;
    p->width = 0.3f;
    p->swirl = 0.4f;
    p->form = 0.0f;
    p->morph = 0.0f;
    p->motion = 0;
    p->contain = 0;
    p->species = 0;
    p->speed = 0.5f;
    p->scatter = 20.0f / 127.0f;              /* (app.c's default: a little spray) */
    p->size = 0.45f;
    p->pitch = 0.0f;
    p->density = 0.75f;
    p->fade_in = 0.5f;                            /* a smooth bell, as Clouds' TEXTURE near its top */
    p->fade_out = 0.5f;
    p->curve = 0.7f;
    p->spread = 0.6f;
    p->feedback = 0.0f;
    p->mix = 0.6f;
    p->gain = 1.0f;
    p->level = 1.0f;
    p->drive = 0.0f;
    p->drv_tone = 0.8f;
    p->drv_mix = 0.0f;
    p->drv_type = 0;
    p->ch_rate = 0.4f;
    p->ch_depth = 0.5f;
    p->ch_mix = 0.0f;
    p->detune = 0.0f;
    p->reverb = 0.0f;
    p->decay = 0.5f;
    p->damp = 0.3f;
    p->dly_time = 0.6f;
    p->dly_fdbk = 0.4f;
    p->dly_tone = 0.6f;
    p->dly_mix = 0.0f;
    p->freeze = 0;
    p->quality = 0;
    p->grains = 16;
    p->trigger = 0;
    p->nnotes = 0;
    p->arp_n = 0;
    p->arp_rand = 0;
    p->arp_hz = 0.0f;
}

void gr_fx_init(int16_t *reverb_buf, int16_t *delay_buf, uint32_t dly_log2)
{
    X.rv_on = reverb_buf != 0;
    if (X.rv_on)
        rv_init(&X.rv, reverb_buf);
    X.ec_on = delay_buf != 0;
    if (X.ec_on)
        ec_init(&EC, delay_buf, dly_log2);
    fx_init(&FX);
}

static void ring_clear(void)
{
    uint32_t i;
    for (i = 0; i < G.len; i++)
        G.ring[i] = 0;
    G.acc = 0;
    G.cnt = 0;
    G.filled = 0;
}

void gr_init(int16_t *ring, uint32_t len_log2, uint32_t seed)
{
    uint32_t i;
    G.ring = ring;
    G.len = 1u << len_log2;
    G.mask = G.len - 1u;
    G.w = 0;
    G.quality = 0;
    G.seed = seed;
    ring_clear();
    cl_init(&G.cl, seed);
    flock_init(seed);
    for (i = 0; i < CHUNK; i++)
        G.fb[i] = 0.0f;
    G.fb_lp = 0.0f;
    G.mix_s = G.gain_s = -1.0f;                   /* (taken from the first chunk's params) */
    G.fb_s = 0.0f;
    G.lvl_s = 1.0f;
    G.in_peak = G.out_peak = 0;
    G.glide_set = 0;
    for (i = 0; i < GR_NOTES; i++)
        G.nt[i] = NOTE_NONE;
    G.ndue = 0;
    G.nnext = 0;
    X.rv_on = X.ec_on = 0;                        /* (gr_fx_init gives them buffers) */
    X.drng = seed ^ 0xDE7u;
    X.detune_cents = 0.0f;
    X.arp_n = X.arp_i = X.arp_rand = 0;
    X.arp_hz = X.arp_ph = 0.0f;
    X.rv_amount = 0.0f;
}

static void chunk(const gr_params_t *p, const int32_t *in, int32_t *out, uint32_t n)
{
    int32_t wl[CHUNK], wr[CHUNK], gin[2u * CHUNK];
    float mono[CHUNK], cl_l[CHUNK], cl_r[CHUNK];
    cl_par_t c;
    uint32_t i, down = 1u << G.quality;
    int32_t d, peak_in = G.in_peak, peak_out = G.out_peak;
    float fb, lp_k, wet_g, dry_g, mix;

    /* parameters, once a chunk; MIX and FEEDBACK slide (no zipper) */
    if (G.mix_s < 0.0f)
        G.mix_s = clamp01(p->mix);
    G.mix_s += (clamp01(p->mix) - G.mix_s) * 0.05f;
    {                                       /* the input's gain (up to x16, +24 dB), slid; saturated at 24 bits */
        float g = p->gain < 0.0f ? 0.0f : p->gain > 16.0f ? 16.0f : p->gain;
        if (G.gain_s < 0.0f)
            G.gain_s = g;
        G.gain_s += (g - G.gain_s) * 0.05f;
        if (in) {
            for (i = 0; i < 2u * n; i++) {
                float x = (float)in[i] * G.gain_s;
                gin[i] = x > 8388607.0f ? 8388607 : x < -8388608.0f ? -8388608 : (int32_t)x;
            }
            in = gin;
        }
    }
    /* the glides (one-pole, per 32-frame chunk): PITCH ~150 ms (the grains sounding retune along it: CL_RETUNE),
     * POSITION and WIDTH ~60 ms; the first chunk takes them as they are */
    {
        float pt = p->pitch < -48.0f ? -48.0f : p->pitch > 48.0f ? 48.0f : p->pitch;
        if (!G.glide_set) {
            G.pitch_s = pt;
            G.center_s = clamp01(p->position);
            G.width_s = clamp01(p->width);
            G.glide_set = 1;
        }
        G.pitch_s += (pt - G.pitch_s) * 0.0048f;
        G.center_s += (clamp01(p->position) - G.center_s) * 0.012f;
        G.width_s += (clamp01(p->width) - G.width_s) * 0.012f;
    }
    G.fb_s += (clamp01(p->feedback) - G.fb_s) * 0.05f;
    fb = G.fb_s;
    lp_k = (20.0f + 100.0f * fb * fb) * (6.2831853f / 44100.0f);   /* the feedback's low cut: 20 .. 120 Hz */

    /* 1. record: mono, 16 bits, with the feedback; at 1 / down of the rate */
    for (i = 0; i < n; i++) {
        int32_t l = in ? in[2u * i] : 0, r = in ? in[2u * i + 1u] : 0, a;
        float x;
        a = l < 0 ? -l : l;
        if (a > peak_in)
            peak_in = a;
        a = r < 0 ? -r : r;
        if (a > peak_in)
            peak_in = a;
        x = (float)((l >> 1) + (r >> 1)) * (1.0f / 256.0f);   /* 24-bit stereo -> 16-bit mono */
        if (fb > 0.0001f) {
            float s = G.fb[i], hp;
            G.fb_lp += (s - G.fb_lp) * lp_k;
            hp = s - G.fb_lp;
            {
                float y = soft_limit((x + 1.4f * fb * hp) * (1.0f / 32768.0f)) * 32768.0f;
                x += fb * (y - x);
            }
        }
        mono[i] = x;
    }
    if (!p->freeze) {
        for (i = 0; i < n; i++) {
            G.acc += (int32_t)mono[i];
            if (++G.cnt < down)
                continue;
            G.ring[G.w & G.mask] = (int16_t)clamp16(G.acc / (int32_t)down);
            G.w++;
            if (G.filled < G.len)
                G.filled++;
            G.acc = 0;
            G.cnt = 0;
        }
    }

    /* 2. the flock moves (every FL_EVERY chunks) and the window it flies in follows POSITION and WIDTH. Until the
     * ring is full (after power-on, or another quality), both are scaled to the part recorded so far: the grains
     * play from the start instead of reading silence */
    {
        float fill = G.filled >= G.len ? 1.0f : (float)G.filled / (float)G.len;
        F.center = G.center_s * fill;
        F.width = G.width_s * fill;
        F.form = clamp01(p->form);
        F.morph = clamp01(p->morph);
        F.motion = p->motion <= FL_REV ? p->motion : FL_FLOCK;
        F.scatter = clamp01(p->scatter);
        F.contain = p->contain;
        F.species = p->species < SP_N ? p->species : SP_STARLING;
        F.sweep_s = 20.0f / size_curve(clamp01(p->speed) * 1.07511f);   /* 20 s / 100^speed: 20 s .. 0.2 s */
    }
    if (++F.tick >= FL_EVERY) {
        F.tick = 0;
        flock_step(clamp01(p->swirl));
    }
    /* 3. the grains: Clouds' mapping (GranularProcessor::ProcessGranular, as KARMA's cloud.c); where each starts and
     * its pan come from the flock (CL_FLOCK_NEXT) */
    c.position = (int32_t)(F.center * 65535.0f);   /* (unused: CL_FLOCK_NEXT gives each grain its own) */
    c.size = (int32_t)(441.0f * size_curve(clamp01(p->size)));   /* 10 ms .. 0.73 s, output samples */
    if (c.size > SIZE_MAX_SAMPLES)
        c.size = SIZE_MAX_SAMPLES;
    c.ratio = ratio_q16(G.pitch_s);
    d = (int32_t)(clamp01(p->density) * 65535.0f);
    c.steady = d < 32768;
    c.overlap = d >= 34734 ? (int32_t)(CL_MULS(d - 34734, 138936) >> 16)
              : d <= 30802 ? (int32_t)(CL_MULS(30802 - d, 138936) >> 16) : 0;
    if (c.overlap > 65536)
        c.overlap = 65536;
    {   /* the envelope (CL_FADES); window now only tells the levelling how much of the grain fades: as Clouds',
         * whose triangle (all fade) is window 0.5 and gets the full allowance for overlapping grains */
        float fi = clamp01(p->fade_in), fo = clamp01(p->fade_out), s = fi + fo > 1.0f ? 1.0f : fi + fo;
        c.fade_in = (int32_t)(fi * 32768.0f);
        c.fade_out = (int32_t)(fo * 32768.0f);
        c.curve = (int32_t)(clamp01(p->curve) * 32768.0f);
        c.window = (int32_t)(s * 32768.0f);
    }
    c.spread = (int32_t)(clamp01(p->spread) * 65535.0f);
    c.trigger = p->trigger;
    X.note_ratio = 0;
    {                                                /* ARP's pattern (its step kept going across a change) */
        uint32_t k;
        X.arp_n = p->arp_n < GR_ARP ? p->arp_n : GR_ARP;
        for (k = 0; k < X.arp_n; k++)
            X.arp[k] = p->arp[k];
        X.arp_rand = p->arp_rand;
        X.arp_hz = p->arp_hz;
        if (X.arp_n && X.arp_hz > 0.0f) {            /* its clock: the next step when due */
            X.arp_ph += (float)n * X.arp_hz * (1.0f / 44100.0f);
            if (X.arp_ph >= 1.0f) {
                X.arp_ph -= (float)(int32_t)X.arp_ph;
                arp_next();
            }
        }
    }
    {                                                /* a held note's grain due: asked for, at its pitch */
        int32_t k = notes_step(p, (float)c.size / 44100.0f, n);
        if (k >= 0 && !c.trigger) {
            float s = G.pitch_s + (float)G.nt[k];
            c.trigger = 1;
            X.note_ratio = ratio_q16(s < -48.0f ? -48.0f : s > 48.0f ? 48.0f : s);
        }
    }
    c.down = (uint8_t)down;
    cl_cap = (uint8_t)(p->grains < 1u ? 1u : p->grains > CL_NG ? CL_NG : p->grains);
    {
        float dt = clamp01(p->detune);
        X.detune_cents = dt * dt * 100.0f;           /* (curved: the first half of the knob is under 25 cents) */
    }
    for (i = 0; i < n; i++)
        wl[i] = wr[i] = 0;
    cl_play(&G.cl, &c, G.ring, G.mask, G.w, wl, wr, n);

    /* 4. the cloud at its level (slid per sample, ~3 ms: an LFO's square wave doesn't click), then through the FX
     * (+-1 scale): DRIVE, the delay, CHORUS (from the delay's line), the reverb */
    {
        float lv = clamp01(p->level);
        for (i = 0; i < n; i++) {
            float wlf, wrf;
            G.lvl_s += (lv - G.lvl_s) * 0.0075f;
            wlf = (float)wl[i] * G.lvl_s;
            wrf = (float)wr[i] * G.lvl_s;
            G.fb[i] = (wlf + wrf) * (0.5f * WET_GAIN);  /* (FEEDBACK takes the cloud before its FX) */
            cl_l[i] = wlf * (WET_GAIN / 32768.0f);
            cl_r[i] = wrf * (WET_GAIN / 32768.0f);
        }
    }
    fx_drive(&FX, cl_l, cl_r, n, clamp01(p->drive), p->drv_type, clamp01(p->drv_tone), clamp01(p->drv_mix));
    if (X.ec_on) {
        float dt = clamp01(p->dly_time), dm = clamp01(p->dly_mix);   /* 10 ms .. 0.74 s (the line's), exponential */
        float fb = clamp01(p->dly_fdbk) * (dm * 8.0f < 1.0f ? dm * 8.0f : 1.0f);   /* (LEVEL 0: no repeats going
                                                       * round unheard, for CHORUS reads the line) */
        ec_process(&EC, cl_l, cl_r, n, 0.01f * size_curve(dt) * (74.0f / 72.5f), fb, clamp01(p->dly_tone), dm);
        fx_chorus(&FX, &EC, cl_l, cl_r, n, clamp01(p->ch_rate), clamp01(p->ch_depth), clamp01(p->ch_mix));
    }
    if (X.rv_on) {                                    /* Clouds' settings (GranularProcessor::Process), DECAY and
                                                       * DAMP ours: time 0.35 .. 0.98, the loop's low-pass 0.97 .. 0.6 */
        X.rv_amount += (clamp01(p->reverb) * 0.54f - X.rv_amount) * 0.05f;
        X.rv.amount = X.rv_amount;
        X.rv.diffusion = 0.7f;
        X.rv.reverb_time = 0.35f + 0.63f * clamp01(p->decay);
        X.rv.input_gain = 0.2f;
        X.rv.lp = 0.97f - 0.37f * clamp01(p->damp);
        if (X.rv_amount > 0.0005f || p->reverb > 0.0f)
            rv_process(&X.rv, cl_l, cl_r, n, fl_sin);
    }

    /* 5. dry / wet (1 - (1 - m)^2 and 1 - m^2: both 3/4 at noon) */
    mix = G.mix_s;
    wet_g = (1.0f - (1.0f - mix) * (1.0f - mix)) * 8388608.0f;   /* +-1 -> 24-bit */
    dry_g = 1.0f - mix * mix;
    for (i = 0; i < n; i++) {
        float al = fabs_(cl_l[i]), ar = fabs_(cl_r[i]);
        int32_t a;
        /* limited (as Clouds limits its output): grains reading the same sound add up coherently past full scale */
        out[2u * i] = to24(out_limit((cl_l[i] * wet_g + (in ? (float)in[2u * i] * dry_g : 0.0f)) * (1.0f / 8388608.0f)));
        out[2u * i + 1u] =
            to24(out_limit((cl_r[i] * wet_g + (in ? (float)in[2u * i + 1u] * dry_g : 0.0f)) * (1.0f / 8388608.0f)));
        a = (int32_t)((al > ar ? al : ar) * 8388607.0f);   /* the cloud's level, after its FX (24-bit) */
        if (a > peak_out)
            peak_out = a;
    }
    for (; i < CHUNK; i++)
        G.fb[i] = 0.0f;
    G.in_peak = peak_in;
    G.out_peak = peak_out;
}

_Static_assert(sizeof(gr_params_t) % 4u == 0u, "gr_process copies its params word by word");
void gr_process(const gr_params_t *p, const int32_t *in, int32_t *out, uint32_t n)
{
    uint32_t q = p->quality < GR_QUALITIES ? p->quality : GR_QUALITIES - 1u;
    if (q != G.quality) {                         /* another rate: what the ring held no longer reads right */
        G.quality = (uint8_t)q;
        ring_clear();
        cl_init(&G.cl, G.seed += 0x9E3779B9u);
    }
    while (n) {
        uint32_t k = n < CHUNK ? n : CHUNK;
        chunk(p, in, out, k);
        if (in)
            in += 2u * k;
        out += 2u * k;
        n -= k;
        if (p->trigger) {                         /* one grain per call, in its first chunk */
            static gr_params_t once;
            {                                     /* (a copy word by word: a struct copy is a call to memcpy, in the
                                                   * flash, which the engine's RAM code may not make) */
                const uint32_t *s = (const uint32_t *)(const void *)p;
                uint32_t *d = (uint32_t *)(void *)&once, j;
                for (j = 0; j < sizeof once / 4u; j++) {
                    d[j] = s[j];
                    __asm__ volatile("" ::: "memory");   /* (not made back into memcpy) */
                }
            }
            once.trigger = 0;
            p = &once;
        }
    }
}

int32_t gr_playhead(void)
{
    bird_t b;
    if (F.motion == FL_FLOCK)
        return -1;
    b.x = F.play_x;
    return (int32_t)(flock_pos(&b) * 65535.0f);
}

uint32_t gr_form(float *strength)
{
    *strength = F.strength;
    return F.shape_now;
}

/* a sounding grain's envelope now, 0 .. 32768: cl_play's CL_FADES, at the grain's place in it (for the screen) */
static int32_t grain_env(const cl_grain_t *g)
{
    int32_t x = (int32_t)(g->eph >> 16), y = 32768 - x, e = 32768;
    if (g->pre)
        return 0;                                 /* (not yet started, this block) */
    if (x < g->fa)
        e = (x * g->ka) >> 12;
    if (y < g->fr) {
        int32_t e2 = (y * g->kr) >> 12;
        if (e2 < e)
            e = e2;
    }
    if (g->curve)
        e += (g->curve * (cl_tab(CL_WIN, e) - e)) >> 15;
    return e < 0 ? 0 : e > 32768 ? 32768 : e;
}

uint32_t gr_flock(gr_bird_t *b, uint32_t max)
{
    uint32_t i, s;
    uint8_t level[FL_N] = {0};
    for (s = 0; s < CL_NG; s++)                   /* the birds whose grains sound now, and how loud their envelopes */
        if (G.cl.g[s].on && F.of_slot[s] < FL_N) {
            uint32_t l = (uint32_t)(grain_env(&G.cl.g[s]) * 255) >> 15;
            l = l ? l : 1u;                       /* (sounding: never quite 0) */
            if (l > level[F.of_slot[s]])
                level[F.of_slot[s]] = (uint8_t)(l > 255u ? 255u : l);
        }
    for (i = 0; i < FL_N && i < max; i++) {
        float y = F.b[i].y < -1.0f ? -1.0f : F.b[i].y > 1.0f ? 1.0f : F.b[i].y;
        b[i].pos = (uint16_t)(flock_pos(&F.b[i]) * 65535.0f);
        b[i].pan = (int16_t)(y * 32767.0f);
        b[i].wx = (int16_t)((F.b[i].x < -1.0f ? -1.0f : F.b[i].x > 1.0f ? 1.0f : F.b[i].x) * 32767.0f);
        b[i].depth = (int8_t)((F.b[i].z < -1.0f ? -1.0f : F.b[i].z > 1.0f ? 1.0f : F.b[i].z) * 127.0f);
        b[i].level = level[i];
        b[i].out = (uint8_t)fl_out(&F.b[i]);
        b[i].singing = level[i] != 0;
    }
    return i;
}

void gr_stats(gr_stats_t *s)
{
    uint32_t i, on = 0;
    for (i = 0; i < CL_NG; i++)
        on += G.cl.g[i].on;
    s->in_peak = G.in_peak;
    s->out_peak = G.out_peak;
    G.in_peak = G.out_peak = 0;
    s->active = on;
    s->head = G.w;
    s->ring_len = G.len;
    s->seconds_x100 = (uint32_t)(CL_MULU((uint64_t)G.len << G.quality, 100u) / 44100u);
    s->fill_q16 = (uint32_t)(((uint64_t)G.filled << 16) / G.len);
}

uint32_t gr_grain_ages(uint16_t *age, uint32_t max)
{
    uint32_t i, k = 0, w = G.w;
    for (i = 0; i < CL_NG && k < max; i++) {
        const cl_grain_t *g = &G.cl.g[i];
        uint32_t at, back;
        if (!g->on)
            continue;
        at = g->first + (g->ph >> 16);
        back = (w - at) & G.mask;
        age[k++] = (uint16_t)(CL_MULU(back, 65535u) >> (31u - __builtin_clz(G.len)));
    }
    return k;
}

void gr_span(uint32_t ago_lo, uint32_t ago_hi, int16_t *mn, int16_t *mx)
{
    uint32_t w = G.w, a, step;
    int32_t vmin = 32767, vmax = -32768;
    if (ago_hi > G.len)
        ago_hi = G.len;
    if (ago_lo >= ago_hi) {
        *mn = *mx = 0;
        return;
    }
    step = (ago_hi - ago_lo) / 64u + 1u;          /* at most 64 reads a span: the main loop stays quick */
    for (a = ago_lo; a < ago_hi; a += step) {
        int32_t v = G.ring[(w - 1u - a) & G.mask];
        if (v < vmin)
            vmin = v;
        if (v > vmax)
            vmax = v;
    }
    *mn = (int16_t)vmin;
    *mx = (int16_t)vmax;
}
