// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RFNETHM_CARRIER_SENSE_H
#define RFNETHM_CARRIER_SENSE_H
#include "hmu_frame.h"
#include <stdatomic.h>
typedef struct {
    hmu_decoder_t tx;
    atomic_uchar query[256]; // per APP counter: 0 none, 1 GetCarrierSense (0x0a), 2 GetDutyCycle (0x03)
    atomic_int raw;  // Carrier Sense; -1 until a real stick measurement is received
    atomic_int duty; // Duty Cycle (reply to 0x03); -1 until received; raw units 0.5 percent
} carrier_sense_t;
void carrier_sense_init(carrier_sense_t *s);
// TX/reset calls are serialized by the USB TX mutex; RX only uses atomics.
void carrier_sense_reset(carrier_sense_t *s);
void carrier_sense_tx(carrier_sense_t *s, const uint8_t *data, size_t len);
// Called only for CRC-validated frames from the stick, before any override.
void carrier_sense_rx(carrier_sense_t *s, uint8_t dst, uint8_t cnt,
                      const uint8_t *payload, size_t len);
#endif
