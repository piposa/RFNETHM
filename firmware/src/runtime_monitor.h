// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RFNETHM_RUNTIME_MONITOR_H
#define RFNETHM_RUNTIME_MONITOR_H
#include <stdbool.h>
#include <stdint.h>
#include "nvs.h"
#include "cJSON.h"
#include "runtime_policy.h"
void runtime_monitor_init(uint32_t boot, nvs_handle_t nvs);
void runtime_monitor_watch(runtime_task_t task);
void runtime_monitor_progress(runtime_task_t task);
void runtime_monitor_start_network_probes(void);
unsigned runtime_monitor_tick(bool ota); // 0 healthy; otherwise task ID + 1; 8=USB TX stuck
void runtime_monitor_rx_queue(unsigned depth, unsigned dropped_bytes);
void runtime_monitor_keepalive_skip(void);
void runtime_monitor_wifi_rssi(int rssi);
void runtime_monitor_wifi_state_reconciled(void);
void runtime_monitor_usb_tx_begin(void);
void runtime_monitor_usb_tx_end(int result);
bool runtime_monitor_take_fault(void);
esp_err_t runtime_monitor_save(nvs_handle_t nvs);
cJSON *runtime_monitor_json(void);
#endif
