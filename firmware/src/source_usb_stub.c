// SPDX-License-Identifier: GPL-2.0-or-later
// The P4 Ethernet firmware variant only exposes the RPI-RF-MOD UART source.

#include "source_usb.h"
#include <string.h>
#include <stdio.h>

source_t *source_usb_init(void)
{
    return NULL;
}

void source_usb_get_stats(source_usb_stats_t *out)
{
    if (out) { memset(out, 0, sizeof(*out)); out->carrier_sense_raw=-1; out->duty_cycle_raw=-1; }
}

void source_usb_get_init_diagnostics(char *out, size_t capacity)
{
    if (capacity) { out[0] = 0; snprintf(out, capacity, "[]"); }
}

esp_err_t source_usb_set_control_lines(bool dtr, bool rts)
{
    (void)dtr; (void)rts;
    return ESP_ERR_NOT_SUPPORTED;
}
