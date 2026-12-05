/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* murmur: live granular murmurations for the M-VAVE FM-1.
 *
 * The sound comes in over USB: a class-compliant audio interface on the FM-1's port (HOME: host mode; the FM-1 gives
 * the port no power), or a computer playing into the FM-1 (device mode, the default). It is recorded into a 2.97 s
 * buffer (5.9 s, 11.9 s at the lower qualities) and a flock of grains wheels through a window of it like a
 * murmuration (dsp/grain.c, dsp/flock.c).
 *
 * Controls
 *   K1..K4      the page's four parameters
 *   EDIT        the next page; SELECT turns through them (GRAIN, ENV, FLOCK, MOTION, OUT, FX, DELAY); MOTION's MODE
 *               MURMUR (the flock; FORM makes it a tumbling 3D formation, MORPH wanders between them) or a FWD / REV
 *               playhead (SPEED its sweep; flock.c)
 *   ENV SEL LFO GLO FX   straight to a page: ENV, FLOCK, MOTION, OUT, FX (FX again: DELAY, and back)
 *   ALGO        POSITION (any page)               PRESET          SWIRL (any page)
 *   REC         FREEZE on / off                   PLAY            one grain now
 *   HOME        USB host mode on / off (an audio interface plugged into the FM-1); held: OPTIONS (SELECT a row,
 *               any knob its value, HOME back): INPUT (COMPUTER / INTERFACE), BIRDS (FREE: the flock may swoop out
 *               of the window and back; INSIDE: kept in it), SAVER (ON: after 30 s untouched, the birds alone
 *               fill the screen; the next touch only wakes it), SCALE (the keys: CHROM, MAJOR, MINOR, PENTA,
 *               MIN PENTA, 4TH+5TH, 5TH+OCT), MIDI CH
 *   keys        held: grains stream at the key's pitch (C4: the sound's own; up to 6 at once), alongside the
 *               cloud at PITCH; OPTIONS' SCALE maps the keys to a scale or to intervals
 *   OCT- OCT+   the keys' octave                  SAVE            keep the settings
 *   MIDI        notes as the keys; CC 20..46 the parameters in page order; CC 64 (sustain) FREEZE
 *
 * Part of the unity build (device/unity.c), after the platform: gfx.c and announce.c are in scope. */
#include "fastmath.h"
#include "dsp/grain.h"

#define RING_LOG2 17u                        /* 131072 samples, 256 KiB: 2.97 s at 44.1 kHz */
static int16_t ring[1u << RING_LOG2] PLAT_POOL;
static int16_t reverb_buf[GR_REVERB_LEN] PLAT_POOL;   /* 32 KiB */
#define DELAY_LOG2 15u                       /* 32768 samples, 64 KiB: 0.74 s; in RAM (the pool is full) */
static int16_t delay_buf[1u << DELAY_LOG2];

/* ------------------------------------------------------------ parameters --- */
/* the parameters, in page order (MIDI CC 20.. follow it) */
enum { P_POS, P_SIZE, P_DENS, P_PITCH, P_FIN, P_FOUT, P_CURVE, P_GRAINS, P_WIDTH, P_SWIRL, P_SPREAD, P_SCATTER, P_MODE,
       P_SPEED, P_FORM, P_MORPH, P_FDBK, P_MIX, P_QUAL, P_DETUNE, P_REVERB, P_DECAY, P_DAMP, P_DTIME, P_DFDBK, P_DTONE,
       P_DMIX, NP };
static const struct {
    const char *name;
    uint8_t max, def;
} PD[NP] = {
    {"POS", 127, 32}, {"SIZE", 127, 57}, {"DENS", 127, 95}, {"PITCH", 96, 48},
    {"FADE IN", 127, 64}, {"FADE OUT", 127, 64}, {"CURVE", 127, 89}, {"GRAINS", GR_MAX_GRAINS, 16},
    {"WIDTH", 127, 38}, {"SWIRL", 127, 51}, {"SPREAD", 127, 76}, {"SCATTER", 127, 20},
    {"MODE", 2, 0}, {"SPEED", 127, 64}, {"FORM", 127, 0}, {"MORPH", 127, 0},
    {"FDBK", 127, 0}, {"MIX", 127, 76}, {"QUAL", 2, 0},
    {"DETUNE", 127, 0}, {"REVERB", 127, 0}, {"DECAY", 127, 64}, {"DAMP", 127, 38},
    {"TIME", 127, 76}, {"REPEATS", 127, 51}, {"TONE", 127, 76}, {"LEVEL", 127, 0},
};
static const char *const MODE_NAME[3] = {"MURMUR", "FWD", "REV"};   /* (grain.h motion: 0 the murmuration) */
#define NONE 0xFFu                           /* an empty knob on a page */
#define NPAGES 7u
enum { PG_GRAIN, PG_ENV, PG_FLOCK, PG_MOTION, PG_OUT, PG_FX, PG_DELAY };
static const char *const PAGE_NAME[NPAGES] = {"GRAIN", "ENV", "FLOCK", "MOTION", "OUT", "FX", "DELAY"};
static const uint8_t PAGE[NPAGES][4] = {{P_POS, P_SIZE, P_DENS, P_PITCH},
                                        {P_FIN, P_FOUT, P_CURVE, P_GRAINS},
                                        {P_WIDTH, P_SWIRL, P_SPREAD, P_SCATTER},
                                        {P_MODE, P_SPEED, P_FORM, P_MORPH},
                                        {P_FDBK, P_MIX, P_QUAL, NONE},
                                        {P_DETUNE, P_REVERB, P_DECAY, P_DAMP},
                                        {P_DTIME, P_DFDBK, P_DTONE, P_DMIX}};

#define SET_MAGIC 0x4D524D38u                /* "MRM8" (MRM7: no options; MRM6: no SCATTER; MRM5: no MOTION; MRM4: no MORPH; MRM3: no FORM; MRM2: no FX; MRM1 had TEXTURE):
                                              * another magic (or a bad value)
                                              * loads the defaults */
typedef struct {
    uint32_t magic;
    uint8_t v[NP];
    int8_t octave;                           /* the keys: -2 .. +2 */
    uint8_t page;
    uint8_t contain;                         /* OPTIONS' BIRDS: 0 FREE (the default), 1 INSIDE */
    uint8_t midi_ch;                         /* OPTIONS: MIDI in on channel 1..16, or 0: all */
    uint8_t saver_off;                       /* OPTIONS' SAVER: 0 ON (the default), 1 OFF. (It fills what was the
                                              * struct's padding, saved as 0: older settings load, the saver on) */
    uint8_t scale;                           /* OPTIONS' SCALE: the keys' (SCALE_*); 0 CHROM */
} settings_t;
#define SET_SIZE_OLD 36u                     /* (settings saved before SCALE: they load, SCALE CHROM) */
static settings_t set;
static uint8_t set_dirty;

/* what the audio interrupt reads: written by the main loop (params_apply), copied once a block */
static gr_params_t live;
static volatile uint32_t trig_req;           /* main loop: one more grain asked */
static uint32_t trig_done;                   /* audio: the requests served */
static volatile uint8_t frozen, panicked;
static uint32_t keys_held;                  /* the panel's keys held (a bit each) */
static int8_t midi_held[GR_NOTES];           /* MIDI notes held (their numbers), .. */
static uint8_t midi_nheld;                       /* .. how many */

/* OPTIONS' SCALE: the keys step through it, a key a step (no dead keys, none doubled), C4 the sound's own pitch;
 * MIDI notes snap down to it. Scales suit a sound on one key centre (a drone, a note); the intervals suit anything,
 * a chord or a progression too, as a grain is the sound moved whole */
