// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RFNETHM_DIAG_JOURNAL_H
#define RFNETHM_DIAG_JOURNAL_H
#include <stdbool.h>
#include <stdint.h>
#define RF_DIAG_HISTORY 4
#define RF_DIAG_MAGIC 0x52464432u
typedef struct { uint32_t boot, reset, phase, error, uptime_s; int32_t detail, wifi_reason; } rf_diag_record_t;
typedef struct { uint32_t magic, version; rf_diag_record_t current, history[RF_DIAG_HISTORY]; } rf_diag_disk_t;
void rf_diag_journal_boot(rf_diag_disk_t *disk, bool valid_read, uint32_t reset_reason);
#endif
