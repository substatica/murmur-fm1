/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* murmur's granular engine: portable C, no hardware. The firmware (app/app.c) and the PC tests (tests/) build the
 * same file. One engine per program (its state is static in grain.c).
 *
 * The input is recorded, mono, into a ring the caller owns (int16, a power of two long). A cloud of grains reads
 * it back: Clouds' granular player (Emilie Gillet, MIT), in fixed point as ported by KARMA (cloud_dsp.c). Where each
 * grain reads and where it sits in stereo comes from a murmuration, a flock of birds wheeling inside the selected
 * window of the buffer (flock.c).
 *
 * Audio is 24-bit stereo, interleaved (L, R), at 44.1 kHz, as the FM-1's platform hands it over. */
#pragma once
#include <stdint.h>

#define GR_MAX_GRAINS 24u          /* compiled-in maximum; gr_params.grains caps it at run time */
#define GR_ARP 10u                 /* ARP's pattern, steps at most (gr_params.arp) */
#define GR_NOTES 6u                /* notes held at once (gr_params.notes) */
#define GR_SPECIES 6u              /* the free flock's species (flock.c): STARLING DUNLIN GOOSE PIGEON JACKDAW SWALLOW */
#define GR_FORMS 15u               /* FORM's formations: SPHERE TORUS HELIX KNOT CUBE LISSA WAVE GYRO BLOOM VORTEX GALAXY
                                    * HYPER ICOSA MOBIUS HOPF */
#define GR_QUALITIES 3u            /* buffer rate: full, 1/2, 1/4 (the length doubles each step) */

typedef struct {
    float position;   /* 0..1: the centre of the window the flock flies in, how far back in the buffer (0 = now) */
    float width;      /* 0..1: the window's width, as a share of the buffer (0: every grain at POSITION) */
    float swirl;      /* 0..1: the flock's energy: 0 still, 1 fast and restless (flock.c) */
    float form;       /* 0..1: the flock in 3D: 0 free; up to 1/8 drawn into a formation; then SPHERE, TORUS, HELIX,
                       * KNOT, CUBE, LISSAJOUS, morphing, tumbling (flock.c) */
    uint8_t motion;   /* where the grains start: 0 FLOCK (the murmuration; FORM and MORPH apply), 1 FORWARD, 2 REVERSE (a
                       * playhead sweeping the window, SWIRL its scatter) */
    float speed;      /* 0..1: FORWARD / REVERSE, one sweep of the window: 20 s .. 0.2 s (exponential) */
    float scatter;    /* 0..1: murmur's spray: each grain's start drawn at random, fresh every grain: up to half the
                       * window either side of its bird (FWD / REV: a random pan too), a formation up to half its path
                       * (flock.c flock_next); default 0.16, so no grain repeats its bird's last */
    float morph;      /* 0..1: 0 off (FORM rules); above, the flock wanders between the formations and the free
                       * flock by itself, at random: holds ~12 s .. ~1 s, glides ~6 s .. ~1 s (flock.c) */
    float size;       /* 0..1: grain length, 10 ms .. 0.73 s, exponential */
    float pitch;      /* semitones, -48..+48 (knob + keys), fractional allowed */
    float density;    /* 0..1: 0.5 = no new grains; above: more at random times; below: more at a steady rate */
    float fade_in;    /* 0..1: the grain's envelope: the share of the grain spent fading in (0: at once) */
    float fade_out;   /* 0..1: .. and fading out (the two scaled to share the grain if they add up past 1) */
    float curve;      /* 0..1: the fades' shape, linear .. cosine */
    float spread;     /* 0..1: random stereo placement */
    float feedback;   /* 0..1: the cloud written back into the buffer (soft-limited, low end removed) */
    float mix;        /* 0..1: dry .. wet */
    float gain;       /* the input's gain, linear (1: as it comes), before everything: the buffer, the meter, the dry */
    float level;      /* 0..1: the cloud's level, before its FX (the LFO's GRAIN LVL: a tremolo; 1: as it is) */
    /* FX, on the cloud (the wet signal; MIX still sets dry against all of it) */
    float detune;     /* 0..1: each grain's own random pitch, up to +-100 cents (curved: fine near 0) */
    float reverb;     /* 0..1: Clouds' reverb, how much */
    float decay;      /* 0..1: .. its time */
    float damp;       /* 0..1: .. its darkness (the loop's low-pass) */
    float dly_time;   /* 0..1: the delay, 10 ms .. the line's length (exponential) */
    float dly_fdbk;   /* 0..1: .. its repeats (up to 0.95 round the loop) */
    float dly_tone;   /* 0..1: .. the loop's low-pass, dark .. open */
    float dly_mix;    /* 0..1: .. how much of the echoes is added */
    float drive;      /* 0..1: DRIVE (fx.c), before the delay: how hard */
    float drv_tone;   /* 0..1: .. its low-pass, dark .. open */
    float drv_mix;    /* 0..1: .. driven against clean (0: off) */
    float ch_rate;    /* 0..1: CHORUS (fx.c), after the delay: its sweep, 0.05 .. 5 Hz */
    float ch_depth;   /* 0..1: .. how far it sweeps */
    float ch_mix;     /* 0..1: .. how much (0: off) */
    uint8_t drv_type; /* DRIVE's shaper: 0 SOFT, 1 HARD, 2 FOLD, 3 BITS */
    uint8_t freeze;   /* 1: the buffer stops recording; the grains play what it holds */
    uint8_t species;  /* the free flock's species (flock.c SPECIES): 0 STARLING, 1 DUNLIN, 2 GOOSE, 3 PIGEON, 4 JACKDAW,
                       * 5 SWALLOW */
    uint8_t contain;  /* the free flock: 1 kept inside the window (turning back before its edges), 0 free to swoop out
                       * past them (out of sight and silent until it returns) */
    uint8_t quality;  /* 0..GR_QUALITIES-1: the buffer's rate, full / half / quarter */
    uint8_t grains;   /* grains at once at most, 1..GR_MAX_GRAINS (CPU) */
    uint8_t trigger;  /* 1: one grain now (cleared by the caller after a gr_process) */
    uint8_t nnotes;   /* notes held (the keys, MIDI): while one is held, grains stream at its pitch, about two of its
                       * own sounding at once (one each half SIZE), alongside the cloud at PITCH; a new note's first
                       * grain starts at once */
    int8_t notes[GR_NOTES];   /* .. each in semitones from PITCH (C4: 0) */
    uint8_t arp_n;    /* ARP: the grains (the cloud's and the notes') stepped through a pattern, round (0: off) */
    int8_t arp[GR_ARP];       /* .. its steps, semitones on top of the grain's pitch, in order */
    uint8_t arp_rand; /* .. 1: any step next, at random (not in order) */
    float arp_hz;     /* .. the next step this often (each new grain takes the step it is on); 0: each new grain the
                       * next step */
} gr_params_t;

