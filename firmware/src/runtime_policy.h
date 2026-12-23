// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RFNETHM_RUNTIME_POLICY_H
#define RFNETHM_RUNTIME_POLICY_H
#include <stdbool.h>
#include <stdint.h>

typedef enum { RT_SUPERVISOR, RT_USB_HOST, RT_USB_RX, RT_WIFI, RT_HB_KEEPALIVE, RT_EVENT_LOOP, RT_TCPIP, RT_TASK_COUNT } runtime_task_t;
unsigned rf_runtime_stalled(const bool expected[RT_TASK_COUNT], const uint32_t ages[RT_TASK_COUNT], bool tx_active, uint32_t tx_age_ms, bool suspended);
typedef enum { RF_NET_IDLE, RF_NET_CONNECT, RF_NET_ABORT_CONNECT, RF_NET_START_AP } rf_net_action_t;
typedef struct {
    bool started, credentials, external_control, connected, connecting, ap_active;
    unsigned attempts;
    uint32_t offline_ms, attempt_ms;
} rf_net_input_t;
rf_net_action_t rf_net_decide(const rf_net_input_t *s);

typedef enum { RF_LED_BOOT, RF_LED_WIFI, RF_LED_USB, RF_LED_CCU, RF_LED_READY, RF_LED_OTA, RF_LED_ERROR } rf_led_state_t;
typedef struct {
    bool running, ota, wifi, radio_ready, usb_failed, usb_probing, hb, hb_seen, supervisor_seen;
    unsigned radio_timeouts;
    uint32_t boot_ms, phase_ms, offline_ms, usb_stage_ms, hb_age_ms, supervisor_age_ms, radio_timeout_age_ms;
} rf_health_input_t;
typedef struct { rf_led_state_t state; unsigned error; } rf_led_status_t;
rf_led_status_t rf_health_decide(const rf_health_input_t *s);
// For display and alarm tones: a radio interface still missing after 15 s is
// error 1.  The board LED keeps its own "waiting for radio" colour.
rf_led_status_t rf_health_alert(rf_led_status_t status, uint32_t state_ms);
void rf_led_pixel(rf_led_status_t status, uint32_t ms, uint8_t rgb[3]);
const char *rf_led_name(rf_led_state_t state);
#endif
