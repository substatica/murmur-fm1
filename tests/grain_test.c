/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* Tests of murmur's engine (app/dsp/grain.c) on a PC: run by tests/run_tests.sh. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "grain.h"

#define RING_LOG2 17u
#define SR 44100u
#define PI_D 3.14159265358979323846
static int16_t ring[1u << RING_LOG2];
static int failures;

#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                               \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

/* a 220 Hz sine at -6 dB, 24-bit stereo, frame t */
static void sine(int32_t *lr, uint32_t t0, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t v = (int32_t)(4194303.0 * sin(2.0 * PI_D * 220.0 * (double)(t0 + i) / SR));
        lr[2u * i] = lr[2u * i + 1u] = v;
    }
}

/* run seconds of input (sine or silence) through the engine; returns the output's RMS (24-bit units) over the
 * last `measure` seconds; hash: a running hash of every output sample */
static double run(gr_params_t *p, double seconds, int with_sine, double measure, uint32_t *hash, uint32_t *t)
{
    static int32_t in[512], out[512];
    uint32_t n = (uint32_t)(seconds * SR), i, k, from = n - (uint32_t)(measure * SR);
    double acc = 0.0;
    uint32_t cnt = 0;
    for (i = 0; i < n; i += 256u) {
        uint32_t m = n - i < 256u ? n - i : 256u;
        if (with_sine)
            sine(in, *t, m);
        gr_process(p, with_sine ? in : NULL, out, m);
        *t += m;
        for (k = 0; k < 2u * m; k++) {
            CHECK(out[k] > -16777216 && out[k] < 16777216, "sample %d out of range", out[k]);
            if (hash)
                *hash = (*hash ^ (uint32_t)out[k]) * 16777619u;
            if (i + k / 2u >= from) {
                acc += (double)out[k] * (double)out[k];
                cnt++;
            }
        }
    }
    return cnt ? sqrt(acc / cnt) : 0.0;
}

static void test_silence(void)
{
    gr_params_t p;
    uint32_t t = 0;
    double rms;
    gr_defaults(&p);
    gr_init(ring, RING_LOG2, 1);
    p.feedback = 0.8f;
    rms = run(&p, 2.0, 0, 2.0, 0, &t);
    CHECK(rms == 0.0, "silence in, %f RMS out", rms);
}

static void test_dry(void)
{
    static int32_t in[512], out[512];
    gr_params_t p;
    uint32_t i, k, bad = 0;
    gr_defaults(&p);
    p.mix = 0.0f;
    gr_init(ring, RING_LOG2, 1);
    for (i = 0; i < SR; i += 256u) {
        sine(in, i, 256);
        gr_process(&p, in, out, 256);
        for (k = 0; k < 512u; k++)
            bad += out[k] != in[k];
    }
    CHECK(bad == 0, "mix 0: %u samples differ from the input", bad);
}

/* GAIN: the input scaled before everything (the dry here: MIX 0), slid there, and saturated at 24 bits */
static void test_gain(void)
{
    static int32_t in[512], out[512];
    gr_params_t p;
    uint32_t i, k, bad = 0, over = 0;
    gr_defaults(&p);
    p.mix = 0.0f;
    p.gain = 0.5f;
    gr_init(ring, RING_LOG2, 1);
    for (i = 0; i < SR; i += 256u) {
        sine(in, i, 256);
        gr_process(&p, in, out, 256);
        for (k = 0; k < 512u; k++)
            bad += i > 0u && (out[k] - in[k] / 2 > 1 || out[k] - in[k] / 2 < -1);
    }
    CHECK(bad == 0, "gain 0.5: %u samples not half the input", bad);
    p.gain = 16.0f;
    for (i = 0; i < SR; i += 256u) {
        sine(in, i, 256);
        gr_process(&p, in, out, 256);
        for (k = 0; k < 512u; k++)
            over += out[k] > 8388607 || out[k] < -8388608;
    }
    CHECK(over == 0, "gain 16: %u samples past 24 bits", over);
}

/* the cloud's level (the LFO's GRAIN LVL): the wet scaled, slid there; 0 silent */
static double wet_rms(float level)
{
    static int32_t in[512], out[512];
    gr_params_t p;
    uint32_t i, k;
    double e = 0.0;
    gr_defaults(&p);
    p.mix = 1.0f;
    p.level = level;
    gr_init(ring, RING_LOG2, 1);
    for (i = 0; i < 3u * SR; i += 256u) {
        sine(in, i, 256);
        gr_process(&p, in, out, 256);
        if (i >= 2u * SR)
            for (k = 0; k < 512u; k++)
                e += (double)out[k] * (double)out[k];
    }
    return sqrt(e / (double)SR);
}

static void test_level(void)
{
    double full = wet_rms(1.0f), half = wet_rms(0.5f), none = wet_rms(0.0f);
    printf("  level: rms full %.0f, half %.0f, none %.0f\n", full, half, none);
    CHECK(full > 1000.0 && half > full * 0.4 && half < full * 0.6, "level 0.5: rms %.0f of %.0f", half, full);
    CHECK(none < 1.0, "level 0: rms %.0f", none);
}

/* ARP: each grain the next step of the pattern; a sine in, the wet's zero crossings rise with the steps' pitch */
static double arp_zc(uint32_t n, int8_t a0, int8_t a1, float hz, uint8_t rnd)
{
    static int32_t in[512], out[512];
    gr_params_t p;
    uint32_t i, k, zc = 0, cnt = 0;
    int32_t last = 0;
    gr_defaults(&p);
    p.mix = 1.0f;
    p.arp_n = (uint8_t)n;
    p.arp[0] = a0;
    p.arp[1] = a1;
    p.arp_hz = hz;
    p.arp_rand = rnd;
    gr_init(ring, RING_LOG2, 5);
    for (i = 0; i < 4u * SR; i += 256u) {
        sine(in, i, 256);
        gr_process(&p, in, out, 256);
        if (i >= 2u * SR)
            for (k = 0; k < 512u; k += 2u) {
                zc += (out[k] >= 0) != (last >= 0);
                last = out[k];
                cnt++;
            }
    }
    return (double)zc / (double)cnt;
}

