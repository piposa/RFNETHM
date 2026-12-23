// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RFNETHM_DIAGNOSTICS_H
#define RFNETHM_DIAGNOSTICS_H
#include <stdbool.h>
#include <stdint.h>
#include "runtime_policy.h"
typedef enum { DIAG_BOOT, DIAG_NETWORK, DIAG_SERVICES, DIAG_RADIO, DIAG_RUNNING } diag_phase_t;
typedef enum { DIAG_USB_MISSING, DIAG_USB_STARTING, DIAG_USB_PROBING, DIAG_USB_READY, DIAG_USB_FAILED } diag_usb_t;
void diagnostics_init(void);
void diagnostics_phase(diag_phase_t phase);
void diagnostics_fault(unsigned code, int detail);
void diagnostics_wifi(bool up, int reason);
void diagnostics_usb(diag_usb_t state);
void diagnostics_usb_daemon_progress(void);
void diagnostics_runtime_progress(bool network_ready, bool radio_ready, bool ccu_started);
void diagnostics_radio_reply(uint8_t status);
void diagnostics_ota(bool active);
// Snapshot for display and alarm tones: health state (see rf_health_alert) and time since the last CCU contact.
void diagnostics_health(rf_led_status_t *status, uint32_t *ccu_age_ms);
char *diagnostics_json(void); // caller frees result; no credentials or radio payloads
#endif
