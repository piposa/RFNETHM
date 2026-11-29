// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RFNETHM_CARRIER_OVERRIDE_H
#define RFNETHM_CARRIER_OVERRIDE_H
#include "hmu_frame.h"
#include <stdatomic.h>
#ifndef RFNETHM_CARRIER_SENSE_OVERRIDE
#define RFNETHM_CARRIER_SENSE_OVERRIDE (-1)
#endif
#if RFNETHM_CARRIER_SENSE_OVERRIDE < -1 || RFNETHM_CARRIER_SENSE_OVERRIDE > 100
#error "Carrier override must be -1 (disabled) or a percentage from 0 to 100"
#endif

typedef struct {
    hmu_decoder_t tx_decoder;
    atomic_uchar carrier_query[256];
    atomic_uint events_rewritten;
    atomic_uint replies_rewritten;
    uint8_t wire[32];
    uint8_t decoded[10];
    size_t wire_len, decoded_len;
    bool collecting, escape;
} carrier_override_t;

typedef void (*carrier_emit_fn)(void *, const uint8_t *, size_t);
void carrier_override_init(carrier_override_t *s);
void carrier_override_observe_tx(carrier_override_t *s, const uint8_t *data, size_t len);
void carrier_override_rx(carrier_override_t *s, const uint8_t *data, size_t len,
                         carrier_emit_fn emit, void *ctx);
#endif