static void test_arp(void)
{
    double off = arp_zc(0, 0, 0, 0.0f, 0), up = arp_zc(1, 12, 0, 0.0f, 0), alt = arp_zc(2, 0, 12, 0.0f, 0);
    double clk = arp_zc(2, 0, 12, 3.0f, 0), rnd = arp_zc(2, 0, 12, 3.0f, 1);
    printf("  arp: zero crossings off %.4f, octave up %.4f, 0/12 %.4f, at 3 Hz %.4f, random %.4f%c", off, up, alt,
           clk, rnd, 10);
    CHECK(clk > off * 1.15 && clk < up * 0.9, "arp 0/12 at 3 Hz: %.4f between %.4f and %.4f", clk, off, up);
    CHECK(rnd > off * 1.15 && rnd < up * 0.9, "arp random: %.4f between %.4f and %.4f", rnd, off, up);
    CHECK(up > off * 1.7 && up < off * 2.3, "arp +12: %.4f against %.4f", up, off);
    CHECK(alt > off * 1.15 && alt < up * 0.9, "arp 0/12: %.4f between %.4f and %.4f", alt, off, up);
}

/* SPECIES: each flies, sounds, stays mostly in sight; JACKDAW in pairs; SWALLOW's funnel narrows and widens */
static void test_species(void)
{
    gr_params_t p;
    gr_bird_t a[GR_MAX_GRAINS];
    uint32_t sp, k, i, t = 0;
    for (sp = 0; sp < GR_SPECIES; sp++) {
        uint32_t looks = 0, out = 0, bad = 0, fwd = 0, back = 0;
        double rms, pair = 0.0, all = 0.0, smin = 9.0, smax = 0.0, vx_last = 9.0;
        gr_defaults(&p);
        p.mix = 1.0f;
        p.width = 0.6f;
        p.position = 0.5f;
        p.swirl = 0.6f;
        p.species = (uint8_t)sp;
        gr_init(ring, RING_LOG2, 7u + sp);
        run(&p, 3.2, 1, 0.5, 0, &t);
        for (k = 0; k < 120u; k++) {          /* 12 s, looked at every 0.1 s */
            double mx = 0.0, my = 0.0, sd = 0.0, vx = 0.0;
            uint32_t nv = 0;
            rms = run(&p, 0.1, 1, 0.5, 0, &t);
            bad += !(rms == rms);
            gr_flock(a, GR_MAX_GRAINS);
            for (i = 0; i < GR_MAX_GRAINS; i++)   /* (GOOSE: which way the birds in sight are going) */
                if (!a[i].out) {
                    vx += a[i].wx / 32767.0;
                    nv++;
                }
            vx = nv >= 12u ? vx / nv : 9.0;
            if (vx < 9.0 && vx_last < 9.0) {
                fwd += vx < vx_last - 0.02;
                back += vx > vx_last + 0.02;
            }
            vx_last = vx;
            for (i = 0; i < GR_MAX_GRAINS; i++) {
                double x = a[i].wx / 32767.0, y = a[i].pan / 32767.0;
                looks++;
                out += a[i].out;
                mx += x / GR_MAX_GRAINS;
                my += y / GR_MAX_GRAINS;
                if (i & 1u)
                    pair += sqrt(pow(x - a[i - 1].wx / 32767.0, 2) + pow(y - a[i - 1].pan / 32767.0, 2));
                all += sqrt(pow(x - a[(i + 7u) % GR_MAX_GRAINS].wx / 32767.0, 2) +
                            pow(y - a[(i + 7u) % GR_MAX_GRAINS].pan / 32767.0, 2)) / 2.0;
            }
            for (i = 0; i < GR_MAX_GRAINS; i++)
                sd += (pow(a[i].wx / 32767.0 - mx, 2) + pow(a[i].pan / 32767.0 - my, 2)) / GR_MAX_GRAINS;
            sd = sqrt(sd);
            if (k >= 20u) {
                smin = sd < smin ? sd : smin;
                smax = sd > smax ? sd : smax;
            }
        }
        rms = run(&p, 1.0, 1, 0.5, 0, &t);
        printf("  species %u: out of sight %u of %u looks, spread %.2f .. %.2f, pair %.3f vs %.3f, rms %.4f\n", sp,
               out, looks, smin, smax, pair, all, rms);
        CHECK(bad == 0, "species %u: not finite", sp);
        CHECK(rms > 0.001, "species %u: silent (%f RMS)", sp, rms);
        if (sp == 2u) {                       /* GOOSE: passes, out of the window between them, each way in turn */
            printf("  GOOSE: %u looks flying forward, %u back%c", fwd, back, 10);
            CHECK(out * 4u < looks * 3u, "GOOSE: out of sight %u of %u looks", out, looks);
            CHECK(fwd > 5u && back > 5u, "GOOSE: not both ways (%u forward, %u back)", fwd, back);
        } else
            CHECK(out * 3u < looks, "species %u: out of sight %u of %u looks", sp, out, looks);
        if (sp == 4u)
            CHECK(pair < all * 0.5, "JACKDAW: mates %.3f apart, others %.3f", pair, all);
        if (sp == 5u)
            CHECK(smin < smax * 0.5, "SWALLOW: the funnel does not narrow (spread %.2f .. %.2f)", smin, smax);
    }
}

static void test_wet_and_freeze(void)
{
    gr_params_t p;
    uint32_t t = 0;
    double wet, frozen, unfrozen;
    gr_defaults(&p);
    p.mix = 1.0f;
    gr_init(ring, RING_LOG2, 7);
    wet = run(&p, 3.0, 1, 1.0, 0, &t);
    CHECK(wet > 100000.0, "sine in, wet RMS only %f", wet);
    p.freeze = 1;                             /* frozen: silence in, the grains still play the sine */
    frozen = run(&p, 2.0, 0, 1.0, 0, &t);
    CHECK(frozen > wet * 0.25, "frozen: RMS %f (wet was %f)", frozen, wet);
    p.freeze = 0;                             /* recording again: silence fills the buffer, the cloud fades */
    unfrozen = run(&p, 4.0, 0, 0.5, 0, &t);
    CHECK(unfrozen < 1000.0, "unfrozen on silence: RMS %f after the buffer refilled", unfrozen);
}

static void test_no_grains_at_noon(void)
{
    gr_params_t p;
    uint32_t t = 0;
    double rms;
    gr_defaults(&p);
    p.mix = 1.0f;
    p.density = 0.5f;                         /* noon: none */
    gr_init(ring, RING_LOG2, 3);
    rms = run(&p, 2.0, 1, 1.0, 0, &t);
    CHECK(rms == 0.0, "density at noon: %f RMS of grains", rms);
}

/* cloud_dsp.c alone (as Clouds' player, without murmur's options): the steady rate with no grain wanted (overlap 0:
 * DENS just left of noon) counts the samples since the last grain on and on. It wrapped negative after ~13.5 h (an
 * overflow, which the sanitizer stops at), and no steady grain started for as long again: now it is held under it, and
 * a grain starts as soon as one is wanted */
