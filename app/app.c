/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* murmur: live granular murmurations for the M-VAVE FM-1.
 *
 * The sound comes in over USB: a class-compliant audio interface on the FM-1's port (OPTIONS' INPUT: host mode; the FM-1
 * gives the port no power), or a computer playing into the FM-1 (device mode, the default). It is recorded into a 2.97 s
 * buffer (5.9 s, 11.9 s at the lower qualities) and a flock of grains wheels through a window of it like a
 * murmuration (dsp/grain.c, dsp/flock.c).
 *
 * Controls
 *   K1..K4      the page's four parameters
 *   pages       a button each, in the panel's order: HOME GRAIN, FX (again: its next row), SEL FLOCK, ENV, LFO,
 *               EDIT MOTION, GLO GLOBAL (GAIN: the input's, FDBK, MIX, QUAL); SELECT turns through them.
 *               MOTION's MODE MURMUR (the flock; FORM makes it a tumbling 3D formation, MORPH wanders between
 *               them) or a FWD / REV playhead (SPEED its sweep; flock.c)
 *   ALGO        the page's rows (FX: REVERB, DELAY, DRIVE, CHORUS, ARP; FLOCK: SPECIES)
 *   PRESET      the next preset (OPTIONS' PRESETS)
 *   REC         FREEZE on / off                   PLAY            one grain now
 *   ARP         on / off: the grains stepped through FX's ARP row's INTERVAL, at its RATE, in its DIR
 *   SEQ         RANDOM: every parameter (but GAIN and QUAL) to a random value, glided as a preset is
 *   HOME        the GRAIN page; held: OPTIONS (SELECT a row, any knob its value, HOME back): INPUT
 *               (COMPUTER / INTERFACE: USB host mode, an audio interface plugged into the FM-1; never kept),
 *               BIRDS (FREE: the flock may swoop out of the window and back; INSIDE: kept in it), COLOR (the
 *               screen's accent: GREEN, AMBER, CYAN, RED, MONO), SAVER (untouched a while, the whole screen: the
 *               FLOCK alone, WAVE+FLOCK over the window's waveform, or FULL, the view; OFF; a touch only wakes it),
 *               SAVER AFTER (10 s .. 10 min; 30 s at first), KEY SCALE (the keys: CHROM, MAJOR, MINOR, PENTA,
 *               MIN PENTA, 4TH+5TH, 5TH+OCT), PRESETS (what PRESET steps through: FACTORY, FACTORY+USER, USER,
 *               USER+FACTORY), GLIDE (a preset's values glide there over 0 .. 10 s), RESTORE (ON: power-on as it
 *               was left, LAST; OFF: as MURMUR), MIDI CH, STATUS (read only: the load, dropouts, flash holds),
 *               VERSION (read only: the firmware's, as on the boot screen: 0.1.1-BETA; DEV a build without --release)
 *   keys        held: grains stream at the key's pitch (C4: the sound's own; up to 6 at once), alongside the
 *               cloud at PITCH; OPTIONS' KEY SCALE maps the keys to a scale or to intervals
 *   OCT- OCT+   the keys' octave                  SAVE            the user presets, listed: SELECT a slot, PLAY
 *               loads it, OCT- deletes it (OCT- again confirms), SAVE again names it and saves there (the keys type
 *               A..Z, the top key a space; K1 the letter, K2 the cursor, OCT+ erases; SAVE saves, HOME cancels);
 *               HOME back.
 *               Pressing SAVE also saves the sound and options, for the next power-on (never by themselves)
 *   MIDI        notes as the keys; CC 20..62 the parameters in enum order (48 SPECIES, 49.. DRIVE, CHORUS, LFO, 60.. ARP); CC 64 (sustain)
 *               FREEZE; program change 0..9 the factory presets, 10..25 the user ones
 *
 * Part of the unity build (device/unity.c), after the platform: gfx.c and announce.c are in scope. */
#include "fastmath.h"
#include "dsp/grain.h"
/* the engine runs from RAM on the FM-1 (fm1.toml ir_pass, tools/ram_engine.py): out of the flash cache's way, which
 * the USB host's code took in bursts (the render several blocks long: dropouts). A direct call from here does not
 * reach it: through a pointer (plat.h PLAT_FAR; the simulator, plain calls) */
#define gr_init(...) PLAT_FAR(gr_init)(__VA_ARGS__)
#define gr_fx_init(...) PLAT_FAR(gr_fx_init)(__VA_ARGS__)
#define gr_process(...) PLAT_FAR(gr_process)(__VA_ARGS__)
#define gr_stats(...) PLAT_FAR(gr_stats)(__VA_ARGS__)
#define gr_grain_ages(...) PLAT_FAR(gr_grain_ages)(__VA_ARGS__)
#define gr_flock(...) PLAT_FAR(gr_flock)(__VA_ARGS__)
#define gr_form(...) PLAT_FAR(gr_form)(__VA_ARGS__)
#define gr_playhead(...) PLAT_FAR(gr_playhead)(__VA_ARGS__)
#define gr_span(...) PLAT_FAR(gr_span)(__VA_ARGS__)
#define gr_defaults(...) PLAT_FAR(gr_defaults)(__VA_ARGS__)

#define RING_LOG2 17u                        /* 131072 samples, 256 KiB: 2.97 s at 44.1 kHz */
static int16_t grain_ring[1u << RING_LOG2] PLAT_POOL;
static int16_t reverb_buf[GR_REVERB_LEN] PLAT_POOL;   /* 32 KiB */
#define DELAY_LOG2 15u                       /* 32768 samples, 64 KiB: 0.74 s; in RAM (the pool is full) */
static int16_t delay_buf[1u << DELAY_LOG2];

/* ------------------------------------------------------------ parameters --- */
#define NONE 0xFFu                           /* an empty knob on a page */
#define NARPS 10u                            /* ARP's INTERVALs */
#define NLDEST 32u                           /* the LFO's DESTs: 31 parameters and GRAIN LVL */
#define LD_LEVEL 31u
/* the parameters, in MIDI CC order (CC 20 on) */
enum { P_POS, P_SIZE, P_DENS, P_PITCH, P_FIN, P_FOUT, P_CURVE, P_GRAINS, P_WIDTH, P_SWIRL, P_SPREAD, P_SCATTER, P_MODE,
       P_SPEED, P_FORM, P_MORPH, P_DETUNE, P_REVERB, P_DECAY, P_DAMP, P_DTIME, P_DFDBK, P_DTONE, P_DMIX, P_GAIN, P_FDBK,
       P_MIX, P_QUAL, P_SPECIES, P_DRIVE, P_DRTYPE, P_DRTONE, P_DRMIX, P_CHRATE, P_CHDEPTH, P_CHMIX, P_LRATE, P_LDEPTH,
       P_LSHAPE, P_LDEST, P_ARATE, P_AIV, P_ADIR, NP };
/* older saves' parameters: MRM8, MRM9 and the user bank MRP1 had 27, before GLOBAL, in this order (FROM_9: each one's
 * place now); MRMA and MRP2 had 28, as now to QUAL; MRMB and MRP3 29, to SPECIES; MRMC .. MRME and MRP4 40, to
 * the LFO's DEST */
#define NP_9 27u
#define NP_A 28u
#define NP_B 29u
#define NP_C 40u
static const uint8_t FROM_9[NP_9] = {P_POS, P_SIZE, P_DENS, P_PITCH, P_FIN, P_FOUT, P_CURVE, P_GRAINS, P_WIDTH,
                                     P_SWIRL, P_SPREAD, P_SCATTER, P_MODE, P_SPEED, P_FORM, P_MORPH, P_FDBK, P_MIX,
                                     P_QUAL, P_DETUNE, P_REVERB, P_DECAY, P_DAMP, P_DTIME, P_DFDBK, P_DTONE, P_DMIX};
static const struct {
    const char *name;
    uint8_t max, def;
} PD[NP] = {
    {"POS", 127, 32}, {"SIZE", 127, 57}, {"DENS", 127, 95}, {"PITCH", 96, 48},
    {"FADE IN", 127, 64}, {"FADE OUT", 127, 64}, {"CURVE", 127, 89}, {"GRAINS", GR_MAX_GRAINS, 16},
    {"WIDTH", 127, 38}, {"SWIRL", 127, 51}, {"SPREAD", 127, 76}, {"SCATTER", 127, 20},
    {"MODE", 2, 0}, {"SPEED", 127, 64}, {"FORM", 127, 0}, {"MORPH", 127, 0},
    {"DETUNE", 127, 0}, {"REVERB", 127, 0}, {"DECAY", 127, 64}, {"DAMP", 127, 38},
    {"TIME", 127, 76}, {"REPEATS", 127, 51}, {"TONE", 127, 76}, {"LEVEL", 127, 0},
    {"GAIN", 127, 64}, {"FDBK", 127, 0}, {"MIX", 127, 76}, {"QUAL", 2, 0},
    {"SPECIES", GR_SPECIES - 1u, 0},
    {"DRIVE", 127, 50}, {"TYPE", 3, 0}, {"TONE", 127, 90}, {"LEVEL", 127, 0},
    {"RATE", 127, 64}, {"DEPTH", 127, 64}, {"MIX", 127, 0},
    {"RATE", 127, 50}, {"DEPTH", 127, 0}, {"SHAPE", 5, 0}, {"DEST", NLDEST - 1u, 0},
    {"RATE", 127, 83}, {"INTERVAL", NARPS - 1u, 2}, {"DIR", 3, 2},   /* (RATE 83: ~3 Hz) */
};
static const char *const DRTYPE_NAME[4] = {"SOFT", "HARD", "FOLD", "BITS"};
/* the LFO: its shapes, and what it can move (DEST: an index into LFO_DEST; the switches, the options, GAIN and its
 * own not among them; GRAIN LVL, no knob's, the cloud's level: a tremolo) */
static const char *const LSHAPE_NAME[6] = {"SINE", "TRI", "SAW", "SQUARE", "S+H", "DRIFT"};
static const uint8_t LFO_DEST[NLDEST] = {P_POS, P_SIZE, P_DENS, P_PITCH, P_FIN, P_FOUT, P_CURVE, P_GRAINS, P_WIDTH, P_SWIRL,
                                     P_SPREAD, P_SCATTER, P_SPEED, P_FORM, P_MORPH, P_DETUNE, P_REVERB, P_DECAY,
                                     P_DAMP, P_DTIME, P_DFDBK, P_DTONE, P_DMIX, P_FDBK, P_MIX, P_DRIVE, P_DRTONE,
                                     P_DRMIX, P_CHRATE, P_CHDEPTH, P_CHMIX, NONE};
static const char *const LFO_DEST_NAME[NLDEST] = {"POS", "SIZE", "DENS", "PITCH", "FADE IN", "FADE OUT", "CURVE",
                                              "GRAINS", "WIDTH", "SWIRL", "SPREAD", "SCATTER", "SPEED", "FORM",
                                              "MORPH", "DETUNE", "REVERB", "DECAY", "DAMP", "DLY TIME", "REPEATS",
                                              "DLY TONE", "DLY LVL", "FDBK", "MIX", "DRIVE", "DRV TONE", "DRV LVL",
                                              "CH RATE", "CH DEPTH", "CH MIX", "GRAIN LVL"};
static const char *const SPECIES_NAME[GR_SPECIES] = {"STARLING", "DUNLIN", "GOOSE", "PIGEON", "JACKDAW", "SWALLOW"};
#define GAIN_DB(v) (((float)(v) - 64.0f) * 0.375f)   /* GAIN: -24 .. +23.6 dB, 0 dB at 64 */
static const char *const MODE_NAME[3] = {"MURMUR", "FWD", "REV"};   /* (grain.h motion: 0 the murmuration) */
/* the pages (sections), each rows of four: SELECT or EDIT the page, ALGO the row in it */
#define NPAGES 7u
#define MAXROWS 5u
/* (in the panel buttons' order: HOME GRAIN, FX, SEL FLOCK, ENV, LFO, EDIT MOTION, GLO GLOBAL) */
enum { PG_GRAIN, PG_FX, PG_FLOCK, PG_ENV, PG_LFO, PG_MOTION, PG_GLOBAL };
static const char *const PAGE_NAME[NPAGES] = {"GRAIN", "FX", "FLOCK", "ENV", "LFO", "MOTION", "GLOBAL"};
static const uint8_t PAGE_ROWS[NPAGES] = {1, 5, 2, 1, 1, 1, 1};
static const char *const ROW_NAME[NPAGES][MAXROWS] = {{0}, {"REVERB", "DELAY", "DRIVE", "CHORUS", "ARP"}, {0, "SPECIES"},
                                                      {0}, {0}, {0}, {0}};
static const uint8_t PAGE[NPAGES][MAXROWS][4] = {{{P_POS, P_SIZE, P_DENS, P_PITCH}},
                                                 {{P_DETUNE, P_REVERB, P_DECAY, P_DAMP},
                                                  {P_DTIME, P_DFDBK, P_DTONE, P_DMIX},
                                                  {P_DRIVE, P_DRTYPE, P_DRTONE, P_DRMIX},
                                                  {P_CHRATE, P_CHDEPTH, P_CHMIX, NONE},
                                                  {P_ARATE, P_AIV, P_ADIR, NONE}},
                                                 {{P_WIDTH, P_SWIRL, P_SPREAD, P_SCATTER},
                                                  {P_SPECIES, NONE, NONE, NONE}},
                                                 {{P_FIN, P_FOUT, P_CURVE, P_GRAINS}},
                                                 {{P_LRATE, P_LDEPTH, P_LSHAPE, P_LDEST}},
                                                 {{P_MODE, P_SPEED, P_FORM, P_MORPH}},
                                                 {{P_GAIN, P_FDBK, P_MIX, P_QUAL}}};
/* an older save's page: MRM9's seven (DELAY then a page, now FX's 2nd row) to the six of MRMA .. MRMC (GRAIN, ENV,
 * FLOCK, MOTION, FX, GLOBAL), and those to these */
static const uint8_t PAGE_FROM_9[7] = {0, 1, 2, 3, 5, 4, 4};
static const uint8_t PAGE_FROM_C[6] = {PG_GRAIN, PG_ENV, PG_FLOCK, PG_MOTION, PG_FX, PG_GLOBAL};
static uint8_t page_row;                     /* the row shown of the page (not kept: power-on, the first) */
#define PAGE_P(i) (PAGE[set.page][page_row][i])

#define SET_MAGIC 0x4D524D46u                /* "MRMF"; "MRME" (ARP's pattern an option), "MRMD" (no ARP), "MRMC" (the pages in their old order), "MRMB" (no DRIVE, CHORUS, LFO), "MRMA" (no SPECIES), "MRM9"
                                              * (before GLOBAL and GAIN) and "MRM8"
                                              * (no presets) load (settings_old), what they lack as new (MRM7: no
                                              * options; MRM6: no SCATTER; MRM5: no MOTION; MRM4: no MORPH; MRM3: no
                                              * FORM; MRM2: no FX; MRM1 had TEXTURE): another magic (or a bad value)
                                              * loads the defaults */
#define SET_MAGIC_E 0x4D524D45u
#define SET_MAGIC_D 0x4D524D44u
#define SET_MAGIC_C 0x4D524D43u
#define SET_MAGIC_B 0x4D524D42u
#define SET_MAGIC_A 0x4D524D41u
#define SET_MAGIC_9 0x4D524D39u
#define SET_MAGIC_8 0x4D524D38u
typedef struct {
    uint32_t magic;
    uint8_t v[NP];
    int8_t octave;                           /* the keys: -2 .. +2 */
    uint8_t page;
    uint8_t contain;                         /* OPTIONS' BIRDS: 0 FREE (the default), 1 INSIDE */
    uint8_t midi_ch;                         /* OPTIONS: MIDI in on channel 1..16, or 0: all */
    uint8_t saver_off;                       /* OPTIONS' SAVER: 0 FLOCK (the default), 1 OFF, 2 WAVE+FLOCK, 3 FULL (SV_*).
                                              * (It fills what was the struct's padding, saved as 0: older settings
                                              * load, the saver on) */
    uint8_t scale;                           /* OPTIONS' KEY SCALE: the keys' (SCALE_*); 0 CHROM */
    uint8_t scroll;                          /* OPTIONS' PRESETS: what the PRESET knob steps through (SCROLL_*) */
    uint8_t glide;                           /* OPTIONS' GLIDE: a preset's load glides over this x 0.5 s (0: at once) */
    uint8_t restore;                         /* OPTIONS' RESTORE: 1 power-on as it was left (LAST), 0 MURMUR's */
    uint8_t preset;                          /* the preset loaded (PRE_*: factory 0.., user PRE_USER + slot; NO_PRESET) */
    uint8_t edited;                          /* .. and changed since */
    uint8_t accent;                          /* OPTIONS' COLOR: the screen's theme (gfx.c PALETTES; APP_PALETTE, amber,
                                              * by default) */
    uint8_t arp_iv;                          /* (MRME's OPTIONS' ARP, now ARP's INTERVAL: unused) */
    uint8_t arp;                             /* ARP (the button): on */
    uint8_t saver_t;                         /* OPTIONS' SAVER AFTER: SAVER_S's (0: 30 s). (In what was the struct's
                                              * padding, saved as 0: MRMF settings from before it load as 30 s) */
} settings_t;
/* OPTIONS' SAVER: what the screen saver shows (FLOCK first: 0, as the old ON was) */
enum { SV_FLOCK, SV_OFF, SV_WAVE, SV_FULL };
static const char *const SAVER_NAME[4] = {"FLOCK", "OFF", "WAVE+FLOCK", "FULL"};
/* OPTIONS' SAVER AFTER: how long untouched before the saver shows (30 s first: 0, as before it was an option) */
#define NSAVER_T 6u
static const uint16_t SAVER_S[NSAVER_T] = {30, 10, 60, 120, 300, 600};
static const char *const SAVER_T_NAME[NSAVER_T] = {"30 s", "10 s", "1 min", "2 min", "5 min", "10 min"};
#define SET_TAIL 15u                         /* (the fields after v, octave .. arp: a byte each, in this order) */
static settings_t set;
/* "LAST": the settings, saved when SAVE opens its list (settings_save), never by themselves: a save erases a flash
 * sector, which holds everything ~1 ms at a time (in host mode the interface's next packet lost: DROP 1) */
static uint8_t set_dirty;

static void mark_dirty(void)
{
    set_dirty = 1;
}

/* what the audio interrupt reads: written by the main loop (params_apply), copied once a block */
static gr_params_t live;
static volatile uint32_t rend_pk;          /* the engine's longest block since the main loop last took it (24 MHz
                                              * ticks): STATUS's PK */
static volatile uint32_t trig_req;           /* main loop: one more grain asked */
static uint32_t trig_done;                   /* audio: the requests served */
static volatile uint8_t frozen, panicked;
static uint32_t keys_held;                  /* the panel's keys held (a bit each) */
static int8_t midi_held[GR_NOTES];           /* MIDI notes held (their numbers), .. */
static uint8_t midi_nheld;                       /* .. how many */

/* OPTIONS' KEY SCALE: the keys step through it, a key a step (no dead keys, none doubled), C4 the sound's own pitch;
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

/* ARP (FX's ARP row; the button turns it on): INTERVAL, the notes it steps through (up from the grain's pitch), DIR
 * the way through them (UP+DN: up and back, not repeating the ends; RANDOM: any next), RATE a step each new grain
 * (GRAIN) or on a clock */
static const char *const ARP_NAME[NARPS] = {"OCTAVE", "2 OCT", "5TH", "4TH", "MAJOR", "MINOR", "SUS4", "MAJ7",
                                            "MIN7", "PENTA"};
static const uint8_t ARP_N[NARPS] = {2, 3, 3, 3, 4, 4, 4, 5, 5, 6};
static const int8_t ARP_ST[NARPS][6] = {{0, 12}, {0, 12, 24}, {0, 7, 12}, {0, 5, 12}, {0, 4, 7, 12}, {0, 3, 7, 12},
                                        {0, 5, 7, 12}, {0, 4, 7, 11, 12}, {0, 3, 7, 10, 12}, {0, 2, 4, 7, 9, 12}};
static const char *const ADIR_NAME[4] = {"UP", "DOWN", "UP+DN", "RANDOM"};
#define ARP_HZ(v) (0.1f * fm_exp2f((float)((v) - 1u) / 126.0f * 7.6439f))   /* RATE 1..127: 0.1 .. 20 Hz (0: GRAIN);
                                                                              * a step every 10 s at the slowest */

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
    p->arp_n = 0;                            /* (and ARP: its pattern, when it's on, in its DIR's order) */
    if (set.arp) {
        uint32_t a = set.v[P_AIV] < NARPS ? set.v[P_AIV] : 0u, m = ARP_N[a], d = set.v[P_ADIR] & 3u;
        n = 0;
        for (k = 0; k < m; k++)
            p->arp[n++] = ARP_ST[a][d == 1u ? m - 1u - k : k];
        if (d == 2u)                         /* UP+DN: back down, the ends not twice */
            for (k = m - 1u; k-- > 1u;)
                p->arp[n++] = ARP_ST[a][k];
        p->arp_n = (uint8_t)n;
        p->arp_rand = d == 3u;
        p->arp_hz = set.v[P_ARATE] ? ARP_HZ(set.v[P_ARATE]) : 0.0f;
    }
}

/* ------------------------------------------------------------- presets --- */
/* 10 factory presets (in flash: each the defaults and what it changes) and NUSER user ones (OBJ_PRESETS, in the pool).
 * The PRESET knob steps through them (OPTIONS' PRESETS: FACTORY, FACTORY+USER, USER, USER+FACTORY); SAVE opens the
 * screen that names, saves, loads and deletes the user's. A load glides there over OPTIONS' GLIDE (every parameter
 * that can, eased in and out; MODE and QUAL at once) */
#define NFACT 10u
#define NUSER 16u
#define NAME_LEN 10u
#define PRE_USER 16u                         /* (set.preset: 0..NFACT-1 factory, PRE_USER + slot a user's) */
#define NO_PRESET 0xFFu
#define PRE_RANDOM 0xFEu                     /* (SEQ's: a random sound, unsaved) */
typedef struct {
    const char *name;
    uint8_t n;
    uint8_t ov[20][2];                       /* (parameter, value): what it changes from the defaults */
} fpreset_t;
static const fpreset_t FACT[NFACT] = {
    {"MURMUR", 0, {{0, 0}}},
    {"VAST", 17, {{P_QUAL, 2}, {P_SIZE, 127}, {P_WIDTH, 127}, {P_POS, 64}, {P_DENS, 110}, {P_GRAINS, 24},
                  {P_FIN, 100}, {P_FOUT, 100}, {P_CURVE, 127}, {P_REVERB, 127}, {P_DECAY, 127}, {P_DAMP, 50},
                  {P_DTIME, 127}, {P_DFDBK, 127}, {P_DMIX, 127}, {P_DTONE, 64}, {P_MIX, 110}}},
    {"SHIMMER", 9, {{P_PITCH, 60}, {P_DETUNE, 30}, {P_REVERB, 100}, {P_DECAY, 110}, {P_DENS, 105}, {P_SIZE, 75},
                    {P_SPREAD, 120}, {P_MIX, 90}, {P_DAMP, 20}}},
    {"GLASS", 9, {{P_SIZE, 25}, {P_DENS, 120}, {P_GRAINS, 24}, {P_PITCH, 55}, {P_FORM, 16}, {P_SWIRL, 70},
                  {P_CURVE, 127}, {P_REVERB, 60}, {P_SPREAD, 110}}},
    {"DRIFT", 9, {{P_MODE, 1}, {P_SPEED, 20}, {P_SIZE, 90}, {P_DENS, 100}, {P_WIDTH, 90}, {P_SWIRL, 40},
                  {P_REVERB, 70}, {P_DECAY, 90}, {P_SCATTER, 30}}},
    {"TIDE", 7, {{P_MODE, 2}, {P_SPEED, 45}, {P_SIZE, 80}, {P_DENS, 100}, {P_WIDTH, 100}, {P_DTIME, 90},
                 {P_DMIX, 60}}},
    {"PULSE", 9, {{P_DENS, 20}, {P_SIZE, 30}, {P_FIN, 5}, {P_FOUT, 60}, {P_CURVE, 0}, {P_DTIME, 60},
                  {P_DFDBK, 60}, {P_DMIX, 70}, {P_SCATTER, 0}}},
    {"SWARM", 8, {{P_SWIRL, 127}, {P_SCATTER, 60}, {P_GRAINS, 24}, {P_DENS, 127}, {P_SIZE, 40}, {P_SPREAD, 127},
                  {P_DETUNE, 40}, {P_WIDTH, 60}}},
    {"ORBIT", 6, {{P_MORPH, 70}, {P_SWIRL, 80}, {P_DENS, 105}, {P_SIZE, 60}, {P_REVERB, 50}, {P_SPREAD, 120}}},
    {"DEEP", 8, {{P_PITCH, 36}, {P_SIZE, 100}, {P_DENS, 100}, {P_REVERB, 110}, {P_DECAY, 120}, {P_DAMP, 110},
                 {P_MIX, 100}, {P_WIDTH, 70}}},
};
typedef struct {
    char name[NAME_LEN];                     /* (spaces at its end; no terminator) */
    uint8_t used;
    uint8_t v[NP];
} upreset_t;
#define UBANK_MAGIC 0x4D525035u              /* "MRP5"; "MRP4" (no ARP row), "MRP3" (to SPECIES), "MRP2" (no SPECIES) and "MRP1" (before
                                              * GAIN: FROM_9) load */
