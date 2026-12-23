// SPDX-License-Identifier: GPL-2.0-or-later
//
// oled_view — Layout des 128x32-Statusdisplays.  Reines Zeichnen in einen
// Bildpuffer, ohne ESP-IDF-Abhängigkeit (Host-Test: tests/test_oled_view.c).
#ifndef RFNETHM_OLED_VIEW_H
#define RFNETHM_OLED_VIEW_H
#include "runtime_policy.h"

#define OLED_W 128
#define OLED_H 32
#define OLED_FB_SIZE (OLED_W * OLED_H / 8)   // SSD1306: 4 Pages, Bit 0 = oben

typedef struct {
    rf_led_status_t health;     // Zustand + Fehlernummer wie /api/diagnostics
    uint32_t ms;                // Laufzeit für Blinken und Seitenwechsel
    uint32_t uptime_s;
    uint32_t ccu_lost_s;        // seit wann die CCU weg ist (Fehler 3)
    int      ota_percent;
    bool     net_up, eth, wifi, ap;
    bool     radio;             // Funkmodul bereit
    bool     radio_uart;        // ... und zwar RPI-RF-MOD statt USB-Stick
    bool     ccu;
    int      duty_raw, carrier_raw;   // 0,5-%-Schritte, -1 = unbekannt
    char     ip[16], host[33], version[16], ap_ssid[33];
} oled_model_t;

void    oled_render(const oled_model_t *m, uint8_t fb[OLED_FB_SIZE]);
// Kontrast (0–255): gedimmt im Normalbetrieb, voll bei Fehlern.
uint8_t oled_contrast(const oled_model_t *m);
#endif
