// SPDX-License-Identifier: GPL-2.0-or-later
//
// tone — Tonfolgen, Alarmlogik und Nachtruhe für den Lautsprecher.  Ohne
// ESP-IDF-Abhängigkeit (Host-Test: tests/test_tone.c).
#ifndef RFNETHM_TONE_H
#define RFNETHM_TONE_H
#include <stddef.h>
#include "runtime_policy.h"

#define TONE_RATE 16000

typedef enum {
    TONE_NONE = -1,
    TONE_STICK, TONE_NET, TONE_CCU, TONE_OK,               // Alarmtöne
    TONE_DINGDONG, TONE_GONG, TONE_NOTICE, TONE_ALARM,     // Gong für die CCU
    TONE_COUNT
} tone_id_t;
static inline bool tone_is_gong(tone_id_t t) { return t >= TONE_DINGDONG; }

const char *tone_name(tone_id_t t);
tone_id_t   tone_find(const char *name);        // TONE_NONE = unbekannt

typedef struct { tone_id_t id; unsigned note; uint32_t pos; float phase; } tone_player_t;
void   tone_start(tone_player_t *p, tone_id_t id);
// Füllt buf (mono, 16 Bit, TONE_RATE); 0 = Tonfolge zu Ende.
size_t tone_fill(tone_player_t *p, int16_t *buf, size_t n, uint8_t volume_percent);

// Minuten seit Mitternacht; Zeitraum darf über Mitternacht gehen, von == bis
// heißt keine Nachtruhe.
bool quiet_now(unsigned from, unsigned to, unsigned now);

// Entscheidet, wann ein Alarmton fällig ist.  Anfangs mit Nullen füllen.
typedef struct {
    unsigned active, candidate;     // Fehler 1 Stick, 2 Netz, 3 CCU; 0 = keiner
    uint32_t candidate_ms, played_ms;
    bool     armed;                 // Stick und CCU waren seit dem Start einmal da
    bool     audible;
} alarm_state_t;
typedef struct {
    rf_led_status_t health;
    uint32_t ms;
    bool     allowed;               // Töne an und keine Nachtruhe
    uint32_t repeat_ms;             // 0 = nur einmal melden
} alarm_input_t;
tone_id_t alarm_step(alarm_state_t *s, const alarm_input_t *in);
#endif
