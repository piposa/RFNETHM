// SPDX-License-Identifier: GPL-2.0-or-later
//
// oled — optionales Statusdisplay (SSD1306, 128x32, I2C) am P4-NANO.
// Wird alle 10 s gesucht (0x3C, 0x3D); ohne Display bleibt alles wie zuvor.
#ifndef RFNETHM_OLED_H
#define RFNETHM_OLED_H
#include "driver/i2c_types.h"
#include "esp_err.h"
void        oled_init(void);
void        oled_ota_progress(int percent);
const char *oled_status(void);      // "disabled", "none" oder "ssd1306@0x3c"
// Einstellungen als JSON (Aufrufer gibt mit free() frei, NULL = kein Speicher).
char       *oled_settings_json(void);
// Übernimmt die im JSON enthaltenen Felder sofort; "save":false speichert
// nicht (Schieberegler in Bewegung).  Ungültige Werte ändern nichts.
esp_err_t   oled_settings_apply(const char *json);
// I2C-Bus des Boards, auch für den Audio-Codec; NULL = nicht verfügbar.
i2c_master_bus_handle_t oled_i2c_bus(void);
#endif