#include "cloud_dsp.c"
static void test_steady_count(void)
{
    static cl_t c;
    static int16_t rg[8192];
    cl_par_t par;
    int32_t l[32], r[32];
    uint32_t i, on = 0;
    memset(&par, 0, sizeof par);
    cl_init(&c, 1);
    par.size = 256;
    par.ratio = 65536u;
    par.window = 32768;
    par.steady = 1;                           /* overlap 0: none wanted */
    c.phasor = 0x7FFFFF00 - 16;               /* (as after ~13.5 h of that) */
    for (i = 0; i < 16u; i++) {               /* (512 samples: past where it wrapped) */
        memset(l, 0, sizeof l);
        memset(r, 0, sizeof r);
        cl_play(&c, &par, rg, 8191u, 0u, l, r, 32u);
    }
    CHECK(c.phasor >= 0x7FFFFF00 - 16 && c.phasor <= 0x7FFFFF20, "steady, none wanted: count %d", (int)c.phasor);
    par.overlap = 65536;                      /* wanted again */
    memset(l, 0, sizeof l);
    memset(r, 0, sizeof r);
    cl_play(&c, &par, rg, 8191u, 0u, l, r, 32u);
    for (i = 0; i < CL_NG; i++)
        on += c.g[i].on;
    CHECK(on > 0u && c.phasor < 32, "steady, wanted again: %u grains, count %d", on, (int)c.phasor);
}

/* flock.c alone: the species' clock. STARLING's skitter and GOOSE's arms took their phases from it (times a rate), and
 * fl_sin brings its argument in a turn at a time, so each took longer as the clock ran on: VAST (STARLING's waves at
 * full tilt) overran on the FM-1 after ~10 min. And at 65,536 s (~18 h) the clock stopped (dt under half a step of its
 * float), and the waves and turns with it. Now those phases wrap, and the clock is kept under 256 s, the times read
 * against it moving with it */
#define GR_FAR(fn) fn
#include "flock.c"
static void test_species_clock(void)
{
    const float dt = FL_DT;
    uint32_t sp, n, events, bad, end = (uint32_t)(20.0f * 3600.0f / dt), last = (uint32_t)(19.0f * 3600.0f / dt);
    for (sp = SP_STARLING; sp <= SP_DUNLIN; sp++) {   /* 20 h of it: the clock and the phases in bounds, and the
                                                       * waves (STARLING) or turns (DUNLIN) still coming in the last hour */
        flock_init(9u);
        F.species = (uint8_t)sp;
        events = bad = 0;
        for (n = 0; n < end; n++) {
            int calm = F.wave_v == 0.0f;
            sp_prep(0.4f, dt);
            if (n >= last)
                events += sp == SP_STARLING ? calm && F.wave_v != 0.0f : F.turn_t0 == F.sp_t;
            bad += !(F.sp_t >= 0.0f && F.sp_t < 256.0f) || !(F.sk_ph >= 0.0f && F.sk_ph <= 6.2831853f) ||
                   !(F.arm_ph >= 0.0f && F.arm_ph <= 6.2831853f);
        }
        printf("  species %u, 20 h of its clock: %u %s in the last hour, at %.1f s\n", sp, events,
               sp == SP_STARLING ? "waves" : "turns", (double)F.sp_t);
        CHECK(bad == 0, "species %u: the clock or a phase out of bounds %u times in 20 h", sp, bad);
        CHECK(events > (sp == SP_STARLING ? 250u : 1000u), "species %u: %u events in the 20th hour", sp, events);
    }
    for (sp = SP_STARLING; sp <= SP_DUNLIN; sp++) {   /* across the clock's wrap: a turn under way goes on, and the next
                                                       * wave or turn comes when it was due */
        float age = 0.49f, was;
        uint32_t wraps = 0;
        flock_init(9u);
        F.species = (uint8_t)sp;
        F.sp_t = 255.99f;
        F.turn_t0 = 255.5f;
        F.sp_next = 256.8f;                   /* (due in 0.81 s: the 280th step) */
        for (n = 1, bad = 0; n < 1000u; n++) {
            was = F.sp_t;
            sp_prep(0.4f, dt);
            wraps += F.sp_t < was;
            if (sp == SP_STARLING ? F.wave_v != 0.0f : F.turn_t0 == F.sp_t)
                break;
            age += dt;
            bad += fabsf(F.sp_t - F.turn_t0 - age) > dt / 6.0f;
        }
        CHECK(wraps == 1u, "species %u: the clock wrapped %u times, at %f now", sp, wraps, (double)F.sp_t);
        CHECK(n >= 279u && n <= 281u, "species %u: due at the 280th step, came at the %uth", sp, n);
        CHECK(bad == 0, "species %u: the turn's age jumped %u times across the wrap", sp, bad);
    }
}

static void test_deterministic(void)
{
    gr_params_t p;
    uint32_t h1 = 2166136261u, h2 = 2166136261u, t = 0;
    gr_defaults(&p);
    gr_init(ring, RING_LOG2, 42);
    run(&p, 1.5, 1, 1.0, &h1, &t);
    t = 0;
    gr_init(ring, RING_LOG2, 42);
    run(&p, 1.5, 1, 1.0, &h2, &t);
    CHECK(h1 == h2, "same seed, different output (%08x %08x)", h1, h2);
}

