// SPDX-License-Identifier: GPL-2.0-or-later
//
// oled — optionales Statusdisplay (SSD1306, 128x32, I2C) am P4-NANO.
// Wird alle 10 s gesucht (0x3C, 0x3D); ohne Display bleibt alles wie zuvor.
#ifndef RFNETHM_OLED_H
#define RFNETHM_OLED_H
void        oled_init(void);
void        oled_ota_progress(int percent);
const char *oled_status(void);      // "none" oder "ssd1306@0x3c"
#endif