#define UBANK_MAGIC_4 0x4D525034u
#define UBANK_MAGIC_3 0x4D525033u
#define UBANK_MAGIC_2 0x4D525032u
#define UBANK_MAGIC_1 0x4D525031u
typedef struct {
    uint32_t magic;
    upreset_t p[NUSER];
} ubank_t;

static uint32_t le32(const uint8_t *b)        /* (a saved magic, as it is in memory: little-endian) */
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static void params_old(uint8_t *v, const uint8_t *o, uint32_t np)   /* an older save's np parameters into v (the
                                                                     * rest left as they are) */
{
    uint32_t i;
    for (i = 0; i < np; i++)
        v[np == NP_9 ? FROM_9[i] : i] = o[i];
}
static struct {                              /* the user presets as shown (their values stay in the flash till one
                                              * is loaded or saved: the bank, 868 bytes, on the stack meanwhile) */
    uint16_t used;                           /* a bit a slot */
    char name[NUSER][NAME_LEN];
} uidx PLAT_POOL;                            /* 162 bytes (docs/DESIGN.md section 3) */

static int user_used(uint32_t s)
{
    return s < NUSER && (uidx.used >> s & 1u);
}

static void bank_load(ubank_t *b)            /* the bank from the flash (none yet, or not ours: an empty one) */
{
    uint8_t raw[sizeof(ubank_t)];            /* (as saved: maybe an older one; on the stack for a moment) */
    uint32_t i, s, np = 0, mg;
    int got = plat_store_load(OBJ_PRESETS, raw, sizeof raw);
    mg = got >= 4 ? le32(raw) : 0u;
    if (got == (int)sizeof *b && mg == UBANK_MAGIC) {
        for (i = 0; i < sizeof *b; i++)
            ((uint8_t *)b)[i] = raw[i];
        return;
    }
    for (i = 0; i < sizeof *b; i++)
        ((uint8_t *)b)[i] = 0;
    b->magic = UBANK_MAGIC;
    if (mg == UBANK_MAGIC_1)
        np = NP_9;
    else if (mg == UBANK_MAGIC_2)
        np = NP_A;
    else if (mg == UBANK_MAGIC_3)
        np = NP_B;
    else if (mg == UBANK_MAGIC_4)
        np = NP_C;
    if (!np || got != (int)(4u + NUSER * (NAME_LEN + 1u + np)))
        return;
    for (s = 0; s < NUSER; s++) {            /* (each preset's parameters to their places now; the new ones as new) */
        const uint8_t *o = raw + 4u + s * (NAME_LEN + 1u + np);
        for (i = 0; i < NAME_LEN; i++)
            b->p[s].name[i] = (char)o[i];
        b->p[s].used = o[NAME_LEN];
        for (i = 0; i < NP; i++)
            b->p[s].v[i] = PD[i].def;
        params_old(b->p[s].v, o + NAME_LEN + 1u, np);
    }
}