#define NSCALES 7u
static const char *const SCALE_NAME[NSCALES] = {"CHROM", "MAJOR", "MINOR", "PENTA", "MIN PENTA", "4TH+5TH",
                                                "5TH+OCT"};
static const uint8_t SCALE_N[NSCALES] = {12, 7, 7, 5, 5, 3, 2};
static const uint8_t SCALE[NSCALES][12] = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, {0, 2, 4, 5, 7, 9, 11},
                                           {0, 2, 3, 5, 7, 8, 10}, {0, 2, 4, 7, 9}, {0, 3, 5, 7, 10}, {0, 5, 7},
                                           {0, 7}};

static int32_t scale_step(int32_t d)         /* the d-th step from C4 (either way), in semitones */
{
    int32_t n = SCALE_N[set.scale], o = d >= 0 ? d / n : -((n - 1 - d) / n);
    return 12 * o + SCALE[set.scale][d - o * n];
}

static int32_t scale_snap(int32_t s)         /* semitones from C4, down to the scale */
{
    int32_t o = s >= 0 ? s / 12 : -((11 - s) / 12), r = s - 12 * o, i, best = 0;
    for (i = 0; i < SCALE_N[set.scale]; i++)
        if (SCALE[set.scale][i] <= r)
            best = SCALE[set.scale][i];
    return 12 * o + best;
}

/* the notes held, for the engine: the keys (by the scale, from C4 = key 7, and the octave) then MIDI's */
static void notes_fill(gr_params_t *p)
{
    uint32_t k, n = 0, i;
    for (k = 0; k < NKEYS && n < GR_NOTES; k++)
        if (keys_held & (1u << k))
            p->notes[n++] = (int8_t)clamp(scale_step((int32_t)k - 7) + 12 * set.octave, -48, 48);
    for (i = 0; i < midi_nheld && n < GR_NOTES; i++)
        p->notes[n++] = (int8_t)clamp(scale_snap((int32_t)midi_held[i] - 60), -48, 48);
    p->nnotes = (uint8_t)n;
}

static float v01(uint32_t p) { return (float)set.v[p] / (float)PD[p].max; }

static void params_apply(void)
{
    gr_params_t p;
    gr_defaults(&p);
    p.position = v01(P_POS);
    p.size = v01(P_SIZE);
    p.density = v01(P_DENS);
    p.fade_in = v01(P_FIN);
    p.fade_out = v01(P_FOUT);
    p.curve = v01(P_CURVE);
    p.width = v01(P_WIDTH);
    p.swirl = v01(P_SWIRL);
    p.form = v01(P_FORM);
    p.morph = v01(P_MORPH);
    p.motion = set.v[P_MODE];
    p.speed = v01(P_SPEED);
    p.scatter = v01(P_SCATTER);
    p.spread = v01(P_SPREAD);
    p.pitch = (float)((int32_t)set.v[P_PITCH] - 48);
    p.feedback = v01(P_FDBK);
    p.mix = v01(P_MIX);
    p.quality = set.v[P_QUAL];
    p.detune = v01(P_DETUNE);
    p.reverb = v01(P_REVERB);
    p.decay = v01(P_DECAY);
    p.damp = v01(P_DAMP);
    p.dly_time = v01(P_DTIME);
    p.dly_fdbk = v01(P_DFDBK);
    p.dly_tone = v01(P_DTONE);
    p.dly_mix = v01(P_DMIX);
    p.grains = set.v[P_GRAINS] ? set.v[P_GRAINS] : 1u;
    p.freeze = frozen;
    p.contain = set.contain;
    p.trigger = 0;
    notes_fill(&p);
    live = p;                                /* (the audio interrupt copies it whole each block) */
}

static void settings_defaults(void)
{
    uint32_t i;
    set.magic = SET_MAGIC;
    for (i = 0; i < NP; i++)
        set.v[i] = PD[i].def;
    set.octave = 0;
    set.page = 0;
    set.contain = 0;
    set.midi_ch = 0;
    set.saver_off = 0;
    set.scale = 0;
}

static void settings_load(void)
{
    uint32_t i;
    int got, ok;
    settings_defaults();                     /* (what an older, shorter save leaves out) */
    got = plat_store_load(OBJ_SETTINGS, &set, sizeof set);
    ok = (got == (int)sizeof set || got == (int)SET_SIZE_OLD) && set.magic == SET_MAGIC &&
             set.octave >= -2 && set.octave <= 2 && set.page < NPAGES && set.contain <= 1u &&
             set.midi_ch <= 16u && set.saver_off <= 1u &&
             set.scale < NSCALES;
    for (i = 0; ok && i < NP; i++)
        ok = set.v[i] <= PD[i].max;
    if (!ok)
        settings_defaults();
}

void app_init(void)
{
    settings_load();
    gr_init(ring, RING_LOG2, 0x4D75726Du);
    gr_fx_init(reverb_buf, delay_buf, DELAY_LOG2);
    params_apply();
    plat_usb_audio_route(1);                 /* the USB audio is the engine's input */
}

/* ----------------------------------------------------------------- audio --- */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    gr_params_t p = live;
    uint32_t t = trig_req, i;
    if (panicked) {
        for (i = 0; i < 2u * n; i++)
            lr[i] = 0;
        return;
    }
    p.trigger = t != trig_done;
    trig_done = t;
    gr_process(&p, plat_usb_audio_in(), lr, n);
    {                                        /* MASTER, in float: no 64-bit multiply here (felucca-bsp docs/CPU.md) */
        const float g = (float)master_q12 * (1.0f / 4096.0f);
        for (i = 0; i < 2u * n; i++)
            lr[i] = (int32_t)((float)lr[i] * g);
    }
}

void app_panic(void) { panicked = 1; }

/* -------------------------------------------------------------------- UI --- */
static struct {
    char msg[2][24];
    uint32_t msg_until;
    uint32_t keys, btn;
    uint32_t touched_at[NP];                 /* a parameter changed: its cell lit for a moment */
    uint8_t host_kind;                       /* the host's device: 0 none, 1 audio, 2 MIDI */
    uint8_t redraw, redraw_params;
    uint32_t pk_rate, drop_rate;             /* the USB input, each second: packets in, and the ring run dry / full */
    uint32_t pk_last, drop_last, rate_t;
    uint32_t home_at;                        /* HOME went down (plat_ms | 1), 0 up; and the hold done with */
    uint32_t touched;                        /* the last key, button or knob (plat_ms): the screen saver's clock */
    uint8_t saver;                           /* the screen saver showing */
    uint8_t wake_clear;                      /* it was just woken: the screen to clear before the next frame */
    uint8_t home_held;
    gr_stats_t st;
} ui;

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b, int plus)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    else if (plus && v > 0)
        *b++ = '+';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

/* FORM as flock.c reads it (fl_form_map): how strongly the formation holds (0..1), and the nearest formation */
#define NFORMS GR_FORMS
static const char *const FORM_NAME[NFORMS] = {"SPHERE", "TORUS", "HELIX", "KNOT", "CUBE", "LISSA",
                                              "WAVE", "GYRO", "BLOOM", "VORTEX", "GALAXY", "HYPER", "ICOSA",
                                              "MOBIUS", "HOPF"};
static uint32_t form_nearest(float *strength)
{
    float f = v01(P_FORM), s = f <= 0.125f ? 0.0f : (f - 0.125f) / 0.875f * (float)(NFORMS - 1);
    *strength = f * 8.0f > 1.0f ? 1.0f : f * 8.0f;
    return (uint32_t)(s + 0.5f);
}

