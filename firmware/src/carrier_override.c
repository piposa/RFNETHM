// SPDX-License-Identifier: GPL-2.0-or-later
#include "carrier_override.h"
#include <string.h>

#if RFNETHM_CARRIER_SENSE_OVERRIDE >= 0
static void tx_frame(void *ctx, uint8_t dst, uint8_t cnt,
                     const uint8_t *payload, size_t len)
{
    carrier_override_t *s = ctx;
    // Counter reuse for any other APP command cancels an older query match.
    if (dst == HMU_DST_APP)
        atomic_store(&s->carrier_query[cnt], len == 1 && payload[0] == 0x0a);
}

#endif

void carrier_override_init(carrier_override_t *s)
{
    memset(s, 0, sizeof(*s));
    for (unsigned i = 0; i < 256; i++) atomic_init(&s->carrier_query[i], 0);
    atomic_init(&s->events_rewritten, 0);
    atomic_init(&s->replies_rewritten, 0);
#if RFNETHM_CARRIER_SENSE_OVERRIDE >= 0
    hmu_decoder_init(&s->tx_decoder, tx_frame, s);
#endif
}

void carrier_override_observe_tx(carrier_override_t *s, const uint8_t *data, size_t len)
{
#if RFNETHM_CARRIER_SENSE_OVERRIDE >= 0
    hmu_decoder_feed(&s->tx_decoder, data, len);
#else
    (void)s; (void)data; (void)len;
#endif
}

#if RFNETHM_CARRIER_SENSE_OVERRIDE >= 0
typedef struct {
    carrier_emit_fn emit;
    void *ctx;
    uint8_t bytes[256];
    size_t used;
} output_t;

static void output(output_t *o, const uint8_t *p, size_t n)
{
    while (n) {
        size_t take = sizeof(o->bytes) - o->used;
        if (take > n) take = n;
        memcpy(o->bytes + o->used, p, take);
        o->used += take; p += take; n -= take;
        if (o->used == sizeof(o->bytes)) {
            o->emit(o->ctx, o->bytes, o->used);
            o->used = 0;
        }
    }
}

static void flush_candidate(carrier_override_t *s, output_t *o)
{
    output(o, s->wire, s->wire_len);
    s->wire_len = s->decoded_len = 0;
    s->collecting = s->escape = false;
}

#endif

void carrier_override_rx(carrier_override_t *s, const uint8_t *data, size_t len,
                         carrier_emit_fn emit, void *ctx)
{
#if RFNETHM_CARRIER_SENSE_OVERRIDE < 0
    (void)s;
    emit(ctx, data, len);
#else
    output_t o = { .emit = emit, .ctx = ctx };
    for (size_t i = 0; i < len; i++) {
        uint8_t b = data[i];
        if (b == HMU_MAGIC) {
            // Preserve truncated/invalid original bytes rather than dropping them.
            if (s->collecting) flush_candidate(s, &o);
            s->collecting = true;
            s->wire[0] = s->decoded[0] = b;
            s->wire_len = s->decoded_len = 1;
            s->escape = false;
            continue;
        }
        if (!s->collecting) { output(&o, &b, 1); continue; }
        if (s->wire_len == sizeof(s->wire)) {
            flush_candidate(s, &o); output(&o, &b, 1); continue;
        }
        s->wire[s->wire_len++] = b;
        if (s->escape) { b ^= HMU_ESCAPE_MASK; s->escape = false; }
        else if (b == HMU_ESCAPE) { s->escape = true; continue; }
        s->decoded[s->decoded_len++] = b;
        uint8_t *d = s->decoded;
        size_t n = s->decoded_len;
        // Only the fixed-size carrier event/response can be rewritten.
        // All other lengths and subsystems pass through in their original encoding.
        if ((n == 3 && (d[1] != 0 || d[2] != 5)) ||
            (n == 4 && d[3] != HMU_DST_APP) ||
            (n == 6 && d[5] != 0x0b && d[5] != 0x04) ||
            (n == 7 && d[5] == 0x04 && d[6] != 0x01)) {
            flush_candidate(s, &o); continue;
        }
        if (n != sizeof(s->decoded)) continue;
        uint16_t got = (uint16_t)d[8] << 8 | d[9];
        bool changed = false;
        bool valid = hmu_crc16(d, 8) == got;
        bool announce = valid && d[5] == 0x04 && d[6] == 0x01;
        if (valid) {
            if (d[5] == 0x0b) {
                d[6] = (uint8_t)(RFNETHM_CARRIER_SENSE_OVERRIDE * 2);
                atomic_fetch_add(&s->events_rewritten, 1);
                changed = true;
            } else if (atomic_load(&s->carrier_query[d[4]])) {
                d[7] = (uint8_t)(RFNETHM_CARRIER_SENSE_OVERRIDE * 2);
                atomic_fetch_add(&s->replies_rewritten, 1);
                changed = true;
            }
        }
        if (changed) {
            uint8_t encoded[32];
            int count = hmu_frame_encode(d[3], d[4], d + 5, 3, encoded, sizeof(encoded));
            if (count > 0) output(&o, encoded, (size_t)count);
            else output(&o, s->wire, s->wire_len);
            s->collecting = s->escape = false;
            s->wire_len = s->decoded_len = 0;
        } else flush_candidate(s, &o);
        if (announce) {
            // Seed/refresh the CCU cache after a complete APP acknowledgement.
            // Inserting only at a frame boundary cannot split another message.
            const uint8_t payload[] = {0x0b, (uint8_t)(RFNETHM_CARRIER_SENSE_OVERRIDE * 2), 0x01};
            uint8_t encoded[32];
            int count = hmu_frame_encode(HMU_DST_APP, 0xee, payload, sizeof(payload), encoded, sizeof(encoded));
            if (count > 0) output(&o, encoded, (size_t)count);
        }
    }
    if (o.used) o.emit(o.ctx, o.bytes, o.used);
#endif
}
