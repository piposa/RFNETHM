// SPDX-License-Identifier: GPL-2.0-or-later
//
// speaker — Alarmtöne und Gong über den ES8311 des P4-NANO.  Codec und
// Verstärker laufen nur, solange ein Ton spielt.
#ifndef RFNETHM_SPEAKER_H
#define RFNETHM_SPEAKER_H
#include "esp_err.h"
#include "tone.h"

typedef enum { SPEAKER_PLAYED, SPEAKER_DISABLED, SPEAKER_QUIET, SPEAKER_BUSY, SPEAKER_NO_CODEC } speaker_result_t;

void        speaker_init(void);                 // nach oled_init() (I2C-Bus)
char       *speaker_settings_json(void);        // Aufrufer gibt mit free() frei
esp_err_t   speaker_settings_apply(const char *json);
// Gong der CCU; night = auch während der Nachtruhe.
speaker_result_t speaker_gong(tone_id_t id, unsigned repeat, bool night);
// Test aus der WebUI: ohne Rücksicht auf Schalter und Nachtruhe.
speaker_result_t speaker_test(tone_id_t id);
const char *speaker_result_name(speaker_result_t r);
#endif