/* x with one decimal under 10 ("2.4"), whole above ("17"), ">99" past 99, then unit ("s") */
static void num1_text(float x, char *b, const char *unit)
{
    char d[4];
    if (x > 99.4f) {
        b[0] = 0;
        text_cat(b, ">99");
    } else if (x >= 9.95f) {
        int_text((int32_t)(x + 0.5f), b, 0);
    } else {
        int32_t t = (int32_t)(x * 10.0f + 0.5f);
        int_text(t / 10, b, 0);
        text_cat(b, ".");
        int_text(t % 10, d, 0);
        text_cat(b, d);
    }
    text_cat(b, unit);
}

/* a parameter's value as the screen shows it */
static void value_text(uint32_t p, char *b)
{
    static const char *const QUAL[3] = {"FULL", "HALF", "LOFI"};
    uint32_t v = set.v[p];
    b[0] = 0;
    switch (p) {
    case P_SIZE: {                           /* 10 ms .. 725 ms: 10 x 72.5^f, as grain.c's curve */
        float ms = 10.0f * fm_exp2f((float)v / 127.0f * 6.1798f);
        int_text((int32_t)(ms + 0.5f), b, 0);
        text_cat(b, "ms");
        break;
    }
    case P_PITCH:
        int_text((int32_t)v - 48, b, 1);
        break;
    case P_QUAL:
        text_cat(b, QUAL[v < 3u ? v : 2u]);
        break;
    case P_GRAINS:
        int_text((int32_t)v, b, 0);
        break;
    case P_DETUNE: {                         /* +-cents, as grain.c: d^2 x 100 */
        float d = (float)v / 127.0f;
        text_cat(b, "+-");
        int_text((int32_t)(d * d * 100.0f + 0.5f), b + 2, 0);
        text_cat(b, "c");
        break;
    }
    case P_DTIME: {                          /* 10 ms .. 740 ms, as grain.c */
        float ms = 10.0f * fm_exp2f((float)v / 127.0f * 6.1798f) * (74.0f / 72.5f);
        int_text((int32_t)(ms + 0.5f), b, 0);
        text_cat(b, "ms");
        break;
    }
    case P_FORM: {                           /* FREE, then the formation it is nearest (FREE>SPH while drawn into it);
                                              * AUTO while MORPH chooses (the view names the formation) */
        float st;
        uint32_t k = form_nearest(&st);
        if (set.v[P_MORPH])
            text_cat(b, "AUTO");
        else if (v == 0u)
            text_cat(b, "FREE");
        else if (st < 1.0f) {
            text_cat(b, ">");
            text_cat(b, FORM_NAME[0]);
        } else
            text_cat(b, FORM_NAME[k]);
        break;
    }
    case P_CURVE:                            /* linear .. cosine */
        if (v == 0u)
            text_cat(b, "LINEAR");
        else if (v == PD[p].max)
            text_cat(b, "COSINE");
        else {
            int_text((int32_t)(v * 100u / PD[p].max), b, 0);
            text_cat(b, "%");
        }
        break;
    case P_DENS: {                           /* grains at once, on average: GRAINS' most (24) x overlap^3, as
                                              * cloud_dsp.c aims, held to GRAINS; left of noon at a steady rate,
                                              * right at random (grain.c's mapping) */
        float d = (float)v / 127.0f * 65535.0f, o, n;
        o = d >= 34734.0f ? (d - 34734.0f) * (138936.0f / 4294967296.0f)
          : d <= 30802.0f ? (30802.0f - d) * (138936.0f / 4294967296.0f) : 0.0f;
        o = o > 1.0f ? 1.0f : o;
        n = (float)GR_MAX_GRAINS * o * o * o;
        n = n > (float)set.v[P_GRAINS] ? (float)set.v[P_GRAINS] : n;
        if (o <= 0.0f)
            text_cat(b, "NONE");
        else {
            text_cat(b, d < 32768.0f ? "STD " : "RND ");
            num1_text(n, b + 4, "");
        }
        break;
    }
    case P_MORPH:                            /* how long each formation holds (flock.c fl_auto_step: its mean) */
        if (v == 0u)
            text_cat(b, "OFF");
        else
            num1_text(0.6f + 11.4f * (1.0f - (float)v / 127.0f), b, "s");
        break;
    case P_SWIRL:                            /* MURMUR: one turn of the formation (flock.c: 0.9 x SWIRL radians a
                                              * second); FWD / REV: the grains' scatter round the playhead, +- seconds
                                              * of the buffer (flock.c fl_motion_step: 0.03 .. 0.5 of the half window) */
        if (set.v[P_MODE]) {                 /* the birds' range round the playhead, as a share of the window either
                                              * side (flock.c: 0.05 .. 1 of the half window: +-2 .. +-50 %) */
            text_cat(b, "+-");
            int_text((int32_t)((0.05f + 0.95f * (float)v / 127.0f) * 50.0f + 0.5f), b + 2, 0);
            text_cat(b, "%");
        } else if (v == 0u)
            text_cat(b, "STILL");
        else
            num1_text(6.2831853f / (0.9f * (float)v / 127.0f), b, "s");
        break;
    case P_MODE:                             /* MURMUR, FWD, REV */
        text_cat(b, MODE_NAME[v < 3u ? v : 0u]);
        break;
    case P_SPEED:                            /* FWD / REV: one sweep of the window, 20 s / 100^speed */
        num1_text(20.0f / fm_powf(100.0f, (float)v / 127.0f), b, "s");
        break;
    case P_SCATTER: {                        /* how far a grain's start may be thrown, either side (flock.c
                                              * flock_next): up to half the window either side (+-50 %); a formation
                                              * up to half its path. murmur's spray: on a little by default, so no
                                              * grain repeats its bird's last */
        float s = (float)v / 127.0f;
        if (v == 0u)
            text_cat(b, "OFF");
        else {
            text_cat(b, "+-");
            int_text((int32_t)(s * 50.0f + 0.5f), b + 2, 0);
            text_cat(b, "%");
        }
        break;
    }
    case P_WIDTH:                            /* the window, in seconds of the buffer (its length at QUAL) */
        num1_text((float)v / 127.0f * 2.972f * (float)(1u << set.v[P_QUAL]), b, "s");
        break;
    case P_DECAY: {                          /* the reverb's tail to -60 dB: Clouds' loop (~15,460 samples, 0.35 s)
                                              * passes its time twice a turn; 3 / -log10(time^2) turns (damping
                                              * shortens the highs' further) */
        float rt = 0.35f + 0.63f * (float)v / 127.0f;
        num1_text(0.35f * 3.0f / (-2.0f * fm_log2f(rt) * 0.30103f), b, "s");
        break;
    }
    case P_DFDBK: {                          /* audible echoes: until -40 dB, at 0.95 x REPEATS round the loop */
        float g = 0.95f * (float)v / 127.0f;
        int32_t n = g <= 0.0f ? 1 : 1 + (int32_t)(-6.643856f / fm_log2f(g));   /* log2(0.01) / log2(g) */
        int_text(n, b, 0);
        text_cat(b, "x");                    /* (the screen: "12x"; the reader says the same) */
        break;
    }
    default:
        int_text((int32_t)(v * 100u / PD[p].max), b, 0);
        text_cat(b, "%");
        break;
    }
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

/* a parameter that does nothing in this MODE: FORM and MORPH in FWD / REV (the flock's), SPEED in MURMUR (the
 * playhead's). Its knob is ignored and the screen greys it; MIDI may still set it, for when the MODE changes */
static int param_off(uint32_t p)
{
    return set.v[P_MODE] ? p == P_FORM || p == P_MORPH : p == P_SPEED;
}

static void param_step(uint32_t p, int32_t e)
{
    int32_t step = e * ((e > 2 || e < -2) && PD[p].max > 24u ? 4 : 1);   /* a fast turn moves further */
    int32_t v = clamp((int32_t)set.v[p] + step, 0, PD[p].max);
    char t[16];
    if (v == set.v[p])
        return;
    set.v[p] = (uint8_t)v;
    set_dirty = 1;
    ui.touched_at[p] = plat_ms() | 1u;
    ui.redraw_params = 1;
    params_apply();
    value_text(p, t);
    if (ann_on())
        ann_say(PD[p].name, t, ANN_NOW);
}

static void page_go(uint32_t pg)
{
    set.page = (uint8_t)(pg % NPAGES);
    ui.redraw_params = 1;
    app_say("PAGE", PAGE_NAME[set.page]);
}

static void page_step(int32_t d)             /* scrolling: d pages on, either way, round */
{
    int32_t pg = ((int32_t)set.page + d % (int32_t)NPAGES + (int32_t)NPAGES) % (int32_t)NPAGES;
    page_go((uint32_t)pg);
}

static void freeze_set(int on)
{
    if (frozen == (on != 0))
        return;
    frozen = (uint8_t)(on != 0);
    params_apply();
    app_say("FREEZE", frozen ? "ON" : "OFF");
}

static void midi_note(int32_t note, int on)  /* a MIDI note held or let go */
{
    uint32_t i;
    for (i = 0; i < midi_nheld && midi_held[i] != note; i++)
        ;
    if (on && i == midi_nheld && midi_nheld < GR_NOTES)
        midi_held[midi_nheld++] = (int8_t)note;
    else if (!on && i < midi_nheld)
        midi_held[i] = midi_held[--midi_nheld];
    else
        return;
    params_apply();
    ui.redraw = 1;
}

static void host_toggle(void)
{
    int on = plat_usb_host_state() == USBH_OFF;
    plat_usb_host(on);
    ui.host_kind = 0;
    app_say("USB HOST", on ? "STARTING" : "OFF");
}

static void host_messages(void)
{
    switch (plat_usb_host_msg()) {
    case USBH_MSG_ON: app_say("USB IN", "PLUG IN INTERFACE"); break;
    case USBH_MSG_OFF: ui.host_kind = 0; app_say("USB", "COMPUTER"); break;
    case USBH_MSG_AUDIO: ui.host_kind = 1; app_say("USB IN", "READY"); break;
    case USBH_MSG_MIDI: ui.host_kind = 2; app_say("USB IN", "MIDI DEVICE"); break;
    case USBH_MSG_NOMIDI: app_say("USB IN", "NOT 16BIT 44.1/48K"); break;
    case USBH_MSG_LOW: app_say("USB IN", "LOW SPEED: NO"); break;
    case USBH_MSG_LOST: ui.host_kind = 0; app_say("USB IN", "DEVICE LOST"); break;
    default: break;
    }
}

static void midi(void)
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = pkt >> 24 & 0x7Fu;
        if (set.midi_ch && st < 0xF0u && (st & 0x0Fu) != set.midi_ch - 1u)   /* OPTIONS' MIDI CH */
            continue;
        if ((st & 0xF0u) == 0x90u || (st & 0xF0u) == 0x80u)
            midi_note((int32_t)d1, (st & 0xF0u) == 0x90u && d2);
        else if ((st & 0xF0u) == 0xB0u) {
            if (d1 >= 20u && d1 < 20u + NP) {
                uint32_t p = d1 - 20u;
                set.v[p] = (uint8_t)((d2 * PD[p].max + 63u) / 127u);
                set_dirty = 1;
                ui.touched_at[p] = plat_ms() | 1u;
                ui.redraw_params = 1;
                params_apply();
            } else if (d1 == 64u) {
                freeze_set(d2 >= 64u);
            }
        }
    }
}

