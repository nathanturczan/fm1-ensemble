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

enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_BLE, OBJ_BANK_A, OBJ_BANK_B, OBJ_NOBJ };   /* the bank: a DX7's 32 voices in halves */
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u, 0xD8000u, 0xDA000u}
#define APP_SYSEX_BYTE                   /* a DX7's voices from the computer (app.c sysex_take) */
void app_sysex_byte(uint8_t b);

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