/* the flock stays inside its window and moves when it should */
static void test_flock(void)
{
    gr_params_t p;
    gr_bird_t a[GR_MAX_GRAINS], b[GR_MAX_GRAINS];
    uint32_t t = 0, i, n, moved = 0, outside = 0;
    gr_defaults(&p);
    p.position = 0.5f;
    p.width = 0.2f;
    p.swirl = 0.8f;
    gr_init(ring, RING_LOG2, 5);
    run(&p, 3.2, 1, 0.5, 0, &t);              /* (past the buffer's 2.97 s: the window is no longer scaled to it) */
    n = gr_flock(a, GR_MAX_GRAINS);
    CHECK(n == GR_MAX_GRAINS, "%u birds", n);
    for (i = 0; i < n; i++) {
        double pos = a[i].pos / 65535.0;
        outside += !a[i].out && (pos < 0.399 || pos > 0.601);   /* (one swooped out is unseen and silent) */
    }
    CHECK(outside == 0, "%u birds in sight outside the window 0.4..0.6", outside);
    run(&p, 0.3, 1, 0.1, 0, &t);
    gr_flock(b, GR_MAX_GRAINS);
    for (i = 0; i < n; i++)
        moved += a[i].pos != b[i].pos || a[i].pan != b[i].pan;
    CHECK(moved > n / 2u, "swirl 0.8: only %u of %u birds moved", moved, n);

    p.swirl = 0.0f;                           /* still */
    gr_flock(a, GR_MAX_GRAINS);
    run(&p, 0.5, 1, 0.1, 0, &t);
    gr_flock(b, GR_MAX_GRAINS);
    moved = 0;
    for (i = 0; i < n; i++)
        moved += a[i].pos != b[i].pos || a[i].pan != b[i].pan;
    CHECK(moved == 0, "swirl 0: %u birds moved", moved);

    p.width = 0.0f;                           /* no window: every bird at POSITION (after WIDTH's glide) */
    run(&p, 0.5, 1, 0.05, 0, &t);
    gr_flock(a, GR_MAX_GRAINS);
    for (i = 0, outside = 0; i < n; i++)
        outside += abs((int)a[i].pos - 32767) > 2;
    CHECK(outside == 0, "width 0: %u birds away from POSITION", outside);

    {                                         /* BIRDS: INSIDE never out of the window; FREE may swoop out, but the
                                               * grains go on (from the birds in sight) and most stay in sight */
        uint32_t k, out_in = 0, out_free = 0, looks = 0;
        gr_stats_t st;
        p.width = 0.3f;
        p.swirl = 1.0f;
        for (k = 0; k < 2u; k++) {
            uint32_t j;
            p.contain = (uint8_t)(k == 0u);
            gr_init(ring, RING_LOG2, 71 + k);
            t = 0;
            run(&p, 3.2, 1, 0.5, 0, &t);
            for (j = 0; j < 200u; j++) {      /* 20 s */
                run(&p, 0.1, 1, 0.1, 0, &t);
                n = gr_flock(a, GR_MAX_GRAINS);
                for (i = 0; i < n; i++) {
                    if (k == 0u)
                        out_in += a[i].out;
                    else
                        out_free += a[i].out, looks++;
                }
            }
            gr_stats(&st);
            CHECK(st.active > 0u, "BIRDS %s: no grains sounding", k ? "FREE" : "INSIDE");
        }
        CHECK(out_in == 0u, "BIRDS INSIDE: %u bird-looks out of the window", out_in);
        CHECK(out_free * 5u < looks, "BIRDS FREE: out of sight too much (%u of %u)", out_free, looks);
        printf("  flock FREE: out of sight %u of %u bird-looks\n", out_free, looks);
        p.contain = 0;
    }
}

/* FORM: the flock in 3D */
static void test_form(void)
{
    gr_params_t p;
    gr_bird_t a[GR_MAX_GRAINS], b[GR_MAX_GRAINS];
    uint32_t t = 0, i, n, s, outside, moved;
    int dmin, dmax;

    gr_defaults(&p);                          /* FORM 0: flat, as before */
    gr_init(ring, RING_LOG2, 43);
    run(&p, 1.0, 1, 0.5, 0, &t);
    n = gr_flock(a, GR_MAX_GRAINS);
    for (i = 0, s = 0; i < n; i++)
        s += a[i].depth != 0;
    CHECK(s == 0, "FORM 0: %u birds have depth", s);

    for (s = 0; s <= GR_FORMS; s++) {         /* the formations: 1/8 (SPHERE) then each next one along the rest */
        p.position = 0.5f;
        p.width = 0.3f;
        p.swirl = 0.7f;
        p.form = s == 0u ? 0.125f : 0.125f + 0.875f * (float)s / (float)(GR_FORMS - 1u);
        if (s == GR_FORMS)
            p.form = 0.9f;                    /* (a morph between two) */
        gr_init(ring, RING_LOG2, 47 + s);
        t = 0;
        run(&p, 3.5, 1, 0.5, 0, &t);          /* (the buffer full: the window as set) */
        n = gr_flock(a, GR_MAX_GRAINS);
        dmin = 127;
        dmax = -127;
        outside = 0;
        for (i = 0; i < n; i++) {
            double pos = a[i].pos / 65535.0;
            outside += !a[i].out && (pos < 0.349 || pos > 0.651);
            if (a[i].depth < dmin)
                dmin = a[i].depth;
            if (a[i].depth > dmax)
                dmax = a[i].depth;
        }
        CHECK(outside == 0, "FORM %.3f: %u birds outside the window", p.form, outside);
        CHECK(dmax - dmin > 60, "FORM %.3f: depth only %d..%d", p.form, dmin, dmax);
        run(&p, 0.4, 1, 0.1, 0, &t);          /* it tumbles */
        gr_flock(b, GR_MAX_GRAINS);
        for (i = 0, moved = 0; i < n; i++)
            moved += a[i].pos != b[i].pos || a[i].pan != b[i].pan || a[i].depth != b[i].depth;
        CHECK(moved > n / 2u, "FORM %.3f: only %u birds moved", p.form, moved);
    }

    gr_defaults(&p);                          /* SWIRL 0: still, but the formation is taken */
    p.swirl = 0.0f;
    p.form = 0.3f;
    gr_init(ring, RING_LOG2, 59);
    t = 0;
    run(&p, 1.0, 1, 0.5, 0, &t);
    n = gr_flock(a, GR_MAX_GRAINS);
    for (i = 0, s = 0; i < n; i++)
        s += a[i].depth != 0;
    CHECK(s > n / 2u, "FORM at SWIRL 0: only %u birds took a depth", s);

}

/* held notes: grains stream at each note's pitch (DENS NONE: the notes alone), and stop when let go */
static uint32_t note_crossings(gr_params_t *p, uint32_t *t)
{
    static int32_t in[512], out[512];
    uint32_t i, k, c = 0;
    int32_t last = 0;
    for (i = 0; i < SR; i += 256u) {          /* a second */
        sine(in, *t, 256u);
        gr_process(p, in, out, 256u);
        *t += 256u;
        for (k = 0; k < 256u; k++) {
            int32_t v = out[2u * k];
            c += (v >= 0) != (last >= 0) && (v > 2000 || v < -2000 || last > 2000 || last < -2000);
            if (v > 2000 || v < -2000)
                last = v;
        }
    }
    return c;
}

