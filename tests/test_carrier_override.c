// SPDX-License-Identifier: GPL-2.0-or-later
#include "carrier_override.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t output_bytes[8192];
static size_t output_len;
static void emit(void *ctx, const uint8_t *p, size_t n)
{ (void)ctx; assert(output_len + n <= sizeof(output_bytes)); memcpy(output_bytes + output_len, p, n); output_len += n; }
static size_t frame(uint8_t *out, uint8_t dst, uint8_t cnt, const uint8_t *p, size_t n)
{ int count=hmu_frame_encode(dst,cnt,p,n,out,HMU_MAX_FRAME_ESC); assert(count>0); return (size_t)count; }
static void feed(carrier_override_t *s, const uint8_t *wire, size_t n, size_t step)
{ for(size_t off=0;off<n;off+=step) carrier_override_rx(s,wire+off,n-off<step?n-off:step,emit,NULL); }
#if RFNETHM_CARRIER_SENSE_OVERRIDE >= 0
int main(void)
{
    uint8_t wire[HMU_MAX_FRAME_ESC], expected[HMU_MAX_FRAME_ESC], query[HMU_MAX_FRAME_ESC];
    carrier_override_t s;
    const uint8_t event[]={0x0b,0xc8,2}, zero_event[]={0x0b,0,2}, announcement[]={0x0b,0,1};
    const uint8_t response[]={4,1,0xc8}, zero_response[]={4,1,0}, get_carrier[]={0x0a}, get_duty[]={3};
    for(size_t step=1;step<25;step++) {
        carrier_override_init(&s); output_len=0;
        size_t n=frame(wire,1,0xfd,event,3), e=frame(expected,1,0xfd,zero_event,3);
        feed(&s,wire,n,step); assert(output_len==e && !memcmp(output_bytes,expected,e));
        assert(atomic_load(&s.events_rewritten)==1);
        // A matched carrier query reply is replaced; its new CRC/escaping is exact.
        output_len=0;size_t q=frame(query,1,0xfc,get_carrier,1);
        for(size_t i=0;i<q;i++) carrier_override_observe_tx(&s,query+i,1);
        n=frame(wire,1,0xfc,response,3);e=frame(expected,1,0xfc,zero_response,3);
        feed(&s,wire,n,step);assert(output_len>e && !memcmp(output_bytes,expected,e));
        assert(atomic_load(&s.replies_rewritten)==1);
        // Counter reuse for a duty-cycle request MUST retain the reported duty value.
        output_len=0;q=frame(query,1,0xfc,get_duty,1);carrier_override_observe_tx(&s,query,q);
        feed(&s,wire,n,step);assert(output_len>n && !memcmp(output_bytes,wire,n));
        // The extra event reports the override, without changing the duty reply.
        e=frame(expected,1,0xee,announcement,3);
        assert(output_len==n+e && !memcmp(output_bytes+n,expected,e));
        // Invalid CRCs and non-APP packets are never changed or discarded.
        output_len=0;wire[n-1]^=1;feed(&s,wire,n,step);
        assert(output_len==n && !memcmp(output_bytes,wire,n));
        output_len=0;n=frame(wire,2,0xfd,event,3);feed(&s,wire,n,step);
        assert(output_len==n && !memcmp(output_bytes,wire,n));
        // Large unrelated frames containing escaped FD/FC bytes pass byte-for-byte.
        uint8_t data[300];for(size_t i=0;i<sizeof(data);i++) data[i]=(uint8_t)i;
        output_len=0;n=frame(wire,2,3,data,sizeof(data));feed(&s,wire,n,step);
        assert(output_len==n && !memcmp(output_bytes,wire,n));
    }
    // Back-to-back frames and a truncated candidate must preserve stream order.
    carrier_override_init(&s);output_len=0;
    size_t n=frame(wire,1,8,event,3),e=frame(expected,1,8,zero_event,3);
    carrier_override_rx(&s,wire,5,emit,NULL);feed(&s,wire,n,1);
    assert(output_len==5+e && !memcmp(output_bytes,wire,5) && !memcmp(output_bytes+5,expected,e));
    puts("PASS: carrier events/replies, duty counter reuse, fragmentation, escaping, CRCs, unrelated frames, resynchronization");
}

#else
int main(void)
{
    carrier_override_t s; carrier_override_init(&s);
    uint8_t wire[HMU_MAX_FRAME_ESC], query[HMU_MAX_FRAME_ESC];
    const uint8_t event[] = {0x0b, 0xc8, 2}, response[] = {4,1,0xc8}, command[] = {0x0a};
    const uint8_t *payloads[] = {event, response};
    for (size_t k = 0; k < 2; k++) {
        size_t q = frame(query, 1, 0xfd, command, 1);
        carrier_override_observe_tx(&s, query, q);
        size_t n = frame(wire, 1, 0xfd, payloads[k], 3);
        for (size_t step = 1; step < 25; step++) {
            output_len = 0; feed(&s, wire, n, step);
            assert(output_len == n && !memcmp(output_bytes, wire, n));
        }
    }
    assert(atomic_load(&s.events_rewritten)==0 && atomic_load(&s.replies_rewritten)==0);
    puts("PASS: compile-disabled override forwards real carrier events/replies byte-for-byte");
}
#endif