typedef struct {
    int32_t in_peak;    /* the input's peak since the last gr_stats, 24-bit */
    int32_t out_peak;   /* the wet signal's */
    uint32_t active;    /* grains sounding */
    uint32_t head;      /* the record head, ring samples */
    uint32_t ring_len;  /* ring samples */
    uint32_t seconds_x100;   /* the buffer's length at this quality, in 1/100 s */
    uint32_t fill_q16;  /* how much of the buffer has been recorded since it was cleared, 0..65536 (the window
                         * is scaled by it until the buffer is full) */
} gr_stats_t;

/* ring: len = 1 << len_log2 int16 samples, owned by the caller, zeroed here. seed: the grains' randomness */
void gr_init(int16_t *ring, uint32_t len_log2, uint32_t seed);
/* the FX's buffers, the caller's: the reverb's GR_REVERB_LEN int16, the delay's 1 << dly_log2 int16 (its longest
 * time: that many samples at 44.1 kHz). Either NULL: that effect off. After gr_init (which turns both off) */
#define GR_REVERB_LEN 16384u
void gr_fx_init(int16_t *reverb_buf, int16_t *delay_buf, uint32_t dly_log2);
/* in: n stereo frames of input (NULL: silence); out: n stereo frames written (dry/wet mix). Any n. In the audio
 * interrupt on the FM-1. Params are read once per 32-frame chunk */
void gr_process(const gr_params_t *p, const int32_t *in, int32_t *out, uint32_t n);
/* statistics for the UI (peaks reset on read). Main loop; values may be one block old */
void gr_stats(gr_stats_t *s);
/* where each sounding grain reads, as a fraction of the ring behind the head (0 = newest, 65535 = oldest);
 * returns how many were written (at most max). For the screen */
uint32_t gr_grain_ages(uint16_t *age, uint32_t max);
/* the flock, for the screen: each bird's place in the buffer (0 = newest .. 65535 = oldest, as POSITION), its
 * stereo place (-32768 left .. 32767 right), and 1 when a grain started from it is sounding now. Returns the count */
typedef struct {
    uint16_t pos;
    int16_t pan;
    int8_t depth;     /* FORM's depth: -127 near .. 127 far (0 in the free flock) */
    uint8_t singing;
    uint8_t level;    /* its grain's envelope now, 0 .. 255 (the loudest, if more than one), as the grain plays it */
    int16_t wx;       /* its place across the window: -32767 (the newest edge) .. 32767 (the oldest); for the intro */
    uint8_t out;      /* 1: out past the window's edge (or the stereo field's): not to be drawn, gives no grains */
} gr_bird_t;
uint32_t gr_flock(gr_bird_t *b, uint32_t max);
/* the formation the flock is in now (by FORM or by MORPH): the nearest one, 0 SPHERE .. GR_FORMS - 1, and how
 * strongly it holds (0: the free flock .. 1) */
uint32_t gr_form(float *strength);
/* FORWARD / REVERSE: the playhead's place in the buffer, 0 = newest .. 65535 = oldest (as gr_bird_t.pos); -1 in FLOCK */
int32_t gr_playhead(void);
/* the ring's samples between ago_lo and ago_hi samples behind the head: min and max (for drawing the buffer) */
void gr_span(uint32_t ago_lo, uint32_t ago_hi, int16_t *mn, int16_t *mx);
/* the parameters' defaults */
void gr_defaults(gr_params_t *p);