/* ------------------------------------------------------------- options --- */
/* HOME held: the options, over the view and the parameters. SELECT moves between them, any knob changes one, HOME
 * (or a page's button) goes back. INPUT is the USB host mode, never kept (power-on is always the computer); the rest
 * are kept with SAVE, as the parameters are */
#define HOME_HOLD_MS 600u
enum { OPT_INPUT, OPT_BIRDS, OPT_SAVER, OPT_SCALE, OPT_MIDI, NOPT };
static const char *const OPT_NAME[NOPT] = {"INPUT", "BIRDS", "SAVER", "SCALE", "MIDI CH"};
static struct {
    uint8_t on, row;
} opt;

static void opt_text(uint32_t o, char *b)
{
    b[0] = 0;
    switch (o) {
    case OPT_INPUT: text_cat(b, plat_usb_host_state() == USBH_OFF ? "COMPUTER" : "INTERFACE"); break;
    case OPT_BIRDS: text_cat(b, set.contain ? "INSIDE" : "FREE"); break;
    case OPT_SAVER: text_cat(b, set.saver_off ? "OFF" : "ON"); break;
    case OPT_SCALE: text_cat(b, SCALE_NAME[set.scale < NSCALES ? set.scale : 0]); break;
    default:
        if (set.midi_ch)
            int_text((int32_t)set.midi_ch, b, 0);
        else
            text_cat(b, "ALL");
        break;
    }
}

static void opt_open(int on)
{
    opt.on = (uint8_t)(on != 0);
    ui.redraw_params = 1;
    if (on)
        app_say("OPTIONS", OPT_NAME[opt.row]);
}

static void opt_step(int32_t e)              /* a knob on the options: the row's value */
{
    char t[16];
    switch (opt.row) {
    case OPT_INPUT:
        if ((e > 0) == (plat_usb_host_state() == USBH_OFF))
            host_toggle();                   /* (it says what it does) */
        return;
    case OPT_SCALE: {
        int32_t c = clamp((int32_t)set.scale + (e > 0 ? 1 : -1), 0, (int32_t)NSCALES - 1);
        if (c == set.scale)
            return;
        set.scale = (uint8_t)c;
        params_apply();
        break;
    }
    case OPT_SAVER:
        if (set.saver_off == (e < 0))
            return;
        set.saver_off = (uint8_t)(e < 0);
        break;
    case OPT_BIRDS:
        if (set.contain == (e > 0))
            return;
        set.contain = (uint8_t)(e > 0);
        params_apply();
        break;
    default: {
        int32_t c = clamp((int32_t)set.midi_ch + (e > 0 ? 1 : -1), 0, 16);
        if (c == set.midi_ch)
            return;
        set.midi_ch = (uint8_t)c;
        break;
    }
    }
    set_dirty = 1;
    opt_text(opt.row, t);
    app_say(OPT_NAME[opt.row], t);
}

static void opt_row(int32_t e)               /* SELECT on the options: the row, not round */
{
    int32_t r = clamp((int32_t)opt.row + (e > 0 ? 1 : -1), 0, NOPT - 1);
    char t[16];
    if (r == opt.row)
        return;
    opt.row = (uint8_t)r;
    opt_text(opt.row, t);
    if (ann_on())
        ann_say(OPT_NAME[opt.row], t, ANN_NOW);
}

/* a knob's turns; any turn is a touch (the screen saver's clock) */
static int32_t enc_read(int id)
{
    int32_t e = plat_enc(id);
    if (e)
        ui.touched = plat_ms();
    return e;
}

/* ---------------------------------------------------------- screen saver --- */
/* After SAVER_MS with no key, button or knob touched (MIDI does not count: a sequencer may play it for hours), the
 * whole screen shows the flock alone, as the view draws it: across, its place in the window (newest right); down,
 * its stereo place. The next touch only wakes the screen (that press or turn does nothing else). OPTIONS' SAVER */
#define SAVER_MS 30000u
static float glow[GR_MAX_GRAINS];
static void glow_step(const gr_bird_t *b, uint32_t nb);
static void birds_draw(const gr_bird_t *b, uint32_t nb, const int32_t *bx, const int32_t *by, const float *gl);

static void saver_wake(void)
{
    ui.saver = 0;
    ui.touched = plat_ms();
    ui.wake_clear = 1;                       /* (the next frame clears the screen: drawing is app_frame's) */
    ui.redraw = ui.redraw_params = 1;
}