static void bank_shown(const ubank_t *b)     /* uidx from the bank */
{
    uint32_t s, i;
    uidx.used = 0;
    for (s = 0; s < NUSER; s++) {
        uidx.used |= (uint16_t)((b->p[s].used ? 1u : 0u) << s);
        for (i = 0; i < NAME_LEN; i++)
            uidx.name[s][i] = b->p[s].used ? b->p[s].name[i] : ' ';
    }
}

static void fact_values(uint32_t f, uint8_t *v)
{
    uint32_t i;
    for (i = 0; i < NP; i++)
        v[i] = PD[i].def;
    for (i = 0; i < FACT[f].n; i++)
        v[FACT[f].ov[i][0]] = FACT[f].ov[i][1];
}

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void name_of(uint32_t id, char *b)    /* a preset's name, terminated (trailing spaces dropped) */
{
    uint32_t i, n = 0;
    b[0] = 0;
    if (id < NFACT) {
        text_cat(b, FACT[id].name);
        return;
    }
    if (id == PRE_RANDOM) {
        text_cat(b, "RANDOM");
        return;
    }
    if (id < PRE_USER || id - PRE_USER >= NUSER)
        return;
    for (i = 0; i < NAME_LEN; i++) {
        b[i] = uidx.name[id - PRE_USER][i];
        if (b[i] != ' ')
            n = i + 1u;
    }
    b[n] = 0;
}

/* the glide: from where each parameter is now to the preset's, eased, over GLIDE */
static struct {
    float from[NP], k;                       /* k: how far (0..1, eased), this frame */
    uint8_t to[NP];
    uint32_t t0, dur;
    uint64_t act;                            /* the parameters gliding, a bit each */
} mo;                                        /* (in RAM: ~150 bytes) */

static float vf(uint32_t p)                  /* a parameter now: gliding, or as set */
{
    return mo.act & (1ull << p) ? mo.from[p] + ((float)mo.to[p] - mo.from[p]) * mo.k : (float)set.v[p];
}

/* the LFO (MOTION's second row): RATE 0.02 .. 10 Hz, DEPTH up to the whole range (+- half of it round the value),
 * SHAPE, DEST: the parameter it moves. Run each frame (app_frame: lfo_tick); what the screen shows is the value set,
 * what sounds is moved */
static struct {
    float ph, val;                           /* the phase (0..1), the output now (-1..1) */
    float sh, from, to;                      /* S+H: the held value; DRIFT: from one random value to the next */
    uint32_t rng;
    uint8_t on;
} lfo = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0x2545F491u, 0};

static float vmod(uint32_t p)                /* a parameter as it sounds: as set (or gliding), moved by the LFO */
{
    float v = vf(p);
    if (lfo.on && LFO_DEST[set.v[P_LDEST] % NLDEST] == p) {
        v += lfo.val * ((float)set.v[P_LDEPTH] / 127.0f) * (float)PD[p].max * 0.5f;
        v = v < 0.0f ? 0.0f : v > (float)PD[p].max ? (float)PD[p].max : v;
    }
    return v;
}

static float v01(uint32_t p) { return vmod(p) / (float)PD[p].max; }