static void test_notes(void)
{
    gr_params_t p;
    gr_stats_t st;
    uint32_t t = 0, c0, c12;
    gr_defaults(&p);
    p.density = 0.5f;                         /* NONE: the cloud silent */
    p.mix = 1.0f;                             /* (wet only) */
    p.size = 0.6f;
    p.swirl = 0.0f;
    gr_init(ring, RING_LOG2, 81);
    run(&p, 3.2, 1, 0.1, 0, &t);
    gr_stats(&st);
    CHECK(st.active == 0u, "notes: DENS NONE, no note, but %u grains", st.active);
    p.nnotes = 1;
    p.notes[0] = 0;
    run(&p, 0.5, 1, 0.1, 0, &t);
    gr_stats(&st);
    CHECK(st.active >= 1u && st.active <= 4u, "notes: one held, %u grains (about two)", st.active);
    c0 = note_crossings(&p, &t);
    p.notes[0] = 12;                          /* an octave up: twice the crossings */
    run(&p, 1.0, 1, 0.1, 0, &t);
    c12 = note_crossings(&p, &t);
    CHECK(c12 > c0 * 17u / 10u && c12 < c0 * 23u / 10u, "notes: +12 crosses %u times a second, 0 %u", c12, c0);
    p.nnotes = 3;                             /* a chord: more grains */
    p.notes[1] = 4;
    p.notes[2] = 7;
    run(&p, 1.0, 1, 0.1, 0, &t);
    gr_stats(&st);
    CHECK(st.active >= 3u, "notes: a chord of 3, only %u grains", st.active);
    p.nnotes = 0;                             /* let go: they die away */
    run(&p, 2.0, 1, 0.1, 0, &t);
    gr_stats(&st);
    CHECK(st.active == 0u, "notes: let go, still %u grains", st.active);
}

/* MORPH: the flock wanders between the formations by itself */
static void test_morph(void)
{
    gr_params_t p;
    gr_bird_t a[GR_MAX_GRAINS];
    uint32_t t = 0, i, k, n, seen = 0, outside = 0, free_seen = 0, changes = 0, last = 99;
    float st;
    gr_defaults(&p);
    p.position = 0.5f;
    p.width = 0.3f;
    p.swirl = 0.6f;
    p.morph = 1.0f;                           /* (FORM 0: MORPH alone decides) */
    gr_init(ring, RING_LOG2, 61);
    run(&p, 3.5, 1, 0.5, 0, &t);              /* (the buffer full: the window as set) */
    for (k = 0; k < 120u; k++) {              /* 30 s, looked at every quarter second */
        uint32_t s;
        run(&p, 0.25, 1, 0.1, 0, &t);
        s = gr_form(&st);
        seen |= st > 0.9f ? 1u << s : 0u;
        free_seen += st < 0.1f;
        changes += st > 0.9f && s != last;
        if (st > 0.9f)
            last = s;
        n = gr_flock(a, GR_MAX_GRAINS);
        for (i = 0; i < n; i++)
            outside += !a[i].out && (a[i].pos < (uint16_t)(0.349 * 65535) || a[i].pos > (uint16_t)(0.651 * 65535));
    }
    CHECK(__builtin_popcount(seen) >= 4, "MORPH: only formations %02x held in 30 s", seen);
    CHECK(changes >= 8u, "MORPH: only %u changes of formation in 30 s", changes);
    CHECK(free_seen > 0u, "MORPH: never the free flock in 30 s");
    CHECK(outside == 0u, "MORPH: %u bird-looks outside the window", outside);

    p.morph = 0.0f;                           /* off again: FORM rules (0: the free flock, flat) */
    run(&p, 1.0, 1, 0.1, 0, &t);
    gr_form(&st);
    CHECK(st == 0.0f, "MORPH off, FORM 0: strength %f", st);
}

/* MODE FORWARD / REVERSE: a playhead sweeps the window, the grains start round it */
static void test_motion(void)
{
    gr_params_t p;
    gr_bird_t a[GR_MAX_GRAINS];
    gr_stats_t s;
    uint32_t t = 0, k, i, n, outside = 0, wraps = 0, steps_right = 0, steps;
    int32_t ph, last;
    float st;
    for (k = 1; k <= 2u; k++) {
        gr_defaults(&p);
        p.position = 0.5f;
        p.width = 0.4f;
        p.swirl = 0.0f;                       /* a tight playhead */
        p.motion = (uint8_t)k;
        p.speed = 0.5f;                       /* a sweep in 2 s */
        p.morph = 1.0f;                       /* (MORPH must not apply here) */
        p.form = 0.5f;                        /* (nor FORM) */
        p.density = 0.9f;
        gr_init(ring, RING_LOG2, 71 + k);
        t = 0;
        run(&p, 3.5, 1, 0.5, 0, &t);
        last = gr_playhead();
        CHECK(last >= 0, "motion %u: no playhead", k);
        steps = steps_right = 0;
        for (i = 0; i < 40u; i++) {           /* 4 s: two sweeps */
            run(&p, 0.1, 1, 0.05, 0, &t);
            ph = gr_playhead();
            if ((ph > last ? ph - last : last - ph) > 65535 / 3)
                wraps++;                      /* round from one edge to the other */
            else {
                steps++;
                steps_right += k == 1u ? ph < last : ph > last;   /* forward: toward the newest (pos falling) */
            }
            last = ph;
            n = gr_flock(a, GR_MAX_GRAINS);
            for (uint32_t b = 0; b < n; b++)
                outside += a[b].pos < (uint16_t)(0.299 * 65535) || a[b].pos > (uint16_t)(0.701 * 65535);
            if (i == 20u) {
                for (uint32_t b = 1; b < n; b++)   /* tight: every bird at the playhead (within a few %) */
                    outside += abs((int)a[b].pos - (int)a[0].pos) > 3000 && abs((int)a[b].pos - (int)a[0].pos) < 20000;
            }
        }
        CHECK(steps_right == steps && steps > 30u, "motion %u: %u of %u steps the right way", k, steps_right, steps);
        gr_form(&st);
        CHECK(st == 0.0f, "motion %u: a formation held (%f)", k, st);
        gr_stats(&s);
        CHECK(s.active > 0u, "motion %u: no grains", k);
    }
    CHECK(wraps >= 2u, "motion: the playhead never went round (%u)", wraps);
    CHECK(outside == 0u, "motion: %u birds off the playhead or the window", outside);
    {                                         /* the whole window: a starfield, each star its own speed (parallax),
                                               * not a grid moving as one */
        gr_bird_t a0[GR_MAX_GRAINS];
        double m = 0.0, v = 0.0;
        uint32_t n0, b, near = 0, far = 0;
        gr_defaults(&p);
        p.position = 0.5f;
        p.width = 1.0f;
        p.swirl = 1.0f;
        p.motion = 1;
        p.speed = 0.5f;
        p.density = 0.9f;
        gr_init(ring, RING_LOG2, 91);
        run(&p, 1.0, 1, 0.5, 0, &t);
        n0 = gr_flock(a0, GR_MAX_GRAINS);
        run(&p, 0.2, 1, 0.5, 0, &t);
        n = gr_flock(a, GR_MAX_GRAINS);
        for (b = 0; b < n0 && b < n; b++) {
            double d = ((double)a[b].pos - (double)a0[b].pos) / 65535.0;
            m += d;
            v += d * d;
            near += a[b].depth < -40;
            far += a[b].depth > 40;
        }
        m /= (double)n;
        v = sqrt(v / (double)n - m * m);
        printf("  stars: moved %.3f +- %.3f of the window in 0.2 s; %u near, %u far\n", m, v, near, far);
        CHECK(v > 0.01, "stars: all moving as one (+- %.4f)", v);
        CHECK(near > 2u && far > 2u, "stars: no depth (%u near, %u far)", near, far);
    }
    gr_defaults(&p);                          /* FLOCK again: no playhead */
    run(&p, 0.1, 1, 0.05, 0, &t);
    CHECK(gr_playhead() == -1, "FLOCK: a playhead");
}

