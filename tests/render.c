/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* render: run murmur's engine (app/dsp/grain.c, the same code as the firmware) over a WAV file on a PC.
 *
 *   render IN.wav OUT.wav [name=value ...]
 *
 * Parameters (0..1 unless said): position width swirl form size density fade_in fade_out curve spread feedback mix,
 *   detune reverb decay damp dly_time dly_fdbk dly_tone dly_mix (the FX),
 *   pitch (semitones), quality (0..2), grains (1..24), seed,
 *   tail (seconds of silence after the input), freeze_at (seconds: freeze from then on),
 *   flock (a CSV path: the birds' positions every 10 ms, for plotting the murmuration).
 * The input should be 44.1 kHz (the FM-1's rate); other rates are processed as if they were. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "grain.h"
#include "wav.h"

#define RING_LOG2 17u                      /* as the firmware: 256 KiB */
static int16_t ring[1u << RING_LOG2];
#define DELAY_LOG2 15u                     /* as the firmware: 0.74 s */
static int16_t reverb_buf[GR_REVERB_LEN], delay_buf[1u << DELAY_LOG2];

int main(int argc, char **argv)
{
    gr_params_t p;
    wav_t in;
    int32_t *out;
    uint32_t i, tail = 0, frames, seed = 1, freeze_at = 0xFFFFFFFFu;
    const char *flock_path = 0;
    FILE *fl = 0;
    if (argc < 3) {
        fprintf(stderr, "usage: render IN.wav OUT.wav [name=value ...]\n");
        return 2;
    }
    gr_defaults(&p);
    for (i = 3; i < (uint32_t)argc; i++) {
        char *eq = strchr(argv[i], '=');
        float v;
        if (!eq) {
            fprintf(stderr, "render: %s: expected name=value\n", argv[i]);
            return 2;
        }
        *eq = 0;
        v = (float)atof(eq + 1);
#define P(name) else if (!strcmp(argv[i], #name)) p.name = v
        if (0) {}
        P(position); P(width); P(swirl); P(form); P(morph); P(speed); P(scatter);
        else if (!strcmp(argv[i], "motion")) p.motion = (uint8_t)v;
        P(size); P(pitch); P(density); P(fade_in); P(fade_out); P(curve); P(spread); P(feedback); P(mix);
        P(detune); P(reverb); P(decay); P(damp); P(dly_time); P(dly_fdbk); P(dly_tone); P(dly_mix);
        else if (!strcmp(argv[i], "quality")) p.quality = (uint8_t)v;
        else if (!strcmp(argv[i], "grains")) p.grains = (uint8_t)v;
        else if (!strcmp(argv[i], "species")) p.species = (uint8_t)v;
        else if (!strcmp(argv[i], "seed")) seed = (uint32_t)v;
        else if (!strcmp(argv[i], "tail")) tail = (uint32_t)(v * 44100.0f);
        else if (!strcmp(argv[i], "freeze_at")) freeze_at = (uint32_t)(v * 44100.0f);
        else if (!strcmp(argv[i], "flock")) flock_path = eq + 1;
        else {
            fprintf(stderr, "render: unknown parameter %s\n", argv[i]);
            return 2;
        }
#undef P
    }
    if (wav_read(argv[1], &in))
        return 1;
    if (in.rate != 44100u)
        fprintf(stderr, "render: %s is %u Hz; processed as 44100\n", argv[1], in.rate);
    frames = in.frames + tail;
    out = calloc(2u * frames + 2u * 256u, sizeof *out);
    gr_init(ring, RING_LOG2, seed);
    gr_fx_init(reverb_buf, delay_buf, DELAY_LOG2);
    if (flock_path && !(fl = fopen(flock_path, "w"))) {
        fprintf(stderr, "render: cannot write %s\n", flock_path);
        return 1;
    }
    if (fl)
        fprintf(fl, "t,bird,pos,pan,singing,depth\n");
    for (i = 0; i < frames; i += 256u) {     /* the firmware's block: 256 frames */
        uint32_t n = frames - i < 256u ? frames - i : 256u;
        static int32_t blk[512];
        const int32_t *src = 0;
        if (i < in.frames) {
            uint32_t k, m = in.frames - i < n ? in.frames - i : n;
            for (k = 0; k < 2u * n; k++)
                blk[k] = k < 2u * m ? in.lr[2u * i + k] : 0;
            src = blk;
        }
        p.freeze = i >= freeze_at;
        gr_process(&p, src, out + 2u * i, n);
        if (fl && (i / 256u) % 2u == 0u) {   /* ~every 11.6 ms */
            gr_bird_t b[GR_MAX_GRAINS];
            uint32_t k, nb = gr_flock(b, GR_MAX_GRAINS);
            for (k = 0; k < nb; k++)
                fprintf(fl, "%.4f,%u,%.4f,%.4f,%u,%.3f\n", (double)i / 44100.0, k, b[k].pos / 65535.0, b[k].pan / 32767.0,
                        b[k].singing, b[k].depth / 127.0);
        }
    }
    if (fl)
        fclose(fl);
    if (wav_write(argv[2], out, frames, 44100u))
        return 1;
    {
        gr_stats_t s;
        gr_stats(&s);
        printf("render: %u frames, buffer %.2f s, %u grains at the end\n", frames, s.seconds_x100 / 100.0, s.active);
    }
    free(out);
    free(in.lr);
    return 0;
}
