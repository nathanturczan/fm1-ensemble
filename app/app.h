/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* Ensemble follower for the FM-1: the app's half of the contract with fm1-base (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "ENSEMBLE"
#define APP_SPLASH_RGB RGB(90, 170, 255)
#define APP_SPLASH                       /* the boot screen is the app's: the Scale Navigator mark (app.c app_splash) */
void app_splash(void);
#define APP_PALETTE 4u                   /* greys and white; the colour is the pitch classes' (app.c PC_COLOR) */
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_TOUCH                        /* velocity and pressure from the keys (lib/touch.h) */
#define APP_BLE_AT_BOOT (!ens_ble_off()) /* Bluetooth at power-on: as the player left it (REC held) */
int ens_ble_off(void);

/* OBJ_BANK_A, _B: the one bank of 32 voices an earlier build kept, in halves (moved into the sounds at a start).
 * OBJ_SND0 .. +7: the 128 sounds, sixteen to an object (app.c slot_t) */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_BLE, OBJ_BANK_A, OBJ_BANK_B, OBJ_SND0, OBJ_SND_LAST = OBJ_SND0 + 7, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u, 0xD8000u, 0xDA000u, \
                       0xC8000u, 0xCA000u, 0xCC000u, 0xCE000u, 0xD0000u, 0xD2000u, 0xD4000u, 0xD6000u}
#define APP_SYSEX_BYTE                   /* a DX7's voices from the computer (app.c sysex_take) */
void app_sysex_byte(uint8_t b);

#if FM1B_WIFI_OWN                        /* the measuring build (./build.sh --wifi, issue #53): the networks it joins
                                          * are kept in RAM only, gone at power-off (app.c app_wifi_store) */
#define APP_WIFI_STORE
uint8_t *app_wifi_store(void);
void app_wifi_store_dirty(void);
#endif

#define APP_OVERLOAD                     /* a block of audio took over 90 % of its time: a voice is given up (app.c) */
void app_overload(void);

void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

/* the host simulator's checks: see app_expect in app.c */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