/* SCATTER: FWD with a tight playhead, where the sounding grains read: a cluster at 0, spread along the window at 1 */
static uint32_t grain_spread(float scatter, float form, uint8_t motion)
{
    gr_params_t p;
    uint16_t age[GR_MAX_GRAINS];
    uint32_t t = 0, k, i, n, spread_sum = 0, looks = 0;
    gr_defaults(&p);
    p.position = 0.5f;
    p.width = 0.6f;
    p.swirl = 0.0f;
    p.motion = motion;
    p.form = form;
    p.speed = 0.0f;                           /* a slow sweep (20 s): the playhead hardly moves while we look */
    p.scatter = scatter;
    p.density = 1.0f;
    p.size = 0.2f;                            /* short grains: their read point near where they started */
    gr_init(ring, RING_LOG2, 79);
    run(&p, 3.5, 1, 0.5, 0, &t);
    for (k = 0; k < 20u; k++) {
        uint32_t lo = 65535, hi = 0;
        run(&p, 0.05, 1, 0.02, 0, &t);
        n = gr_grain_ages(age, GR_MAX_GRAINS);
        for (i = 0; i < n; i++) {
            lo = age[i] < lo ? age[i] : lo;
            hi = age[i] > hi ? age[i] : hi;
        }
        if (n >= 3u) {
            spread_sum += hi - lo;
            looks++;
        }
    }
    return looks ? spread_sum / looks : 0u;
}

static void test_scatter(void)
{
    uint32_t tight = grain_spread(0.0f, 0.0f, 1), wide = grain_spread(1.0f, 0.0f, 1);
    uint32_t f0 = grain_spread(0.0f, 0.3f, 0), f1 = grain_spread(1.0f, 0.3f, 0);
    CHECK(tight < 4000u, "SCATTER 0, FWD: grains spread over %u/65535 of the buffer", tight);
    CHECK(wide > 4u * tight && wide > 12000u, "SCATTER 1, FWD: grains spread only %u (tight %u)", wide, tight);
    CHECK(f1 > 0u && f0 > 0u, "SCATTER on a formation: no grains (%u, %u)", f0, f1);
}

/* PITCH glides, and a grain already sounding glides with it: one long grain on a frozen 220 Hz sine, PITCH up an
 * octave a tenth of a second in; its zero crossings counted before, just after and late */
static uint32_t crossings(const int32_t *lr, uint32_t a, uint32_t b)
{
    uint32_t n = 0;
    for (; a + 1u < b; a++)
        n += (lr[2u * a] < 0) != (lr[2u * a + 2u] < 0);
    return n;
}

static void test_glide(void)
{
    static int32_t in[512], out[2u * 32768u];
    gr_params_t p;
    uint32_t t = 0, i, before, just_after, late;
    gr_defaults(&p);
    p.density = 0.5f;                         /* (no grains of their own) */
    p.mix = 1.0f;
    p.size = 1.0f;                            /* 32000 samples */
    p.fade_in = p.fade_out = 0.05f;
    p.position = 0.5f;
    p.width = 0.0f;
    gr_init(ring, RING_LOG2, 67);
    for (i = 0; i < 4u * SR; i += 256u) {     /* the buffer full of the sine */
        sine(in, t, 256);
        t += 256;
        gr_process(&p, in, out, 256);
    }
    p.freeze = 1;
    p.trigger = 1;
    gr_process(&p, NULL, out, 4410);          /* the grain, 0.1 s at pitch 0 */
    p.trigger = 0;
    p.pitch = 12.0f;
    gr_process(&p, NULL, out + 2u * 4410u, 32768u - 4410u);
    before = crossings(out, 600, 4400);       /* 3800 samples each */
    just_after = crossings(out, 4410, 4410 + 3800);
    late = crossings(out, 24000, 24000 + 3800);
    CHECK(before > 30u, "glide: %u crossings before", before);
    CHECK(late * 10u >= before * 18u && late * 10u <= before * 22u,
          "glide: the sounding grain %u -> %u crossings (an octave: x2)", before, late);
    CHECK(just_after * 10u < before * 16u, "glide: jumped at once (%u -> %u)", before, just_after);
}

/* the birds that sing are the ones the grains came from: some sing while grains sound */
static void test_singing(void)
{
    gr_params_t p;
    gr_bird_t b[GR_MAX_GRAINS];
    gr_stats_t s;
    uint32_t t = 0, i, n, singing = 0;
    gr_defaults(&p);
    p.density = 0.9f;
    gr_init(ring, RING_LOG2, 9);
    run(&p, 2.0, 1, 0.5, 0, &t);
    n = gr_flock(b, GR_MAX_GRAINS);
    gr_stats(&s);
    for (i = 0; i < n; i++)
        singing += b[i].singing;
    CHECK(s.active > 0, "no grains sounding at density 0.9");
    CHECK(singing > 0 && singing <= s.active, "%u birds singing, %u grains sounding", singing, s.active);
    {                                         /* their levels follow the envelope: some low (fading), some near full */
        uint32_t k, lo = 255, hi = 0;
        for (k = 0; k < 40u; k++) {
            run(&p, 0.02, 1, 0.01, 0, &t);
            n = gr_flock(b, GR_MAX_GRAINS);
            for (i = 0; i < n; i++)
                if (b[i].level) {
                    lo = b[i].level < lo ? b[i].level : lo;
                    hi = b[i].level > hi ? b[i].level : hi;
                }
        }
        CHECK(lo < 100u && hi > 200u, "bird levels only %u..%u (the envelope: low while fading, full between)", lo, hi);
    }
}

static void test_quality(void)
{
    gr_params_t p;
    gr_stats_t s;
    uint32_t t = 0, q;
    for (q = 0; q < GR_QUALITIES; q++) {
        gr_defaults(&p);
        p.quality = (uint8_t)q;
        p.mix = 1.0f;
        gr_init(ring, RING_LOG2, 11);
        double rms = run(&p, 2.0, 1, 1.0, 0, &t);
        gr_stats(&s);
        CHECK(rms > 50000.0, "quality %u: wet RMS %f", q, rms);
        CHECK(s.seconds_x100 >= (297u << q) - 1u && s.seconds_x100 <= (297u << q) + 2u, "quality %u: %u/100 s", q,
              s.seconds_x100);
    }
}