/* while it shows: a new press or a turn anywhere wakes it, and is swallowed */
static void saver_input(void)
{
    static const int ENC[] = {EN_K1, EN_K2, EN_K3, EN_K4, EN_ALGO, EN_PRESET, EN_SELECT};
    uint32_t keys = plat_keys(), btn = plat_buttons(), i;
    int woke = (keys & ~ui.keys) || (btn & ~ui.btn);
    for (i = 0; i < sizeof ENC / sizeof ENC[0]; i++)
        woke |= plat_enc(ENC[i]) != 0;
    ui.keys = keys;                          /* (what is held now does nothing when it is let go, or after) */
    ui.btn = btn;
    if (woke)
        saver_wake();
}

static void saver_draw(void)
{
    gr_bird_t b[GR_MAX_GRAINS];
    int32_t bx[GR_MAX_GRAINS], by[GR_MAX_GRAINS];
    uint32_t nb = gr_flock(b, GR_MAX_GRAINS), band, i;
    glow_step(b, nb);
    for (band = 0; band < 3u; band++) {
        int32_t y0 = (int32_t)band * 80;
        cv_begin(240, 80, C_BLACK);
        for (i = 0; i < nb; i++) {
            bx[i] = 120 - (int32_t)b[i].wx * 112 / 32767;
            by[i] = 120 - (int32_t)b[i].pan * 112 / 32767 - y0;
        }
        birds_draw(b, nb, bx, by, glow);
        cv_blit(0, (uint32_t)y0);
    }
}

static void input(void)
{
    uint32_t keys = plat_keys(), btn = plat_buttons(), k, i;
    int32_t e;
    if ((keys & ~ui.keys) || (btn & ~ui.btn))
        ui.touched = plat_ms();
    if (keys != keys_held) {                 /* the keys held: their notes stream (key 0 is F3) */
        keys_held = keys;
        params_apply();
    }
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        if (opt.on && k != B_HOME && k != B_REC && k != B_PLAY && k != B_SAVE && k != B_OCTDN && k != B_OCTUP)
            opt_open(0);                     /* a page's button (or EDIT) leaves the options, and goes there */
        switch (k) {
        case B_EDIT: page_step(1); break;    /* scrolling (and SELECT, below) */
        case B_ENV: page_go(PG_ENV); break;  /* shortcuts */
        case B_SEL: page_go(PG_FLOCK); break;
        case B_GLO: page_go(PG_OUT); break;
        case B_LFO: page_go(PG_MOTION); break;
        case B_FX: page_go(set.page == PG_FX ? PG_DELAY : PG_FX); break;
        case B_REC: freeze_set(!frozen); break;
        case B_PLAY: trig_req++; break;
        case B_HOME: ui.home_at = plat_ms() | 1u; ui.home_held = 0; break;   /* (a tap or a hold: below) */
        case B_OCTDN:
        case B_OCTUP: {
            int32_t o = clamp(set.octave + (k == B_OCTUP ? 1 : -1), -2, 2);
            char t[4];
            if (o != set.octave) {
                set.octave = (int8_t)o;
                set_dirty = 1;
                params_apply();              /* (the held keys' notes move with it) */
                int_text(o, t, 1);
                app_say("OCTAVE", o ? t : "0");
            }
            break;
        }
        case B_SAVE:
            if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
                set_dirty = 0;
                app_say("SAVED", "");
            } else {
                app_say("SAVE", "FAILED");
            }
            break;
        default: break;
        }
    }
    if (ui.home_at) {                        /* HOME: held, the options; let go before that, the USB host mode (or, on
                                              * the options, back) */
        if (!(btn & (1u << B_HOME))) {
            if (!ui.home_held) {
                if (opt.on)
                    opt_open(0);
                else
                    host_toggle();
            }
            ui.home_at = 0;
        } else if (!ui.home_held && plat_ms() - ui.home_at >= HOME_HOLD_MS) {
            ui.home_held = 1;
            opt_open(1);
        }
    }
    if (opt.on) {                            /* the options: any knob the row's value, SELECT the row */
        for (i = 0; i < 4u; i++)
            if ((e = enc_read(EN_K1 + (int)i)) != 0)
                opt_step(e);
        if ((e = enc_read(EN_ALGO)) != 0)
            opt_step(e);
        if ((e = enc_read(EN_PRESET)) != 0)
            opt_step(e);
        if ((e = enc_read(EN_SELECT)) != 0)
            opt_row(e);
    } else {
        for (i = 0; i < 4u; i++)             /* K1..K4: the page's four (an empty knob: its turns dropped) */
            if ((e = enc_read(EN_K1 + (int)i)) != 0 && PAGE[set.page][i] != NONE && !param_off(PAGE[set.page][i]))
                param_step(PAGE[set.page][i], e);
        if ((e = enc_read(EN_ALGO)) != 0)
            param_step(P_POS, e);
        if ((e = enc_read(EN_PRESET)) != 0)
            param_step(P_SWIRL, e);
        if ((e = enc_read(EN_SELECT)) != 0)
            page_step(e);
    }
    ui.keys = keys;
    ui.btn = btn;
    plat_glow(1);
    {
        static const uint8_t PAGE_BTN[NPAGES] = {NONE, B_ENV, B_SEL, B_LFO, B_GLO, B_FX, B_FX};   /* the page's
                                                                                               * shortcut, lit */
        uint32_t pb = PAGE_BTN[set.page] != NONE ? 1u << PAGE_BTN[set.page] : 0u;
        plat_leds(pb | (frozen ? 1u << B_REC : 0u) | (plat_usb_host_state() != USBH_OFF || opt.on ? 1u << B_HOME : 0u) |
                      (set_dirty ? 1u << B_SAVE : 0u) | (btn & (1u << B_PLAY)),
                  keys_held);
    }
}