static float lfo_rand(void)                  /* -1 .. 1 */
{
    lfo.rng ^= lfo.rng << 13;
    lfo.rng ^= lfo.rng >> 17;
    lfo.rng ^= lfo.rng << 5;
    return (float)(lfo.rng >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

static int lfo_tick(float dt)                /* 1: the sound's parameters need applying again */
{
    float hz = 0.02f * fm_exp2f((float)set.v[P_LRATE] / 127.0f * 8.9658f), ph = lfo.ph + hz * dt, x = 0.0f;
    int was = lfo.on, wrapped = ph >= 1.0f;
    lfo.on = set.v[P_LDEPTH] != 0;
    if (wrapped) {
        ph -= (float)(int32_t)ph;
        lfo.sh = lfo_rand();
        lfo.from = lfo.to;
        lfo.to = lfo_rand();
    }
    lfo.ph = ph;
    switch (set.v[P_LSHAPE]) {
    case 0: x = fm_sinf(ph * 6.2831853f); break;
    case 1: x = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph; break;
    case 2: x = 2.0f * ph - 1.0f; break;
    case 3: x = ph < 0.5f ? 1.0f : -1.0f; break;
    case 4: x = lfo.sh; break;
    default: {                               /* DRIFT: eased from one random value to the next, a cycle each */
        float e = ph * ph * (3.0f - 2.0f * ph);
        x = lfo.from + (lfo.to - lfo.from) * e;
        break;
    }
    }
    lfo.val = x;
    return lfo.on || was;
}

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
    p.pitch = vmod(P_PITCH) - 48.0f;
    p.feedback = v01(P_FDBK);
    p.mix = v01(P_MIX);
    p.gain = fm_exp2f(GAIN_DB(set.v[P_GAIN]) * (1.0f / 6.0206f));
    if (lfo.on && set.v[P_LDEST] % NLDEST == LD_LEVEL)   /* GRAIN LVL: full at the LFO's top, down by DEPTH at its
                                                          * bottom (DEPTH all the way: to silence) */
        p.level = 1.0f - (float)set.v[P_LDEPTH] / 127.0f * (0.5f - 0.5f * lfo.val);
    p.quality = set.v[P_QUAL];
    p.detune = v01(P_DETUNE);
    p.reverb = v01(P_REVERB);
    p.decay = v01(P_DECAY);
    p.damp = v01(P_DAMP);
    p.dly_time = v01(P_DTIME);
    p.dly_fdbk = v01(P_DFDBK);
    p.dly_tone = v01(P_DTONE);
    p.dly_mix = v01(P_DMIX);
    p.grains = (uint8_t)(vmod(P_GRAINS) + 0.5f);
    p.grains = p.grains ? p.grains : 1u;
    p.freeze = frozen;
    p.contain = set.contain;
    p.species = set.v[P_SPECIES];
    p.drive = v01(P_DRIVE);
    p.drv_type = set.v[P_DRTYPE];
    p.drv_tone = v01(P_DRTONE);
    p.drv_mix = v01(P_DRMIX);
    p.ch_rate = v01(P_CHRATE);
    p.ch_depth = v01(P_CHDEPTH);
    p.ch_mix = v01(P_CHMIX);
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
    set.scroll = 1;                          /* FACTORY+USER */
    set.glide = 4;                           /* 2 s */
    set.restore = 1;
    set.preset = 0;                          /* (the defaults are MURMUR's) */
    set.edited = 0;
    set.accent = APP_PALETTE;
    set.arp_iv = 0;
    set.arp = 0;
    set.saver_t = 0;
}

static void sound_defaults(void)             /* RESTORE off: power-on as MURMUR, the options (and GAIN) kept */
{
    uint32_t i;
    for (i = 0; i < NP; i++)
        if (i != P_GAIN)
            set.v[i] = PD[i].def;
    set.octave = 0;
    set.preset = 0;
    set.edited = 0;
}

/* an older save (MRM8, MRM9, MRMA): its parameters to their places now and as many of the fields after them as it
 * had, the rest as new; 0 if it is none of them */
static int settings_old(const uint8_t *raw, int got)
{
    uint32_t mg = got >= 4 ? le32(raw) : 0u, np, nf, k;
    uint8_t *d = (uint8_t *)&set.octave;     /* (octave .. accent: SET_TAIL bytes, in order) */
    if (mg == SET_MAGIC_8 && (got == 36 || got == 40))
        np = NP_9, nf = got == 36 ? 5u : 6u; /* (to SAVER; then SCALE) */
    else if (mg == SET_MAGIC_9 && got == 44)
        np = NP_9, nf = 11u;                 /* (to EDITED) */
    else if (mg == SET_MAGIC_A && (got == 44 || got == 48))
        np = NP_A, nf = got == 44 ? 11u : 12u;   /* (then COLOR) */
    else if (mg == SET_MAGIC_B && got == 48)
        np = NP_B, nf = 12u;
    else if ((mg == SET_MAGIC_C || mg == SET_MAGIC_D) && got == 56)
        np = NP_C, nf = 12u;                 /* (to COLOR) */
    else if (mg == SET_MAGIC_E && got == 60)
        np = NP_C, nf = 14u;                 /* (to ARP) */
    else
        return 0;
    params_old(set.v, raw + 4u, np);
    for (k = 0; k < nf && k < SET_TAIL; k++)
        d[k] = raw[4u + np + k];
    if (np == NP_9)
        set.page = set.page < 7u ? PAGE_FROM_9[set.page] : 0u;
    if (mg != SET_MAGIC_D)
        set.page = set.page < 6u ? PAGE_FROM_C[set.page] : 0u;   /* (the pages' old order) */
    if (mg == SET_MAGIC_8)
        set.preset = NO_PRESET;              /* (before presets: none loaded) */
    if (mg == SET_MAGIC_E) {                 /* ARP's pattern, an option then (up and back down): INTERVAL now */
        set.v[P_AIV] = set.arp_iv == 1u ? 0u : set.arp_iv < NARPS ? set.arp_iv : 2u;
        set.v[P_ADIR] = 2;
        set.v[P_ARATE] = 0;                  /* (a step a grain, as it was) */
    }
    return 1;
}

static void settings_load(void)
{
    uint32_t i;
    int got, ok;
    uint8_t raw[sizeof(settings_t) + 8u];
    for (i = 0; i < sizeof raw; i++)
        raw[i] = 0;
    settings_defaults();
    got = plat_store_load(OBJ_SETTINGS, raw, sizeof raw);
    if (got == (int)sizeof set && le32(raw) == SET_MAGIC) {
        for (i = 0; i < sizeof set; i++)
            ((uint8_t *)&set)[i] = raw[i];
    } else if (settings_old(raw, got)) {
        got = (int)sizeof set;
    }
    ok = got == (int)sizeof set && set.magic == SET_MAGIC && set.octave >= -2 && set.octave <= 2 &&
         set.page < NPAGES && set.contain <= 1u && set.midi_ch <= 16u && set.saver_off <= 3u &&
         set.scale < NSCALES && set.scroll < 4u && set.glide <= 20u && set.restore <= 1u && set.edited <= 1u &&
         set.accent < NPALETTES && set.arp <= 1u && set.saver_t < NSAVER_T &&
         (set.preset < NFACT || (set.preset >= PRE_USER && set.preset < PRE_USER + NUSER) || set.preset == NO_PRESET ||
          set.preset == PRE_RANDOM);
    for (i = 0; ok && i < NP; i++)
        ok = set.v[i] <= PD[i].max;
    if (!ok)
        settings_defaults();
    else if (!set.restore)
        sound_defaults();
    {
        ubank_t b;
        bank_load(&b);
        bank_shown(&b);
    }
    mo.act = 0;
    palette_set(set.accent);                 /* (the platform set APP_PALETTE before: this is the one kept) */
}

void app_init(void)
{
    settings_load();
    gr_init(grain_ring, RING_LOG2, 0x4D75726Du);
    gr_fx_init(reverb_buf, delay_buf, DELAY_LOG2);
    params_apply();
    plat_usb_audio_route(1);                 /* the USB audio is the engine's input */
}

/* ----------------------------------------------------------------- audio --- */
#ifdef PLAT_WEB
/* the browser emulator (tools/build.py --web) has no USB audio, and murmur only plays what comes in: there a sound of
 * its own stands in for the input, so the flock has something to fly through. Soft plucks on a pentatonic scale, one
 * every 0.3-1.2 s (each a sine and its octave, dying away over ~2 s), over a quiet drone a fifth apart. The FM-1 never
 * has it */
#define DEMO_V 4u
static struct {
    float ph[DEMO_V], hz[DEMO_V], amp[DEMO_V], dph[2];
    uint32_t next, rng, v;
} demo = {{0}, {0}, {0}, {0}, 0, 0x1234567u, 0};
static const int32_t *demo_in(uint32_t n)
{
    static int32_t buf[2u * APP_BLOCK];
    static const float PENTA[10] = {220.0f, 261.63f, 293.66f, 329.63f, 392.0f, 440.0f, 523.25f, 587.33f, 659.26f,
                                    783.99f};
    const float tau = 6.2831853f, sr = 1.0f / 44100.0f, decay = 0.99997f;   /* (~2 s to near silence) */
    uint32_t i, k;
    if (n > APP_BLOCK)
        n = APP_BLOCK;
    for (i = 0; i < n; i++) {
        float x = 0.0f;
        if (demo.next == 0u) {               /* a new pluck */
            demo.rng = demo.rng * 1664525u + 1013904223u;
            k = demo.v++ % DEMO_V;
            demo.hz[k] = PENTA[(demo.rng >> 8) % 10u];
            demo.amp[k] = 0.22f;
            demo.ph[k] = 0.0f;
            demo.next = 13230u + (demo.rng >> 16) % 39690u;   /* 0.3 .. 1.2 s */
        }
        demo.next--;
        for (k = 0; k < DEMO_V; k++) {
            if (demo.amp[k] < 1e-4f)
                continue;
            x += demo.amp[k] * (fm_sinf(demo.ph[k]) + 0.35f * fm_sinf(2.0f * demo.ph[k]));
            demo.ph[k] += tau * demo.hz[k] * sr;
            if (demo.ph[k] > tau)
                demo.ph[k] -= tau;
            demo.amp[k] *= decay;
        }
        x += 0.05f * (fm_sinf(demo.dph[0]) + fm_sinf(demo.dph[1]));   /* the drone: A2 and E3 */
        demo.dph[0] += tau * 110.0f * sr;
        demo.dph[1] += tau * 164.81f * sr;
        if (demo.dph[0] > tau)
            demo.dph[0] -= tau;
        if (demo.dph[1] > tau)
            demo.dph[1] -= tau;
        buf[2u * i] = buf[2u * i + 1u] = (int32_t)(x * 8388607.0f * 0.8f);
    }
    return buf;
}
#endif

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
#ifdef PLAT_WEB
    gr_process(&p, plat_usb_audio_in() ? plat_usb_audio_in() : demo_in(n), lr, n);
#else
    {
        uint32_t t0 = plat_ticks24(), d;
        gr_process(&p, plat_usb_audio_in(), lr, n);
        d = plat_ticks24() - t0;
        if (d > rend_pk)
            rend_pk = d;
    }
#endif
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
    uint32_t peak;                           /* the engine's longest block in the last second, % of its time */
    uint32_t home_at;                        /* HOME went down (plat_ms | 1), 0 up; and the hold done with */
    uint32_t touched;                        /* the last key, button or knob (plat_ms): the screen saver's clock */
    uint8_t saver;                           /* the screen saver showing */
    uint8_t wake_clear;                      /* it was just woken: the screen to clear before the next frame */
    uint8_t home_held;
    gr_stats_t st;
} ui;