/* one grain's envelope, measured: the buffer filled with a constant and frozen, no grains of their own (DENSITY at
 * noon), one grain triggered; its output (L + R) is then its envelope times a constant. Returns the grain's length
 * in samples; env[] gets the output from the trigger on */
#define ENV_MAX 8192u
static uint32_t one_grain(float fade_in, float fade_out, float curve, float *env)
{
    static int32_t in[512], out[2u * ENV_MAX];
    gr_params_t p;
    uint32_t i, t;
    gr_defaults(&p);
    p.density = 0.5f;
    p.mix = 1.0f;
    p.size = 0.5f;                            /* 441 x 72.5^0.5 = 3755 samples */
    p.fade_in = fade_in;
    p.fade_out = fade_out;
    p.curve = curve;
    p.width = 0.0f;
    gr_init(ring, RING_LOG2, 23);
    for (i = 0; i < 512u; i++)
        in[i] = 2097152;                      /* a quarter of full scale */
    for (t = 0; t < SR; t += 256u)            /* one second of it */
        gr_process(&p, in, out, 256);
    p.freeze = 1;
    p.trigger = 1;
    gr_process(&p, NULL, out, ENV_MAX);
    for (i = 0; i < ENV_MAX; i++)
        env[i] = (float)out[2u * i] + (float)out[2u * i + 1u];
    return (uint32_t)(441.0 * pow(72.5, 0.5));
}

static float env_peak(const float *env, uint32_t n)
{
    float m = 0.0f;
    uint32_t i;
    for (i = 0; i < n; i++)
        if (env[i] > m)
            m = env[i];
    return m;
}

#define NEAR(v, want, tol) (fabs((v) - (want)) <= (tol))
static void test_envelope(void)
{
    static float env[ENV_MAX];
    uint32_t n;
    float pk;

    n = one_grain(0.5f, 0.5f, 0.0f, env);     /* a triangle */
    pk = env_peak(env, ENV_MAX);
    CHECK(pk > 1e6f, "triangle: peak %f", pk);
    CHECK(env[0] < 0.02f * pk, "triangle: starts at %f of the peak", env[0] / pk);
    CHECK(NEAR(env[n / 4u] / pk, 0.5, 0.04), "triangle: %f at a quarter", env[n / 4u] / pk);
    CHECK(NEAR(env[n / 2u] / pk, 1.0, 0.02), "triangle: %f at the middle", env[n / 2u] / pk);
    CHECK(NEAR(env[3u * n / 4u] / pk, 0.5, 0.04), "triangle: %f at three quarters", env[3u * n / 4u] / pk);
    CHECK(env[n + 64u] == 0.0f, "triangle: %f after its end", env[n + 64u] / pk);

    n = one_grain(0.0f, 0.0f, 0.0f, env);     /* no fades: flat (a block) */
    pk = env_peak(env, ENV_MAX);
    CHECK(NEAR(env[1] / pk, 1.0, 0.02) && NEAR(env[n - 2u] / pk, 1.0, 0.02), "block: %f at the start, %f at the end",
          env[1] / pk, env[n - 2u] / pk);

    n = one_grain(0.1f, 0.6f, 0.0f, env);     /* a short fade in, a long fade out: plucked */
    pk = env_peak(env, ENV_MAX);
    CHECK(NEAR(env[n / 20u] / pk, 0.5, 0.05), "plucked: %f halfway up its fade in", env[n / 20u] / pk);
    CHECK(NEAR(env[n / 5u] / pk, 1.0, 0.02), "plucked: %f between the fades", env[n / 5u] / pk);
    CHECK(NEAR(env[7u * n / 10u] / pk, 0.5, 0.05), "plucked: %f halfway down its fade out", env[7u * n / 10u] / pk);

    n = one_grain(0.9f, 0.9f, 0.0f, env);     /* fades past the grain: scaled to share it, a triangle again */
    pk = env_peak(env, ENV_MAX);
    CHECK(NEAR(env[n / 4u] / pk, 0.5, 0.04) && NEAR(env[n / 2u] / pk, 1.0, 0.02), "shared fades: %f, %f",
          env[n / 4u] / pk, env[n / 2u] / pk);

    n = one_grain(0.5f, 0.5f, 1.0f, env);     /* cosine fades: (1 - cos(pi x)) / 2 */
    pk = env_peak(env, ENV_MAX);
    CHECK(NEAR(env[n / 8u] / pk, 0.146, 0.03), "cosine: %f at an eighth (0.146)", env[n / 8u] / pk);
    CHECK(NEAR(env[n / 4u] / pk, 0.5, 0.04), "cosine: %f at a quarter", env[n / 4u] / pk);
}

/* ------------------------------------------------------------------ FX --- */
#define DELAY_LOG2 15u
static int16_t reverb_buf[GR_REVERB_LEN], delay_buf[1u << DELAY_LOG2];
#define FX_MAX 32768u

/* one grain on a constant buffer (as one_grain), with p's FX; env[] gets |L| + |R| from the trigger on */
static void one_grain_fx(gr_params_t *p, float *env)
{
    static int32_t in[512], out[2u * FX_MAX];
    uint32_t i, t;
    p->density = 0.5f;
    p->mix = 1.0f;
    p->size = 0.5f;                           /* 3755 samples */
    p->width = 0.0f;
    p->freeze = 0;                            /* (a p from an earlier call is still frozen) */
    p->trigger = 0;
    gr_init(ring, RING_LOG2, 29);
    gr_fx_init(reverb_buf, delay_buf, DELAY_LOG2);
    for (i = 0; i < 512u; i++)
        in[i] = 2097152;
    for (t = 0; t < SR; t += 256u)
        gr_process(p, in, out, 256);
    p->freeze = 1;
    p->trigger = 1;
    gr_process(p, NULL, out, FX_MAX);
    for (i = 0; i < FX_MAX; i++)
        env[i] = fabsf((float)out[2u * i]) + fabsf((float)out[2u * i + 1u]);
}

static double energy(const float *e, uint32_t a, uint32_t b)
{
    double s = 0.0;
    for (; a < b; a++)
        s += (double)e[a] * e[a];
    return s;
}