/* the header: the name and the input's state, or a message for a moment */
static void draw_header(void)
{
    uint32_t now = plat_ms();
    int state = plat_usb_host_state();
    const char *src = state == USBH_OFF ? "USB: COMPUTER" : state == USBH_LOOKING ? "USB IN: LOOKING"
                    : ui.host_kind == 1 ? "USB IN: AUDIO" : "USB IN: MIDI";
    char rate[24];
    if (state == USBH_CONNECTED && ui.host_kind == 1) {   /* the interface: packets a second (1000 when all come), and
                                                           * dropouts a second when there are any */
        char d[12];
        rate[0] = 0;
        text_cat(rate, "IN ");
        int_text((int32_t)ui.pk_rate, d, 0);
        text_cat(rate, d);
        text_cat(rate, "/s");
        if (ui.drop_rate) {
            text_cat(rate, " DROP ");
            int_text((int32_t)ui.drop_rate, d, 0);
            text_cat(rate, d);
        }
        src = rate;
    }
    cv_begin(240, 32, C_BLACK);
    if (now < ui.msg_until) {
        int32_t x = cv_text(8, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {
        cv_text(8, 6, &FONT_B, APP_NAME, C_WHITE);
        cv_text(232 - text_w(&FONT_XS, src), 11, &FONT_XS, src,
                ui.drop_rate && src == rate ? C_WHITE : state == USBH_CONNECTED && ui.host_kind == 1 ? C_HI : C_GRAY);
    }
    cv_blit(0, 0);
}

/* a .. b by t (0 .. 255), RGB565 */
static uint16_t mix565(uint16_t a, uint16_t b, uint32_t t)
{
    int32_t ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    ar += (br - ar) * (int32_t)t / 255;
    ag += (bg - ag) * (int32_t)t / 255;
    ab += (bb - ab) * (int32_t)t / 255;
    return (uint16_t)(ar << 11 | ag << 5 | ab);
}

/* the murmuration: the buffer (oldest left, now right), the window the flock flies in, the birds (lit: a grain from
 * it sounds now) */
#define VIEW_Y 34
#define VIEW_H 80
/* each bird's highlight: it rises with its grain's envelope (its attack, as it plays) and dies away slowly, back to
 * grey in ~1 s (an exponential, 0.25 s time constant), so grains in quick succession blend into one swell, not a
 * flicker. Stepped once a frame (the view, or the intro) */
static float glow[GR_MAX_GRAINS];
static void glow_step(const gr_bird_t *b, uint32_t nb)
{
    static uint32_t last;
    uint32_t now = plat_ms(), dt = last ? now - last : 33u, i;
    float decay;
    last = now;
    decay = fm_exp2f(-(float)(dt > 200u ? 200u : dt) * (1.4427f / 250.0f));
    for (i = 0; i < nb; i++) {
        float tgt = (float)b[i].level * (1.0f / 255.0f);
        glow[i] = tgt > glow[i] ? tgt : glow[i] * decay;
    }
}

/* the birds at (bx, by) on the canvas: far to near, near ones bigger, grey (far: dimmer), white as they sing (gl);
 * no lines. The view and the intro both draw them so */
#define BIRDS_MAX 64u
static void birds_draw(const gr_bird_t *b, uint32_t nb, const int32_t *bx, const int32_t *by, const float *gl)
{
    uint8_t order[BIRDS_MAX];
    uint32_t i, j;
    if (nb > BIRDS_MAX)
        nb = BIRDS_MAX;
    for (i = 0; i < nb; i++)
        order[i] = (uint8_t)i;
    for (i = 1; i < nb; i++)
        for (j = i; j > 0 && b[order[j - 1]].depth < b[order[j]].depth; j--) {
            uint8_t t = order[j];
            order[j] = order[j - 1];
            order[j - 1] = t;
        }
    for (i = 0; i < nb; i++) {
        uint32_t q = order[i];
        int32_t r = 1 + (127 - b[q].depth) / 100;   /* radius 1 (far) .. 3 (near) */
        if (b[q].out)
            continue;                         /* (swooped out of the window: out of sight till it returns) */
        uint16_t rest = b[q].depth > 40 ? C_DIM : C_GRAY;
        cv_rect(bx[q] - r, by[q] - r, 2 * r + 1, 2 * r + 1,
                gl[q] > 0.01f ? mix565(rest, C_WHITE, (uint32_t)(gl[q] * 255.0f)) : rest);
    }
}

static void draw_view(void)
{
    gr_bird_t b[GR_MAX_GRAINS];
    uint32_t x, i, nb, len = ui.st.ring_len, fill = ui.st.fill_q16;
    int32_t mid = VIEW_H / 2, cx, half;
    float c = v01(P_POS) * (float)fill / 65536.0f, w = v01(P_WIDTH) * (float)fill / 65536.0f;
    cv_begin(240, VIEW_H, C_BLACK);
    cx = 239 - (int32_t)(c * 239.0f);
    half = (int32_t)(w * 239.0f * 0.5f);
    cv_rect(cx - half, 0, 2 * half + 1, VIEW_H, C_LINE);   /* the window */
    for (x = 0; x < 240u; x++) {             /* the buffer, a column per 1/240 of it */
        int16_t mn, mx;
        int32_t y0, y1;
        gr_span((239u - x) * len / 240u, (240u - x) * len / 240u, &mn, &mx);
        y0 = mid - (int32_t)mx * (mid - 2) / 32768;
        y1 = mid - (int32_t)mn * (mid - 2) / 32768;
        if (y1 > y0)
            cv_rect((int32_t)x, y0, 1, y1 - y0, C_DIM);
        else
            cv_pset((int32_t)x, mid, C_DIM);
    }
    nb = gr_flock(b, GR_MAX_GRAINS);         /* (FWD / REV: the birds riding it show the playhead; no line drawn) */
    glow_step(b, nb);
    {
        int32_t bx[GR_MAX_GRAINS], by[GR_MAX_GRAINS];
        float st;
        uint32_t k = gr_form(&st);           /* (the engine's: FORM's, or MORPH's of the moment) */
        if (set.v[P_MORPH] && st > 0.5f)     /* MORPH: the formation it is in, named */
            cv_text(232 - text_w(&FONT_XS, FORM_NAME[k]), 2, &FONT_XS, FORM_NAME[k], C_GRAY);
        for (i = 0; i < nb; i++) {
            bx[i] = 239 - (int32_t)((uint32_t)b[i].pos * 239u / 65535u);
            by[i] = mid - (int32_t)b[i].pan * (mid - 4) / 32767;
        }
        birds_draw(b, nb, bx, by, glow);
    }
    if (frozen)
        cv_text(4, 2, &FONT_XS, "FROZEN", C_HI);
    cv_blit(0, VIEW_Y);
}

/* a grain's envelope at x (0..1 through the grain), as cloud_dsp.c's CL_FADES makes it: 0..1 */
static float envelope_at(float x)
{
    float fi = v01(P_FIN), fo = v01(P_FOUT), c = v01(P_CURVE), e = 1.0f;
    if (fi + fo > 1.0f) {                    /* they share the grain */
        float s = fi + fo;
        fi /= s;
        fo = 1.0f - fi;
    }
    if (x < fi)
        e = x / fi;
    if (1.0f - x < fo && (1.0f - x) / fo < e)
        e = (1.0f - x) / fo;
    {                                        /* toward the cosine: (1 - cos(pi e)) / 2 = sin^2(pi e / 2) */
        float s = fm_sinf(e * 1.5707963f);
        e += c * (s * s - e);
    }
    return e;
}

/* the page's four parameters: name, value, a bar; on ENV, the grain's envelope under them */
static void draw_params(void)
{
    uint32_t i, now = plat_ms();
    char t[16];
    cv_begin(240, 80, C_BLACK);
    {                                        /* the pages' names, this one lit, spread evenly across by their widths */
        int32_t total = 0, x = 4, gap;
        for (i = 0; i < NPAGES; i++)
            total += text_w(&FONT_XS, PAGE_NAME[i]);
        gap = (232 - total) / (int32_t)(NPAGES - 1u);
        for (i = 0; i < NPAGES; i++) {
            cv_text(x, 0, &FONT_XS, PAGE_NAME[i], i == set.page ? C_WHITE : C_DIM);
            x += text_w(&FONT_XS, PAGE_NAME[i]) + gap;
        }
    }
    if (set.page == PG_ENV) {                /* ENV: the envelope, 12 px tall across the band's foot */
        int32_t x, py = -1;
        for (x = 0; x < 232; x++) {
            int32_t y = 79 - (int32_t)(envelope_at((float)x / 231.0f) * 11.0f + 0.5f);
            if (py >= 0)
                cv_line(4 + x - 1, py, 4 + x, y, C_HI);
            py = y;
        }
    }
    for (i = 0; i < 4u; i++) {
        uint32_t p = PAGE[set.page][i];
        int32_t x = 4 + (int32_t)i * 59, wbar = 54;
        int lit;
        if (p == NONE)
            continue;
        if (param_off(p)) {                  /* not in this MODE: greyed, "--", its knob does nothing */
            cv_text(x, 20, &FONT_XS, PD[p].name, C_DIM);
            cv_text(x, 36, &FONT_S, "--", C_DIM);
            cv_rect(x, 62, wbar, 4, C_LINE);
            continue;
        }
        lit = ui.touched_at[p] && now - ui.touched_at[p] < 400u;
        cv_text(x, 20, &FONT_XS, PD[p].name, lit ? C_HI : C_GRAY);
        value_text(p, t);
        cv_text(x, 36, &FONT_S, t, lit ? C_WHITE : C_HI);
        cv_rect(x, 62, wbar, 4, C_LINE);
        cv_rect(x, 62, (int32_t)set.v[p] * wbar / PD[p].max, 4, lit ? C_WHITE : C_HI);
    }
    cv_blit(0, 120);
}

/* the options, over the view and the parameters (rows 26 px apart: two in each band), a row lit */
static void draw_options(void)
{
    uint32_t band, o;
    char t[16];
    for (band = 0; band < 2u; band++) {
        cv_begin(240, 80, C_BLACK);
        if (band == 0u)
            cv_text(4, 0, &FONT_XS, "OPTIONS", C_WHITE);
        else
            cv_text(4, 66, &FONT_XS, "SELECT ROW  KNOB VALUE  HOME BACK", C_DIM);
        for (o = band * 2u; o < NOPT && o < (band == 0u ? 2u : 5u); o++) {   /* two rows above, three below */
            int32_t y = band == 0u ? 16 + (int32_t)o * 28 : 1 + (int32_t)(o - 2u) * 21, lit = o == opt.row;
            if (lit)
                cv_rect(0, y - 2, 240, band == 0u ? 24 : 21, C_LINE);
            cv_text(12, y, &FONT_S, OPT_NAME[o], lit ? C_WHITE : C_GRAY);
            opt_text(o, t);
            cv_text(228 - text_w(&FONT_S, t), y, &FONT_S, t, lit ? C_WHITE : C_HI);
        }
        cv_blit(0, band == 0u ? VIEW_Y : 120u);
    }
}

/* the footer: the input's level, the buffer, the keys' transposition and octave, grains sounding */
static void draw_footer(void)
{
    char t[16], o[8];
    int32_t lvl = ui.st.in_peak >> 16;       /* 0..127 */
    cv_begin(240, 34, C_BLACK);
    cv_text(4, 2, &FONT_XS, "IN", C_GRAY);
    cv_rect(22, 6, 60, 6, C_LINE);
    cv_rect(22, 6, lvl > 120 ? 60 : lvl * 60 / 120, 6, lvl > 120 ? C_WHITE : C_HI);
    {                                        /* the buffer's length: "2.9s" */
        char s[12], d[4];
        int_text((int32_t)(ui.st.seconds_x100 / 100u), s, 0);
        int_text((int32_t)(ui.st.seconds_x100 % 100u / 10u), d, 0);
        text_cat(s, ".");
        text_cat(s, d);
        text_cat(s, "s");
        cv_text(92, 2, &FONT_XS, "BUF", C_GRAY);
        cv_text(118, 2, &FONT_XS, s, C_HI);
    }
    cv_text(4, 18, &FONT_XS, "KEYS", C_GRAY);
    cv_text(34, 18, &FONT_XS, SCALE_NAME[set.scale], keys_held || midi_nheld ? C_WHITE : C_HI);   /* (lit: playing) */
    int_text(set.octave, o, 1);
    cv_text(96, 18, &FONT_XS, "OCT", C_GRAY);
    cv_text(122, 18, &FONT_XS, set.octave ? o : "0", C_HI);
    int_text((int32_t)ui.st.active, t, 0);
    cv_text(150, 2, &FONT_XS, "GRAINS", C_GRAY);
    cv_text(200, 2, &FONT_XS, t, C_HI);
    cv_text(150, 18, &FONT_XS, frozen ? "FROZEN" : "LIVE", frozen ? C_WHITE : C_GRAY);
    cv_blit(0, 204);
}

/* ----------------------------------------------------------------- intro --- */
/* The boot screen and the intro: a murmuration, drawn as the view draws its birds, streaming in from the bottom right,
 * once clockwise round the word MURMUR and back out the bottom right. Scripted, the same at every boot (a fixed seed,
 * stepped at a fixed 1/120 s however fast the screen draws). Each bird follows a lead's path a little behind it (its
 * own lag, up to IN_LAG), so the flock draws out into a flowing ribbon along the path rather than a ball, with its own
 * slowly turning offset across it (the ribbon thickens and thins), separation from its neighbours and a little
 * jitter. Their depth rolls through in slow waves, and a ripple of light runs round (white, back to grey as the
 * view's singing birds do). app_splash draws its first frame while the FM-1 boots; app_frame plays it for INTRO_MS
 * (any key or button skips). */
#define INTRO_MS 4600u
#define IN_N 64
#define IN_DT (1.0f / 120.0f)
#define IN_CX 120.0f                         /* the word's centre */
#define IN_CY 120.0f
#define IN_A0 0.7853982f                     /* the ellipse's bottom right (angles run clockwise on screen: y down) */
#define IN_IN 0.7f                           /* seconds: the approach, */
#define IN_LAP 2.4f                          /* the lap, */
#define IN_LAG 0.75f                         /* the last bird's lag behind the lead */
static struct {
    float x[IN_N], y[IN_N], vx[IN_N], vy[IN_N], gl[IN_N];
    float lag[IN_N], rad[IN_N], ph[IN_N], spin[IN_N];
    float t;                                 /* seconds simulated */
    uint32_t rng, t0, steps;
    uint8_t on;
} intro;

static float in_rand(void)                   /* -0.5 .. 0.5 */
{
    intro.rng = intro.rng * 1664525u + 1013904223u;
    return (float)(intro.rng >> 8) * (1.0f / 16777216.0f) - 0.5f;
}

/* the lead: from off the corner onto the word's ellipse, once round it clockwise (under, up the left, over, down the
 * right), and away out the corner; before 0 and after the end it carries on along the same lines */
static void intro_lead(float t, float *ax, float *ay)
{
    float ex = IN_CX + 106.0f * fm_cosf(IN_A0), ey = IN_CY + 70.0f * fm_sinf(IN_A0);
    if (t < IN_IN) {                         /* in, easing onto the ellipse */
        float u = t / IN_IN;
        u = u * (2.0f - u);
        *ax = 290.0f + (ex - 290.0f) * u;
        *ay = 290.0f + (ey - 290.0f) * u;
    } else if (t < IN_IN + IN_LAP) {
        float a = IN_A0 + (t - IN_IN) * (6.2831853f / IN_LAP);
        *ax = IN_CX + 106.0f * fm_cosf(a);
        *ay = IN_CY + 70.0f * fm_sinf(a);
    } else {                                 /* out, speeding up */
        float u = (t - IN_IN - IN_LAP) / 0.7f;
        u = u * (1.0f + u);
        *ax = ex + (290.0f - ex) * u;
        *ay = ey + (290.0f - ey) * u;
    }
}

/* where bird i is headed at time t: the lead, its lag behind, and its offset across the ribbon */
static void intro_target(uint32_t i, float t, float *tx, float *ty)
{
    float a = intro.ph[i] + t * intro.spin[i], r = intro.rad[i] * (0.7f + 0.5f * fm_sinf(t * 1.7f + intro.lag[i] * 6.0f));
    intro_lead(t - intro.lag[i], tx, ty);
    *tx += r * fm_cosf(a);
    *ty += r * 0.8f * fm_sinf(a);
}

static void intro_init(void)
{
    uint32_t i;
    intro.rng = 0x4D75726Du;
    intro.t = 0.0f;
    intro.steps = 0;
    for (i = 0; i < IN_N; i++) {
        float u = ((float)i + 0.5f + in_rand()) / (float)IN_N, px, py;
        intro.lag[i] = IN_LAG * u * u * 0.6f + IN_LAG * u * 0.4f;   /* (denser at the head) */
        intro.rad[i] = 4.0f + 16.0f * (in_rand() + 0.5f);
        intro.ph[i] = 6.2831853f * (in_rand() + 0.5f);
        intro.spin[i] = 1.5f + 2.0f * in_rand();
        intro_target(i, 0.0f, &intro.x[i], &intro.y[i]);
        intro_target(i, -IN_DT, &px, &py);
        intro.vx[i] = (intro.x[i] - px) / IN_DT;
        intro.vy[i] = (intro.y[i] - py) / IN_DT;
        intro.gl[i] = 0.0f;
    }
}

static void intro_step(void)
{
    float dt = IN_DT;
    uint32_t i, j;
    intro.t += dt;
    for (i = 0; i < IN_N; i++) {
        float tx, ty, px, py, dvx, dvy;
        intro_target(i, intro.t, &tx, &ty);
        intro_target(i, intro.t - dt, &px, &py);
        dvx = (tx - px) / dt + (tx - intro.x[i]) * 5.0f;   /* the path's own velocity, and back toward it */
        dvy = (ty - py) / dt + (ty - intro.y[i]) * 5.0f;
        for (j = 0; j < IN_N; j++) {         /* separation */
            float qx, qy, d2;
            if (j == i)
                continue;
            qx = intro.x[i] - intro.x[j];
            qy = intro.y[i] - intro.y[j];
            d2 = qx * qx + qy * qy;
            if (d2 < 25.0f) {
                dvx += qx * 6.0f;
                dvy += qy * 6.0f;
            }
        }
        dvx += in_rand() * 40.0f;
        dvy += in_rand() * 40.0f;
        intro.vx[i] += (dvx - intro.vx[i]) * 8.0f * dt;   /* steered, not sprung: no overshoot */
        intro.vy[i] += (dvy - intro.vy[i]) * 8.0f * dt;
        intro.x[i] += intro.vx[i] * dt;
        intro.y[i] += intro.vy[i] * dt;
    }
}

/* the whole screen, three bands of 80 rows: the word, and the birds as the view draws them */
static void intro_draw(void)
{
    gr_bird_t b[IN_N];
    int32_t bx[IN_N], by[IN_N], wd = text_w(&FONT_L, APP_NAME);
    uint32_t band, i;
    for (i = 0; i < IN_N; i++) {
        /* depth: slow waves rolling through the flock; light: a ripple running round the word, each bird lit as it
         * passes, falling back to grey over ~1 s */
        float x = intro.x[i], y = intro.y[i], d = fm_sinf(x * 0.035f + y * 0.02f - intro.t * 2.2f);
        float rx = x - IN_CX, ry = y - IN_CY, r = fm_sqrtf(rx * rx + ry * ry) + 1e-3f;
        float w = (rx * fm_cosf(-intro.t * 3.0f) + ry * fm_sinf(-intro.t * 3.0f)) / r;   /* cos(its angle - the
                                                                                          * ripple's) */
        float lit = intro.t > 1.0f && w > 0.92f ? (w - 0.92f) * 12.5f : 0.0f;
        b[i].depth = (int8_t)(d * 127.0f);
        b[i].out = 0;
        intro.gl[i] = lit > intro.gl[i] ? lit : intro.gl[i] * 0.94f;
    }
    for (band = 0; band < 3u; band++) {
        int32_t y0 = (int32_t)band * 80;
        cv_begin(240, 80, C_BLACK);
        if (band == 1u)
            cv_text((240 - wd) / 2, 120 - y0 - 16, &FONT_L, APP_NAME, APP_SPLASH_RGB);
        for (i = 0; i < IN_N; i++) {
            bx[i] = (int32_t)intro.x[i];
            by[i] = (int32_t)intro.y[i] - y0;
        }
        birds_draw(b, IN_N, bx, by, intro.gl);
        cv_blit(0, (uint32_t)y0);
    }
}

void app_splash(void)                        /* the boot screen: the intro's first frame */
{
    intro_init();
    intro_draw();
}

void app_ui_init(void)
{
    intro.on = 1;                            /* the intro plays first (app_frame) */
    intro.t0 = plat_ms();
    ui.touched = intro.t0;
    ui.saver = 0;
    ui.redraw = ui.redraw_params = 1;
}

/* the platform's input between frames (most of the time): the same as a frame's, the screen saver's and the intro's
 * included, so a touch then wakes the saver (and does nothing else), and one in the intro only skips it */
void app_input_only(void)
{
    if (intro.on)
        return;                              /* (app_frame: any key or button ends it, and is swallowed) */
    if (ui.saver)
        saver_input();
    else
        input();
}

void app_frame(void)
{
    static uint32_t frame, last_msg;
    uint32_t now = plat_ms();
    if (intro.on) {                          /* the intro: until its time is up, or any key or button */
        if (now - intro.t0 < INTRO_MS && !plat_buttons() && !plat_keys()) {
            uint32_t due = (now - intro.t0) * 120u / 1000u;   /* (fixed steps: the same flight however fast it draws) */
            while (intro.steps < due && intro.steps < (INTRO_MS * 120u / 1000u)) {
                intro_step();
                intro.steps++;
            }
            intro_draw();
            midi();                          /* (MIDI drained meanwhile; the sound already plays) */
            return;
        }
        intro.on = 0;
        ui.keys = plat_keys();               /* (the key or button that skipped it does nothing else) */
        ui.btn = plat_buttons();
        lcd_fill(0, 0, 240, 240, C_BLACK);
        ui.redraw = ui.redraw_params = 1;
        ui.touched = now;
    }
    if (ui.wake_clear) {
        ui.wake_clear = 0;
        lcd_fill(0, 0, 240, 240, C_BLACK);
    }
    if (ui.saver) {                          /* the screen saver: the birds alone, till a touch */
        saver_input();
        midi();
        host_messages();
        if (ui.saver && ++frame % 2u == 0u)
            saver_draw();
        if (ui.saver)
            return;
        ui.wake_clear = 0;                   /* (woken just now, in this frame) */
        lcd_fill(0, 0, 240, 240, C_BLACK);
    } else if (!set.saver_off && now - ui.touched >= SAVER_MS) {
        ui.saver = 1;
        lcd_fill(0, 0, 240, 240, C_BLACK);
        return;
    }
    input();
    midi();
    host_messages();
    if (ann_on())
        ann_tick(now);
    if (ui.msg_until && now >= ui.msg_until) {
        ui.msg_until = 0;
        ui.redraw = 1;
    }
    if (++frame % 2u == 0u) {                /* the murmuration and the footer: ~30 frames a second */
        gr_stats(&ui.st);
        if (opt.on)
            draw_options();                  /* (redrawn as often: INPUT follows the host's state) */
        else
            draw_view();
        draw_footer();
    }
    if (now - ui.rate_t >= 1000u) {          /* the USB input's counts, each second */
        plat_usb_audio_stats_t s;
        uint32_t drops;
        plat_usb_audio_stats(&s);
        drops = s.out_underruns + s.out_overruns;
        ui.pk_rate = (s.out_packets - ui.pk_last) * 1000u / (now - ui.rate_t);
        ui.drop_rate = drops - ui.drop_last;
        ui.pk_last = s.out_packets;
        ui.drop_last = drops;
        ui.rate_t = now;
    }
    if (ui.redraw || frame - last_msg >= 30u) {   /* the header: on a change, and twice a second (the host's state) */
        ui.redraw = 0;
        last_msg = frame;
        draw_header();
    }
    {
        static uint32_t lit_until;           /* a touched cell's light goes out */
        uint32_t i;
        for (i = 0; i < NP; i++)
            if (ui.touched_at[i] && now - ui.touched_at[i] < 450u && ui.touched_at[i] + 420u > lit_until)
                lit_until = ui.touched_at[i] + 420u;
        if (lit_until && now >= lit_until) {
            lit_until = 0;
            ui.redraw_params = 1;
        }
    }
    if (ui.redraw_params && !opt.on) {
        ui.redraw_params = 0;
        draw_params();
    }
}