static void int_text(int32_t v, char *b, int plus)
{
    char t[12];
    int n = 0;
    uint32_t u = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;   /* (so: INT32_MIN too, whose -v overflows) */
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
    case P_SPECIES:
        text_cat(b, SPECIES_NAME[v < GR_SPECIES ? v : 0u]);
        break;
    case P_DRTYPE:
        text_cat(b, DRTYPE_NAME[v & 3u]);
        break;
    case P_LSHAPE:
        text_cat(b, LSHAPE_NAME[v < 6u ? v : 0u]);
        break;
    case P_LDEST:
        text_cat(b, LFO_DEST_NAME[v % NLDEST]);
        break;
    case P_AIV:
        text_cat(b, ARP_NAME[v < NARPS ? v : 0u]);
        break;
    case P_ADIR:
        text_cat(b, ADIR_NAME[v & 3u]);
        break;
    case P_ARATE:                            /* GRAIN (a step a new grain), then 0.1 .. 20 Hz */
        if (v)
            num1_text(ARP_HZ(v), b, "Hz");
        else
            text_cat(b, "GRAIN");
        break;
    case P_LRATE:                            /* 0.02 .. 10 Hz */
        num1_text(0.02f * fm_exp2f((float)v / 127.0f * 8.9658f), b, "Hz");
        break;
    case P_CHRATE:                           /* 0.05 .. 5 Hz, as fx.c */
        num1_text(0.05f * fm_exp2f((float)v / 127.0f * 6.6439f), b, "Hz");
        break;
    case P_GAIN: {                           /* dB, signed */
        float db = GAIN_DB(v);
        b[0] = db < -0.05f ? '-' : '+';
        b[1] = 0;
        num1_text(db < 0.0f ? -db : db, b + 1, "dB");
        break;
    }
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
    return set.v[P_MODE] ? p == P_FORM || p == P_MORPH || p == P_SPECIES : p == P_SPEED;
}

/* a parameter changed by hand (a knob, MIDI): it leaves the glide, and the preset is edited */
static void param_touched(uint32_t p)
{
    mo.act &= ~(1ull << p);
    mark_dirty();
    if (!set.edited && set.preset != NO_PRESET && p != P_GAIN) {   /* (GAIN: no preset's) */
        set.edited = 1;
        ui.redraw = 1;                       /* (the header's name gets its "*") */
    }
}

static void param_step(uint32_t p, int32_t e)
{
    int32_t step = e * ((e > 2 || e < -2) && PD[p].max > 24u ? 4 : 1);   /* a fast turn moves further */
    int32_t v = clamp((int32_t)set.v[p] + step, 0, PD[p].max);
    char t[32];
    if (v == set.v[p])
        return;
    set.v[p] = (uint8_t)v;
    param_touched(p);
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
    page_row = 0;
    ui.redraw_params = 1;
    app_say("PAGE", PAGE_NAME[set.page]);
}

static void row_go(uint32_t r)               /* a row of the page (ALGO; FX again) */
{
    if (r >= PAGE_ROWS[set.page] || r == page_row)
        return;
    page_row = (uint8_t)r;
    ui.redraw_params = 1;
    app_say(PAGE_NAME[set.page], ROW_NAME[set.page][r] ? ROW_NAME[set.page][r] : "");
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

/* ---- the presets: loading, gliding, stepping */
static int preset_values(uint32_t id, uint8_t *v)   /* 0: no such preset (an empty or a bad slot) */
{
    uint32_t i;
    if (id < NFACT) {
        fact_values(id, v);
        return 1;
    }
    ubank_t b;
    if (id < PRE_USER || !user_used(id - PRE_USER))
        return 0;
    bank_load(&b);
    if (!b.p[id - PRE_USER].used)
        return 0;
    for (i = 0; i < NP; i++) {
        v[i] = b.p[id - PRE_USER].v[i];
        if (v[i] > PD[i].max)
            return 0;
    }
    return 1;
}

static void morph_to(const uint8_t *to)      /* to these values: at once (GLIDE 0), or gliding there */
{
    uint32_t i;
    uint64_t act = 0;
    for (i = 0; i < NP; i++) {
        float now = vf(i);
        mo.from[i] = now;
        mo.to[i] = to[i];
        if (i == P_GAIN)                     /* (the input's gain: the source's, no preset's) */
            continue;
        if (i != P_MODE && i != P_QUAL && i != P_SPECIES && i != P_DRTYPE && i != P_LSHAPE && i != P_LDEST &&
            i != P_AIV && i != P_ADIR && set.glide && now != (float)mo.to[i])
            act |= 1ull << i;                /* (MODE, QUAL, SPECIES, TYPE, SHAPE, DEST, INTERVAL, DIR can only
                                              * switch: at once) */
        else
            set.v[i] = to[i];
    }
    mo.k = 0.0f;
    mo.t0 = plat_ms();
    mo.dur = (uint32_t)set.glide * 500u;
    mo.act = act;
    params_apply();
    ui.redraw_params = 1;
}

static void morph_tick(void)                 /* each frame: the glide on (the values shown follow it) */
{
    uint32_t i, t;
    float f;
    if (!mo.act)
        return;
    t = plat_ms() - mo.t0;
    f = t >= mo.dur ? 1.0f : (float)t / (float)mo.dur;
    mo.k = f * f * (3.0f - 2.0f * f);        /* (eased in and out) */
    for (i = 0; i < NP; i++)
        if (mo.act & (1ull << i))
            set.v[i] = (uint8_t)(vf(i) + 0.5f);
    if (f >= 1.0f)
        mo.act = 0;                          /* (there: set.v holds the preset's values) */
    params_apply();
    ui.redraw_params = 1;
}

static void preset_load(uint32_t id)
{
    uint8_t v[NP];
    char nm[NAME_LEN + 1];
    if (!preset_values(id, v))
        return;
    morph_to(v);
    set.preset = (uint8_t)id;
    set.edited = 0;
    mark_dirty();
    name_of(id, nm);
    app_say(id < NFACT ? "PRESET" : "USER", nm);
}

/* SEQ: a random sound, every parameter anywhere in its range, glided to as a preset is; but GAIN (the source's) and
 * QUAL (a change clears the buffer) kept, and so that it stays a sound: DENS away from noon (no new grains), PITCH an
 * interval (to two octaves either way), MIX at least half wet, FDBK under 60 %, GRAINS 4 at least, DRIVE's LEVEL and
 * the LFO's DEPTH under about half */
static uint32_t rnd_s = 0x9E3779B9u;
static uint32_t rnd(uint32_t n)              /* 0 .. n-1 (xorshift32) */
{
    rnd_s ^= rnd_s << 13;
    rnd_s ^= rnd_s >> 17;
    rnd_s ^= rnd_s << 5;
    return rnd_s % n;
}

static void randomize(void)
{
    uint8_t v[NP];
    uint32_t i;
    rnd_s ^= plat_ms() * 2654435761u;        /* (when it is pressed: a different roll each time) */
    if (!rnd_s)
        rnd_s = 0x9E3779B9u;
    for (i = 0; i < NP; i++)
        v[i] = (uint8_t)rnd(PD[i].max + 1u);
    v[P_GAIN] = set.v[P_GAIN];
    v[P_QUAL] = set.v[P_QUAL];
    v[P_DENS] = (uint8_t)(rnd(2) ? 84u + rnd(44) : rnd(32));
    {
        static const int8_t IV[] = {-24, -19, -12, -7, -5, 0, 0, 0, 5, 7, 12, 19, 24};
        v[P_PITCH] = (uint8_t)(48 + IV[rnd(sizeof IV)]);
    }
    v[P_MIX] = (uint8_t)(64u + rnd(64));
    v[P_FDBK] = (uint8_t)rnd(77);
    v[P_GRAINS] = (uint8_t)(4u + rnd(GR_MAX_GRAINS - 3u));
    v[P_DRMIX] = (uint8_t)rnd(80);           /* (DRIVE, the LFO: some, never all) */
    v[P_LDEPTH] = (uint8_t)rnd(60);
    morph_to(v);
    set.preset = PRE_RANDOM;
    set.edited = 0;
    mark_dirty();
    app_say("RANDOM", "");
}

/* the presets the PRESET knob steps through, in order (OPTIONS' PRESETS): ids into l, the count back */
enum { SCROLL_FACT, SCROLL_FACT_USER, SCROLL_USER, SCROLL_USER_FACT };
static const char *const SCROLL_NAME[4] = {"FACTORY", "FACTORY+USER", "USER", "USER+FACTORY"};
static uint32_t preset_list(uint8_t *l)
{
    uint32_t n = 0, i, pass;
    for (pass = 0; pass < 2u; pass++) {
        int user = set.scroll == SCROLL_USER || set.scroll == SCROLL_USER_FACT ? pass == 0u : pass == 1u;
        if (pass == 1u && (set.scroll == SCROLL_FACT || set.scroll == SCROLL_USER))
            break;
        if (user) {
            for (i = 0; i < NUSER; i++)
                if (user_used(i))
                    l[n++] = (uint8_t)(PRE_USER + i);
        } else {
            for (i = 0; i < NFACT; i++)
                l[n++] = (uint8_t)i;
        }
    }
    return n;
}

static void preset_step(int32_t e)           /* the PRESET knob: the next (or the one before), round */
{
    uint8_t l[NFACT + NUSER];
    uint32_t n = preset_list(l), i;
    int32_t at = -1;
    if (!n) {
        app_say("PRESETS", "NO USER PRESETS");
        return;
    }
    for (i = 0; i < n; i++)
        if (l[i] == set.preset)
            at = (int32_t)i;
    if (at < 0)                              /* (none of these loaded: the first, or the last) */
        at = e > 0 ? -1 : (int32_t)n;
    at = ((at + (e > 0 ? 1 : -1)) % (int32_t)n + (int32_t)n) % (int32_t)n;
    preset_load(l[at]);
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
                param_touched(p);
                ui.touched_at[p] = plat_ms() | 1u;
                ui.redraw_params = 1;
                params_apply();
            } else if (d1 == 64u) {
                freeze_set(d2 >= 64u);
            }
        } else if ((st & 0xF0u) == 0xC0u) {  /* program change: 0..9 the factory presets, 10.. the user's slots */
            if (d1 < NFACT)
                preset_load(d1);
            else if (d1 - NFACT < NUSER)
                preset_load(PRE_USER + d1 - NFACT);
        }
    }
}