static void test_fx(void)
{
    static float env[FX_MAX];
    gr_params_t p;
    uint32_t t = 0, h1 = 2166136261u, h2 = 2166136261u;
    double g, gap, echo, tail;

    gr_defaults(&p);                          /* all FX at zero: the same output with their buffers as without */
    gr_init(ring, RING_LOG2, 31);
    run(&p, 1.5, 1, 1.0, &h1, &t);
    t = 0;
    gr_init(ring, RING_LOG2, 31);
    gr_fx_init(reverb_buf, delay_buf, DELAY_LOG2);
    run(&p, 1.5, 1, 1.0, &h2, &t);
    CHECK(h1 == h2, "FX at zero change the output (%08x %08x)", h1, h2);

    gr_defaults(&p);                          /* the delay: one echo, at its time (0.2 s: 8820 samples) */
    p.dly_mix = 1.0f;
    p.dly_fdbk = 0.0f;
    p.dly_tone = 1.0f;
    p.dly_time = 0.6945f;
    one_grain_fx(&p, env);
    g = energy(env, 0, 3755);
    gap = energy(env, 4200, 8600);
    echo = energy(env, 8820, 8820 + 3755 + 500);
    CHECK(gap < 1e-6 * g, "delay: %g of the grain's energy between it and its echo", gap / g);
    CHECK(echo > 0.5 * g && echo < 2.0 * g, "delay: the echo has %g of the grain's energy", echo / g);

    p.dly_fdbk = 0.6f;                        /* .. and with feedback, a second repeat at twice the time */
    one_grain_fx(&p, env);
    CHECK(energy(env, 17640, 17640 + 4255) > 0.05 * g, "delay: no second repeat with feedback");

    gr_defaults(&p);                          /* the reverb: a tail long after the grain ended */
    p.reverb = 1.0f;
    p.decay = 0.8f;
    one_grain_fx(&p, env);
    g = energy(env, 0, 3755);
    tail = energy(env, 20000, 30000);
    CHECK(tail > 1e-4 * g, "reverb: tail energy %g of the grain's", tail / g);
    p.reverb = 0.0f;
    one_grain_fx(&p, env);
    CHECK(energy(env, 20000, 30000) == 0.0, "reverb off: something after the grain");

    gr_defaults(&p);                          /* everything at its most: loud input, then silence: stays in range */
    p.reverb = p.decay = p.dly_fdbk = p.dly_tone = p.dly_mix = p.detune = p.feedback = 1.0f;
    p.damp = 0.0f;
    p.mix = 1.0f;
    p.density = 1.0f;
    p.grains = GR_MAX_GRAINS;
    gr_init(ring, RING_LOG2, 37);
    gr_fx_init(reverb_buf, delay_buf, DELAY_LOG2);
    t = 0;
    run(&p, 4.0, 1, 1.0, 0, &t);              /* (run checks every sample's range) */
    run(&p, 4.0, 0, 1.0, 0, &t);

    gr_defaults(&p);                          /* DETUNE: a different sound, still deterministic */
    h1 = h2 = 2166136261u;
    gr_init(ring, RING_LOG2, 41);
    t = 0;
    run(&p, 1.5, 1, 1.0, &h1, &t);
    p.detune = 0.7f;
    gr_init(ring, RING_LOG2, 41);
    t = 0;
    run(&p, 1.5, 1, 1.0, &h2, &t);
    CHECK(h1 != h2, "detune changes nothing");
}

/* straight after power-on the buffer is mostly empty: the grains still sound within the first half second */
static void test_sound_from_the_start(void)
{
    gr_params_t p;
    uint32_t t = 0, q;
    for (q = 0; q < GR_QUALITIES; q++) {
        gr_defaults(&p);
        p.quality = (uint8_t)q;
        p.position = 0.9f;                    /* far back: the oldest part, not yet recorded */
        p.mix = 1.0f;
        gr_init(ring, RING_LOG2, 17);
        double rms = run(&p, 0.6, 1, 0.3, 0, &t);
        CHECK(rms > 50000.0, "quality %u, 0.6 s after start: wet RMS %f", q, rms);
    }
}

static void test_pitch_and_feedback_stay_finite(void)
{
    gr_params_t p;
    uint32_t t = 0;
    double rms;
    float pitches[] = {-48.0f, -12.5f, 0.0f, 7.25f, 24.0f, 48.0f};
    uint32_t i;
    for (i = 0; i < sizeof pitches / sizeof pitches[0]; i++) {
        gr_defaults(&p);
        p.pitch = pitches[i];
        p.feedback = 1.0f;
        p.mix = 1.0f;
        p.size = 1.0f;
        p.density = 1.0f;
        p.grains = GR_MAX_GRAINS;
        gr_init(ring, RING_LOG2, 13);
        rms = run(&p, 2.0, 1, 1.0, 0, &t);
        CHECK(rms == rms && rms < 8388608.0, "pitch %.2f, feedback 1: RMS %f", pitches[i], rms);
    }
}

/* DRIVE (each type) and CHORUS: each changes the sound, none goes silent or wild */
static void test_drive_chorus(void)
{
    gr_params_t p;
    uint32_t t, k, h0 = 2166136261u;
    double r0, r;
    gr_defaults(&p);
    p.mix = 1.0f;
    gr_init(ring, RING_LOG2, 11);
    gr_fx_init(reverb_buf, delay_buf, DELAY_LOG2);
    t = 0;
    r0 = run(&p, 4.0, 1, 1.0, &h0, &t);
    for (k = 0; k < 5u; k++) {                /* SOFT HARD FOLD BITS, then CHORUS */
        uint32_t h = 2166136261u;
        gr_defaults(&p);
        p.mix = 1.0f;
        if (k < 4u) {
            p.drive = 0.7f;
            p.drv_mix = 1.0f;
            p.drv_type = (uint8_t)k;
        } else {
            p.ch_mix = 1.0f;
            p.ch_depth = 1.0f;
            p.ch_rate = 0.8f;
        }
        gr_init(ring, RING_LOG2, 11);
        gr_fx_init(reverb_buf, delay_buf, DELAY_LOG2);
        t = 0;
        r = run(&p, 4.0, 1, 1.0, &h, &t);
        printf("  fx %u: rms %.0f (clean %.0f)\n", k, r, r0);
        CHECK(h != h0, "fx %u: the same output as clean", k);
        CHECK(r == r && r > r0 * 0.2 && r < r0 * 6.0, "fx %u: rms %f against clean %f", k, r, r0);
    }
}

int main(void)
{
    test_silence();
    test_dry();
    test_gain();
    test_level();
    test_arp();
    test_wet_and_freeze();
    test_no_grains_at_noon();
    test_steady_count();
    test_species_clock();
    test_deterministic();
    test_flock();
    test_species();
    test_form();
    test_morph();
    test_glide();
    test_motion();
    test_scatter();
    test_notes();
    test_singing();
    test_quality();
    test_sound_from_the_start();
    test_envelope();
    test_fx();
    test_drive_chorus();
    test_pitch_and_feedback_stay_finite();
    if (failures) {
        printf("grain_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("grain_test: all passed\n");
    return 0;
}
