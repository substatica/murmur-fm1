/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* murmur: the app's half of the contract with fm1-base (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "MURMUR"
#define APP_SPLASH_RGB RGB(150, 170, 230)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_CANVAS_PX (240u * 80u)       /* the tallest band: the murmuration's view (the pool keeps 256 KiB for the
                                          * grain buffer) */
#define APP_USB_ROUTE                    /* the USB audio (a computer's, or the audio interface's in host mode) is the
                                          * engine's input, not mixed after it */
#define APP_USB_STATS                    /* plat_usb_audio_stats: the input's packets and dropouts, in the header */
#define APP_SPLASH                       /* app_splash: the boot screen, the intro murmuration's first frame */
#define FM1B_ERASE_SLICED 1              /* a store save's sector erase in ~1 ms windows, the sound on between them (not
                                          * one 8-17 ms window with the sound silenced: the LAST autosave crackled) */
void app_splash(void);

/* the store: the settings and the panel calibration (the platform's), and their flash offsets */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_PRESETS, OBJ_NOBJ };   /* (OBJ_PRESETS: the user presets) */
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u}

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