/* ------------------------------------------------------------- options --- */
/* HOME held: the options, over the view and the parameters. SELECT moves between them, any knob changes one, HOME
 * (or a page's button) goes back. INPUT is the USB host mode, never kept (power-on is always the computer); the rest
 * are saved with the sound when SAVE is pressed (LAST) */
#define HOME_HOLD_MS 600u
enum { OPT_INPUT, OPT_BIRDS, OPT_COLOR, OPT_SAVER, OPT_SAVER_T, OPT_SCALE, OPT_PRESETS, OPT_GLIDE, OPT_RESTORE,
       OPT_MIDI, OPT_STATUS, OPT_VERSION, NOPT };
static const char *const OPT_NAME[NOPT] = {"INPUT", "BIRDS", "COLOR", "SAVER", "SAVER AFTER", "KEY SCALE",
                                            "PRESETS", "GLIDE", "RESTORE", "MIDI CH", "STATUS", "VERSION"};
static struct {
    uint8_t on, row;
} opt;

#define OPT_TEXT 64u                         /* opt_text's buffer: its longest, STATUS, four counts of up to 11
                                              * characters each and their labels, is 58 with its terminator */
static void opt_text(uint32_t o, char *b)
{
    b[0] = 0;
    switch (o) {
    case OPT_INPUT: text_cat(b, plat_usb_host_state() == USBH_OFF ? "COMPUTER" : "INTERFACE"); break;
    case OPT_BIRDS: text_cat(b, set.contain ? "INSIDE" : "FREE"); break;
    case OPT_SAVER: text_cat(b, SAVER_NAME[set.saver_off & 3u]); break;
    case OPT_SAVER_T: text_cat(b, SAVER_T_NAME[set.saver_t < NSAVER_T ? set.saver_t : 0]); break;
    case OPT_COLOR: text_cat(b, PALETTES[set.accent % NPALETTES].name); break;
    case OPT_STATUS: {                       /* (read only) the render's load, the dropouts and the flash erases that
                                              * held the sound, since power-on: for chasing crackles */
        char d[12];
        int_text((int32_t)plat_cpu_pct(), d, 0);
        text_cat(b, d);
        text_cat(b, "% PK ");
        int_text((int32_t)ui.peak, d, 0);
        text_cat(b, d);
        text_cat(b, "% XR ");
        int_text((int32_t)plat_xruns(), d, 0);
        text_cat(b, d);
        text_cat(b, " H ");
        int_text((int32_t)plat_flash_held(), d, 0);
        text_cat(b, d);
        break;
    }
    case OPT_VERSION: text_cat(b, APP_VERSION); break;   /* (read only: tools/build.py --release's, else fm1b_config.h's
                                                          * DEV) */
    case OPT_SCALE: text_cat(b, SCALE_NAME[set.scale < NSCALES ? set.scale : 0]); break;
    case OPT_PRESETS: text_cat(b, SCROLL_NAME[set.scroll & 3u]); break;
    case OPT_GLIDE:
        if (set.glide)
            num1_text((float)set.glide * 0.5f, b, "s");
        else
            text_cat(b, "OFF");
        break;
    case OPT_RESTORE: text_cat(b, set.restore ? "ON" : "OFF"); break;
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
    char t[OPT_TEXT];
    switch (opt.row) {
    case OPT_STATUS:
    case OPT_VERSION: return;                /* (read only) */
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
    case OPT_PRESETS: {
        int32_t c = clamp((int32_t)set.scroll + (e > 0 ? 1 : -1), 0, 3);
        if (c == set.scroll)
            return;
        set.scroll = (uint8_t)c;
        break;
    }
    case OPT_GLIDE: {                        /* 0 (at once) .. 10 s, by half seconds */
        int32_t c = clamp((int32_t)set.glide + (e > 0 ? 1 : -1), 0, 20);
        if (c == set.glide)
            return;
        set.glide = (uint8_t)c;
        break;
    }
    case OPT_RESTORE:
        if (set.restore == (e > 0))
            return;
        set.restore = (uint8_t)(e > 0);
        break;
    case OPT_COLOR:                          /* the themes, round */
        set.accent = (uint8_t)((set.accent + (e > 0 ? 1u : NPALETTES - 1u)) % NPALETTES);
        palette_set(set.accent);
        ui.redraw = 1;                       /* (all of the screen in the new colour) */
        break;
    case OPT_SAVER: {                        /* in the order shown: OFF, FLOCK, WAVE+FLOCK, FULL */
        static const uint8_t ORDER[4] = {SV_OFF, SV_FLOCK, SV_WAVE, SV_FULL}, AT[4] = {1, 0, 2, 3};
        int32_t c = clamp((int32_t)AT[set.saver_off & 3u] + (e > 0 ? 1 : -1), 0, 3);
        if (ORDER[c] == set.saver_off)
            return;
        set.saver_off = ORDER[c];
        break;
    }
    case OPT_SAVER_T: {                      /* in the order shown: 10 s, 30 s, 1, 2, 5, 10 min */
        static const uint8_t ORDER[NSAVER_T] = {1, 0, 2, 3, 4, 5}, AT[NSAVER_T] = {1, 0, 2, 3, 4, 5};
        int32_t c = clamp((int32_t)AT[set.saver_t < NSAVER_T ? set.saver_t : 0] + (e > 0 ? 1 : -1), 0,
                          (int32_t)NSAVER_T - 1);
        if (ORDER[c] == set.saver_t)
            return;
        set.saver_t = ORDER[c];
        break;
    }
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
    mark_dirty();
    opt_text(opt.row, t);
    app_say(OPT_NAME[opt.row], t);
}

static void opt_row(int32_t e)               /* SELECT on the options: the row, not round */
{
    int32_t r = clamp((int32_t)opt.row + (e > 0 ? 1 : -1), 0, NOPT - 1);
    char t[OPT_TEXT];
    if (r == opt.row)
        return;
    opt.row = (uint8_t)r;
    opt_text(opt.row, t);
    if (ann_on())
        ann_say(OPT_NAME[opt.row], t, ANN_NOW);
}

/* --------------------------------------------------------- SAVE screen --- */
/* SAVE: the user presets, listed. SELECT a slot; PLAY loads it; OCT- deletes it (OCT- again confirms, anything
 * else cancels); SAVE again names it and saves the sound there: the name screen, where the keys type A..Z and a space
 * (the top key), as the Deluge types on its pads; K1 turns the letter under the cursor through all of CHARS, as
 * norns' text entry scrolls them; K2 moves the cursor; OCT+ deletes the letter before it; SAVE saves, HOME goes back
 * to the list (docs/SOURCES.md 17, 18). HOME on the list: back */
static const char CHARS[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-+.!#&'/";
static struct {
    uint8_t on, naming, slot, cur, del_ask;
    char name[NAME_LEN];
} sv;

static void settings_save(void)              /* LAST: the sound and the options as they are (a glide: where it goes) */
{
    settings_t s = set;
    uint32_t i;
    if (!set_dirty)
        return;
    for (i = 0; i < NP; i++)
        if (mo.act & (1ull << i))
            s.v[i] = mo.to[i];
    if (plat_store_save(OBJ_SETTINGS, &s, sizeof s) == 0)
        set_dirty = 0;
}

static void save_open(int on)                /* the list (the settings saved first: LAST), or back from it */
{
    sv.on = (uint8_t)(on != 0);
    sv.naming = sv.del_ask = 0;
    ui.redraw_params = 1;
    if (!on)
        return;
    opt.on = 0;
    settings_save();
    if (set.preset >= PRE_USER && set.preset < PRE_USER + NUSER)
        sv.slot = (uint8_t)(set.preset - PRE_USER);   /* (the user preset loaded: its slot) .. */
    else
        for (sv.slot = 0; sv.slot < NUSER - 1u && user_used(sv.slot); sv.slot++)
            ;                                /* .. else the first free one */
}

static void name_open(void)                  /* SAVE on the list: the name, from the slot's (or the preset loaded) */
{
    uint32_t i, n;
    char nm[NAME_LEN + 1];
    name_of(user_used(sv.slot) ? PRE_USER + sv.slot : set.preset, nm);
    if (!nm[0])
        text_cat(nm, "USER");
    for (i = 0, n = 0; i < NAME_LEN; i++)
        sv.name[i] = nm[n] ? nm[n++] : ' ';
    sv.cur = (uint8_t)(n < NAME_LEN ? n : NAME_LEN - 1u);
    sv.naming = 1;
}

static void save_write(void)                 /* the sound now into the slot, named */
{
    ubank_t b;
    upreset_t *u = &b.p[sv.slot];
    uint32_t i;
    char nm[NAME_LEN + 1];
    bank_load(&b);
    for (i = 0; i < NAME_LEN; i++)
        u->name[i] = sv.name[i];
    for (i = 0; i < NP; i++)                 /* (gliding: where it is going) */
        u->v[i] = mo.act & (1ull << i) ? mo.to[i] : set.v[i];
    u->used = 1;
    if (plat_store_save(OBJ_PRESETS, &b, sizeof b) != 0) {
        app_say("SAVE", "FAILED");
        return;
    }
    bank_shown(&b);
    set.preset = (uint8_t)(PRE_USER + sv.slot);
    set.edited = 0;
    mark_dirty();
    name_of(set.preset, nm);
    app_say("SAVED", nm);
}

static void save_delete(void)
{
    ubank_t b;
    upreset_t *u = &b.p[sv.slot];
    uint32_t i;
    bank_load(&b);
    u->used = 0;
    for (i = 0; i < NAME_LEN; i++)
        u->name[i] = ' ';
    if (plat_store_save(OBJ_PRESETS, &b, sizeof b) != 0) {
        app_say("DELETE", "FAILED");
        return;
    }
    bank_shown(&b);
    if (set.preset == PRE_USER + sv.slot) {
        set.preset = NO_PRESET;
        mark_dirty();
    }
    app_say("DELETED", "");
}

static void save_button(uint32_t k)          /* a button pressed on the SAVE screens */
{
    if (sv.naming) {
        switch (k) {
        case B_SAVE:
            save_write();
            sv.naming = 0;
            break;
        case B_OCTUP:                        /* backspace */
            if (sv.cur > 0u) {
                uint32_t i;
                for (i = sv.cur - 1u; i + 1u < NAME_LEN; i++)
                    sv.name[i] = sv.name[i + 1u];
                sv.name[NAME_LEN - 1u] = ' ';
                sv.cur--;
            }
            break;
        case B_HOME:
            sv.naming = 0;                   /* (back to the list, nothing saved) */
            break;
        default: break;
        }
        return;
    }
    if (sv.del_ask) {
        sv.del_ask = 0;
        if (k == B_OCTDN)
            save_delete();
        else
            app_say("NOT DELETED", "");
        return;
    }
    switch (k) {
    case B_SAVE: name_open(); break;
    case B_PLAY:
        if (user_used(sv.slot))
            preset_load(PRE_USER + sv.slot);
        else
            app_say("EMPTY", "SLOT");
        break;
    case B_OCTDN:
        if (user_used(sv.slot))
            sv.del_ask = 1;
        break;
    case B_HOME: save_open(0); break;
    default: break;
    }
}

static void save_type(uint32_t key)          /* a key: its letter at the cursor (the top key a space), on */
{
    sv.name[sv.cur] = key < 26u ? (char)('A' + key) : ' ';
    if (sv.cur + 1u < NAME_LEN)
        sv.cur++;
}

static void save_letter(int32_t e)           /* K1: the letter under the cursor, through CHARS, round */
{
    int32_t n = (int32_t)sizeof CHARS - 1, i;
    for (i = 0; i < n && CHARS[i] != sv.name[sv.cur]; i++)
        ;
    i = ((i + e) % n + n) % n;
    sv.name[sv.cur] = CHARS[i];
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
/* After OPTIONS' SAVER AFTER (SAVER_S) with no key, button or knob touched (MIDI does not count: a sequencer may play it for hours), the
 * whole screen shows, by OPTIONS' SAVER: FLOCK, the flock alone, as the view draws it (across, its place in the
 * window, newest right; down, its stereo place); WAVE+FLOCK, the same over the window's stretch of the buffer, its
 * waveform the screen's height; FULL, the view itself the whole screen (all of the buffer, the window on it, the
 * flock). The next touch only wakes the screen (that press or turn does nothing else) */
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
    int32_t bx[GR_MAX_GRAINS], by[GR_MAX_GRAINS], cx = 0, half = 0;
    int16_t mn[240], mx[240];
    uint32_t nb = gr_flock(b, GR_MAX_GRAINS), band, i, x, mode = set.saver_off & 3u;
    glow_step(b, nb);
    if (mode == SV_WAVE || mode == SV_FULL) {   /* the waveform, a column per 1/240 of what it shows */
        uint32_t len, fill;
        float c, w;
        gr_stats(&ui.st);                    /* (the frame's own stats wait while the saver shows) */
        len = ui.st.ring_len;
        fill = ui.st.fill_q16;
        c = v01(P_POS) * (float)fill / 65536.0f;
        w = v01(P_WIDTH) * (float)fill / 65536.0f;
        cx = 239 - (int32_t)(c * 239.0f);
        half = (int32_t)(w * 239.0f * 0.5f);
        for (x = 0; x < 240u; x++) {
            float a0, a1;
            if (mode == SV_FULL) {           /* all of it, newest right, as the view */
                a0 = (float)(239u - x) / 240.0f;
                a1 = (float)(240u - x) / 240.0f;
            } else {                         /* the window's stretch, at the birds' scale (its edges at 8 and 232) */
                a0 = c - ((float)x + 1.0f - 120.0f) / 112.0f * w * 0.5f;
                a1 = c - ((float)x - 120.0f) / 112.0f * w * 0.5f;
            }
            a0 = a0 < 0.0f ? 0.0f : a0 > 1.0f ? 1.0f : a0;
            a1 = a1 < 0.0f ? 0.0f : a1 > 1.0f ? 1.0f : a1;
            mn[x] = mx[x] = 0;
            if (a1 > a0)
                gr_span((uint32_t)(a0 * (float)len), (uint32_t)(a1 * (float)len) + 1u, &mn[x], &mx[x]);
        }
    }
    for (band = 0; band < 3u; band++) {
        int32_t y0 = (int32_t)band * 80;
        cv_begin(240, 80, C_BLACK);
        if (mode == SV_FULL)
            cv_rect(cx - half, 0, 2 * half + 1, 80, C_LINE);   /* the window */
        if (mode == SV_WAVE || mode == SV_FULL)
            for (x = 0; x < 240u; x++) {
                int32_t t = 120 - (int32_t)mx[x] * 116 / 32768 - y0, u = 120 - (int32_t)mn[x] * 116 / 32768 - y0;
                if (u > t)
                    cv_rect((int32_t)x, t, 1, u - t, C_DIM);
                else
                    cv_pset((int32_t)x, 120 - y0, C_DIM);
            }
        for (i = 0; i < nb; i++) {
            if (mode == SV_FULL) {           /* where it reads in all of the buffer */
                bx[i] = 239 - (int32_t)((uint32_t)b[i].pos * 239u / 65535u);
                by[i] = 120 - (int32_t)b[i].pan * 116 / 32767 - y0;
            } else {
                bx[i] = 120 - (int32_t)b[i].wx * 112 / 32767;
                by[i] = 120 - (int32_t)b[i].pan * 112 / 32767 - y0;
            }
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
    if (sv.naming) {                         /* naming: the keys type (no notes); the buttons are the screen's */
        if (keys_held) {
            keys_held = 0;
            params_apply();
        }
        for (k = 0; k < NKEYS; k++)
            if ((keys & (1u << k)) && !(ui.keys & (1u << k)))
                save_type(k);
    } else if (keys != keys_held) {          /* the keys held: their notes stream (key 0 is F3) */
        keys_held = keys;
        params_apply();
    }
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        if (sv.on) {
            if (k == B_ENV || k == B_SEL || k == B_GLO || k == B_LFO || k == B_FX || k == B_EDIT)
                save_open(0);                /* (a page's button: back, and there) */
            else {
                save_button(k);
                continue;
            }
        }
        if (opt.on && k != B_HOME && k != B_REC && k != B_PLAY && k != B_SAVE && k != B_OCTDN && k != B_OCTUP)
            opt_open(0);                     /* a page's button (or EDIT) leaves the options, and goes there */
        switch (k) {
        case B_EDIT: page_go(PG_MOTION); break;   /* a page each (SELECT scrolls them, below) */
        case B_ENV: page_go(PG_ENV); break;
        case B_SEL: page_go(PG_FLOCK); break;
        case B_GLO: page_go(PG_GLOBAL); break;
        case B_LFO: page_go(PG_LFO); break;
        case B_FX:
            if (set.page == PG_FX)
                row_go((page_row + 1u) % PAGE_ROWS[PG_FX]);   /* (FX again: its next row, round) */
            else
                page_go(PG_FX);
            break;
        case B_REC: freeze_set(!frozen); break;
        case B_ARP:                          /* ARP: on / off (its RATE, INTERVAL, DIR: FX's ARP row) */
            set.arp = (uint8_t)!set.arp;
            params_apply();
            mark_dirty();
            app_say("ARP", set.arp ? ARP_NAME[set.v[P_AIV] < NARPS ? set.v[P_AIV] : 0] : "OFF");
            break;
        case B_PLAY: trig_req++; break;
        case B_SEQ: randomize(); break;     /* (all the settings: a random sound) */
        case B_HOME: ui.home_at = plat_ms() | 1u; ui.home_held = 0; break;   /* (a tap or a hold: below) */
        case B_OCTDN:
        case B_OCTUP: {
            int32_t o = clamp(set.octave + (k == B_OCTUP ? 1 : -1), -2, 2);
            char t[4];
            if (o != set.octave) {
                set.octave = (int8_t)o;
                mark_dirty();
                params_apply();              /* (the held keys' notes move with it) */
                int_text(o, t, 1);
                app_say("OCTAVE", o ? t : "0");
            }
            break;
        }
        case B_SAVE: save_open(1); break;   /* the user presets (and the settings saved, for power-on) */
        default: break;
        }
    }
    if (ui.home_at) {                        /* HOME: held, the options; let go before that, home: the GRAIN page (or,
                                              * on the options, back) */
        if (!(btn & (1u << B_HOME))) {
            if (!ui.home_held) {
                if (opt.on)
                    opt_open(0);
                else
                    page_go(PG_GRAIN);
            }
            ui.home_at = 0;
        } else if (!ui.home_held && (plat_ms() | 1u) - ui.home_at >= HOME_HOLD_MS) {   /* (| 1 as home_at: */
            /* else a press at an even ms is a ms ahead of the clock, and held at once) */
            ui.home_held = 1;
            opt_open(1);
        }
    }
    if (sv.on) {                             /* SAVE: SELECT the slot; naming, K1 the letter, K2 the cursor */
        if ((e = enc_read(EN_SELECT)) != 0 && !sv.naming) {
            sv.slot = (uint8_t)clamp((int32_t)sv.slot + e, 0, (int32_t)NUSER - 1);
            sv.del_ask = 0;
        }
        if ((e = enc_read(EN_K1)) != 0 && sv.naming)
            save_letter(e);
        if ((e = enc_read(EN_K2)) != 0 && sv.naming)
            sv.cur = (uint8_t)clamp((int32_t)sv.cur + e, 0, (int32_t)NAME_LEN - 1);
        for (i = 2; i < 4u; i++)
            enc_read(EN_K1 + (int)i);        /* (the rest: dropped) */
        enc_read(EN_ALGO);
        enc_read(EN_PRESET);
    } else if (opt.on) {                     /* the options: any knob the row's value, SELECT the row */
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
            if ((e = enc_read(EN_K1 + (int)i)) != 0 && PAGE_P(i) != NONE && !param_off(PAGE_P(i)))
                param_step(PAGE_P(i), e);
        if ((e = enc_read(EN_ALGO)) != 0)    /* ALGO: the page's rows, down and up */
            row_go((uint32_t)clamp((int32_t)page_row + (e > 0 ? 1 : -1), 0, (int32_t)PAGE_ROWS[set.page] - 1));
        if ((e = enc_read(EN_PRESET)) != 0)
            preset_step(e);
        if ((e = enc_read(EN_SELECT)) != 0)
            page_step(e);
    }
    ui.keys = keys;
    ui.btn = btn;
    plat_glow(1);
    {
        static const uint8_t PAGE_BTN[NPAGES] = {NONE, B_FX, B_SEL, B_ENV, B_LFO, B_EDIT, B_GLO};   /* the page's
                                                                                               * shortcut, lit */
        uint32_t pb = PAGE_BTN[set.page] != NONE ? 1u << PAGE_BTN[set.page] : 0u;
        plat_leds(pb | (frozen ? 1u << B_REC : 0u) | (set.arp ? 1u << B_ARP : 0u) | (opt.on ? 1u << B_HOME : 0u) |
                      (sv.on ? 1u << B_SAVE : 0u) | (btn & (1u << B_PLAY)),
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
        char nm[NAME_LEN + 2];
        name_of(set.preset, nm);
        if (!nm[0])
            text_cat(nm, set.preset == NO_PRESET ? APP_NAME : "-");
        if (set.edited && set.preset != NO_PRESET)
            text_cat(nm, "*");                /* (changed since it was loaded) */
        cv_text(8, 6, &FONT_B, nm, C_WHITE);
        {                                     /* where the knobs are: the page, and its row's name (FX DRIVE) */
            const char *pn = PAGE_NAME[set.page], *rn = ROW_NAME[set.page][page_row];
            int32_t w = text_w(&FONT_XS, pn) + (rn ? 5 + text_w(&FONT_XS, rn) : 0);
            int32_t x = cv_text(232 - w, 4, &FONT_XS, pn, C_WHITE);
            if (rn)
                cv_text(x + 5, 4, &FONT_XS, rn, C_HI);
        }
        cv_text(232 - text_w(&FONT_XS, src), 18, &FONT_XS, src,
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
    char t[32];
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
    if (PAGE_ROWS[set.page] > 1u) {          /* rows: a mark each down the right edge, this one lit */
        for (i = 0; i < PAGE_ROWS[set.page]; i++)
            cv_rect(237, 20 + (int32_t)i * 9, 3, 6, i == page_row ? C_HI : C_DIM);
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
        uint32_t p = PAGE_P(i);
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

/* a help item: the button (or control) in brackets, highlighted, then what it does; the x after it */
static int32_t help_item(int32_t x, int32_t y, const char *btn, const char *what)
{
    x = cv_text(x, y, &FONT_XS, "[", C_HI);
    x = cv_text(x, y, &FONT_XS, btn, C_HI);
    x = cv_text(x, y, &FONT_XS, "]", C_HI);
    return cv_text(x + 4, y, &FONT_XS, what, C_WHITE) + 12;
}

/* a row of help items (button, what, ..: n pairs) across the screen, from the left edge to `right`, evenly spaced */
static void help_row(int32_t y, const char *const *it, uint32_t n, int32_t right)
{
    int32_t w = 0, gap, x = 2;
    uint32_t i;
    for (i = 0; i < n; i++)
        w += text_w(&FONT_XS, "[]") + text_w(&FONT_XS, it[2u * i]) + 4 + text_w(&FONT_XS, it[2u * i + 1u]);
    gap = n > 1u ? (right - 2 - w) / (int32_t)(n - 1u) : 0;
    gap = gap < 2 ? 2 : gap;
    for (i = 0; i < n; i++)
        x = help_item(x, y, it[2u * i], it[2u * i + 1u]) - 12 + gap;
}

/* the options, over the view and the parameters: six rows at a time (scrolled to the one chosen), a row lit */
static void draw_options(void)
{
    /* six rows in view (scrolled to keep the one chosen in it), at these heights down the two bands; the title above,
     * the help below */
    static const int32_t Y[6] = {16, 38, 60, 82, 104, 126};
    static uint8_t top;
    uint32_t band, r;
    char t[OPT_TEXT];
    if (opt.row < top)
        top = opt.row;
    if (opt.row > top + 5u)
        top = (uint8_t)(opt.row - 5u);
    for (band = 0; band < 2u; band++) {
        cv_begin(240, 80, C_BLACK);
        if (band == 0u) {
            cv_text(4, 0, &FONT_XS, "OPTIONS", C_WHITE);
            if (top > 0u)                    /* (more above: a triangle up) */
                for (r = 0; r < 4u; r++)
                    cv_rect(231 - (int32_t)r, 2 + (int32_t)r, 1 + 2 * (int32_t)r, 1, C_GRAY);
        } else {
            static const char *const HELP[6] = {"SELECT", "ROW", "KNOB", "VALUE", "HOME", "BACK"};
            help_row(64, HELP, 3, 224);      /* (short of the arrow) */
            if (top + 6u < NOPT)             /* (more below: down) */
                for (r = 0; r < 4u; r++)
                    cv_rect(231 - (int32_t)r, 75 - (int32_t)r, 1 + 2 * (int32_t)r, 1, C_GRAY);
        }
        for (r = 0; r < 6u && top + r < NOPT; r++) {
            uint32_t o = top + r;
            int32_t y = Y[r] - (int32_t)band * 80, lit = o == opt.row;
            if ((Y[r] < 80) != (band == 0u))
                continue;
            if (lit)
                cv_rect(0, y - 2, 240, 20, C_LINE);
            cv_text(12, y, &FONT_S, OPT_NAME[o], lit ? C_WHITE : C_GRAY);
            opt_text(o, t);
            cv_text(228 - text_w(&FONT_S, t), y, &FONT_S, t, lit ? C_WHITE : C_HI);
        }
        cv_blit(0, band == 0u ? VIEW_Y : 120u);
    }
}

/* SAVE: the user slots (five, round the one chosen) and the buttons' help; naming: the name (a cell a letter, the
 * cursor under one) and its help */
static void draw_save(void)
{
    uint32_t i;
    char t[24], nm[NAME_LEN + 1];
    if (sv.naming) {
        cv_begin(240, 80, C_BLACK);
        t[0] = 0;
        text_cat(t, "NAME PRESET U");
        i = (uint32_t)text_w(&FONT_XS, t);
        cv_text(4, 0, &FONT_XS, t, C_WHITE);
        t[0] = (char)('0' + (sv.slot + 1u) / 10u);
        t[1] = (char)('0' + (sv.slot + 1u) % 10u);
        t[2] = 0;
        cv_text(4 + (int32_t)i, 0, &FONT_XS, t, C_WHITE);
        if (user_used(sv.slot)) {
            name_of(PRE_USER + sv.slot, nm);
            t[0] = 0;
            text_cat(t, "REPLACES ");
            text_cat(t, nm);
            cv_text(236 - text_w(&FONT_XS, t), 0, &FONT_XS, t, C_HI);
        }
        for (i = 0; i < NAME_LEN; i++) {
            char c[2] = {sv.name[i], 0};
            int32_t cx = 31 + (int32_t)i * 18;
            cv_text(cx + (14 - text_w(&FONT_B, c)) / 2, 22, &FONT_B, c, C_WHITE);
            cv_rect(cx, 44, 14, i == sv.cur ? 3 : 1, i == sv.cur ? C_HI : C_LINE);
        }
        cv_blit(0, VIEW_Y);
        cv_begin(240, 80, C_BLACK);
        {
            static const char *const L1[4] = {"KEYS", "TYPE A-Z", "K1", "PICK CHARACTER"};
            static const char *const L2[4] = {"K2", "MOVE CURSOR", "OCT+", "ERASE"};
            static const char *const L3[4] = {"SAVE", "SAVE", "HOME", "CANCEL"};
            help_row(4, L1, 2, 238);         /* (each line spread to both edges) */
            help_row(24, L2, 2, 238);
            help_row(50, L3, 2, 238);
        }
        cv_blit(0, 120u);
        return;
    }
    {
        int32_t first = (int32_t)sv.slot - 2, r;
        first = first < 0 ? 0 : first > (int32_t)NUSER - 5 ? (int32_t)NUSER - 5 : first;
        for (i = 0; i < 2u; i++) {
            cv_begin(240, 80, C_BLACK);
            if (i == 0u)
                cv_text(4, 0, &FONT_XS, "USER PRESETS", C_WHITE);
            for (r = 0; r < 5; r++) {
                static const int32_t Y[5] = {16, 38, 60, 84, 106};
                uint32_t s = (uint32_t)(first + r), lit = s == sv.slot;
                int32_t y = Y[r] - (int32_t)i * 82;
                if ((Y[r] < 80) != (i == 0u))
                    continue;
                t[0] = 'U';
                t[1] = (char)('0' + (s + 1u) / 10u);
                t[2] = (char)('0' + (s + 1u) % 10u);
                t[3] = 0;
                if (lit)
                    cv_rect(0, y - 2, 240, 20, C_LINE);
                cv_text(12, y, &FONT_S, t, lit ? C_WHITE : C_GRAY);
                if (user_used(s)) {
                    name_of(PRE_USER + s, nm);
                    cv_text(52, y, &FONT_S, nm[0] ? nm : "(NO NAME)", lit ? C_WHITE : C_HI);
                    if (set.preset == PRE_USER + s)
                        cv_text(236 - text_w(&FONT_XS, "LOADED"), y + 2, &FONT_XS, "LOADED", C_GRAY);
                } else {
                    cv_text(52, y, &FONT_S, "EMPTY", C_DIM);
                }
            }
            if (i == 1u) {
                if (sv.del_ask) {
                    static const char *const DEL[4] = {"OCT-", "DELETE", "ANY OTHER", "KEEP"};
                    cv_text(4, 46, &FONT_XS, "DELETE THIS PRESET?", C_WHITE);
                    help_row(62, DEL, 2, 238);
                } else {
                    static const char *const IT[6] = {"SAVE", "SAVE", "PLAY", "LOAD", "OCT-", "DELETE"};
                    help_row(56, IT, 3, 238);
                }
            }
            cv_blit(0, i == 0u ? VIEW_Y : 120u);
        }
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

/* the whole screen, three bands of 80 rows: the word (the version under it, as OPTIONS' VERSION), and the birds as
 * the view draws them */
static void intro_draw(void)
{
    gr_bird_t b[IN_N];
    int32_t bx[IN_N], by[IN_N], wd = text_w(&FONT_L, APP_NAME), wv = text_w(&FONT_XS, APP_VERSION);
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
        if (band == 1u) {
            cv_text((240 - wd) / 2, 120 - y0 - 16, &FONT_L, APP_NAME, APP_SPLASH_RGB);
            cv_text((240 - wv) / 2, 120 - y0 + 22, &FONT_XS, APP_VERSION, C_GRAY);   /* (rows 142..156) */
        }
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
    morph_tick();
    {                                        /* the LFO: moved, the sound's parameters applied again */
        static uint32_t lfo_at;
        float dt = (float)(now - lfo_at) * 0.001f;
        lfo_at = now;
        if (lfo_tick(dt > 0.1f ? 0.1f : dt))
            params_apply();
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
    } else if (set.saver_off != SV_OFF && now - ui.touched >= SAVER_S[set.saver_t < NSAVER_T ? set.saver_t : 0] * 1000u) {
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
        else if (sv.on)
            draw_save();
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
        ui.peak = rend_pk * 100u / (APP_BLOCK * 24000u / 44u);   /* (% of a block's 24 MHz ticks: 24000 / 44, 0.2 %
                                              * over 24e6 / 44100, whose product with APP_BLOCK passes 32 bits) */
        rend_pk = 0;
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
    if (ui.redraw_params && !opt.on && !sv.on) {
        ui.redraw_params = 0;
        draw_params();
    }
}
