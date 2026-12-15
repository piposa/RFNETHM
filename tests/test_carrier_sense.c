// SPDX-License-Identifier: GPL-2.0-or-later
#include "carrier_sense.h"
#include <assert.h>
#include <stdio.h>
static void tx(carrier_sense_t *s,uint8_t cnt,uint8_t command)
{
    uint8_t b[32];int n=hmu_frame_encode(HMU_DST_APP,cnt,&command,1,b,sizeof(b));assert(n>0);
    // Segmented, escaped counter exercises the real streaming TX decoder.
    for(int i=0;i<n;i++)carrier_sense_tx(s,b+i,1);
}
static void rx(void *ctx,uint8_t dst,uint8_t cnt,const uint8_t *p,size_t n)
{carrier_sense_rx(ctx,dst,cnt,p,n);}
int main(void)
{
    carrier_sense_t s;carrier_sense_init(&s);assert(atomic_load(&s.raw)==-1);
    const uint8_t reply[]={4,1,19},event[]={11,5,1},zero[]={11,0,1},full[]={11,200,1};
    carrier_sense_rx(&s,HMU_DST_APP,0xfd,reply,3);assert(atomic_load(&s.raw)==-1);
    tx(&s,0xfd,10);carrier_sense_rx(&s,HMU_DST_APP,0xfd,reply,3);assert(atomic_load(&s.raw)==19);
    carrier_sense_rx(&s,HMU_DST_APP,1,event,3);assert(atomic_load(&s.raw)==5);
    // An unrelated APP acknowledgement must not overwrite Carrier Sense.
    tx(&s,2,10);tx(&s,2,8);carrier_sense_rx(&s,HMU_DST_APP,2,reply,3);assert(atomic_load(&s.raw)==5);
    carrier_sense_rx(&s,HMU_DST_HMIP,1,full,3);assert(atomic_load(&s.raw)==5);
    carrier_sense_rx(&s,HMU_DST_APP,1,zero,3);assert(atomic_load(&s.raw)==0);
    carrier_sense_rx(&s,HMU_DST_APP,1,full,3);assert(atomic_load(&s.raw)==200);
    // Duty Cycle: reply to a tracked GetDutyCycle (0x03) updates duty, not Carrier Sense.
    const uint8_t duty_reply[]={4,1,6};
    assert(atomic_load(&s.duty)==-1);
    carrier_sense_rx(&s,HMU_DST_APP,3,duty_reply,3);assert(atomic_load(&s.duty)==-1);
    tx(&s,3,3);carrier_sense_rx(&s,HMU_DST_APP,3,duty_reply,3);
    assert(atomic_load(&s.duty)==6);assert(atomic_load(&s.raw)==200);
    // Counter reuse: a later carrier query on the same counter takes over.
    tx(&s,3,3);tx(&s,3,10);carrier_sense_rx(&s,HMU_DST_APP,3,reply,3);
    assert(atomic_load(&s.raw)==19);assert(atomic_load(&s.duty)==6);
    carrier_sense_rx(&s,HMU_DST_APP,1,full,3);
    carrier_sense_reset(&s);assert(atomic_load(&s.raw)==-1);assert(atomic_load(&s.duty)==-1);
    // Corrupt RX frames never reach observation through the USB decoder.
    hmu_decoder_t decoder;hmu_decoder_init(&decoder,rx,&s);
    uint8_t wire[32];int n=hmu_frame_encode(HMU_DST_APP,1,event,3,wire,sizeof(wire));
    wire[n-1]^=1;hmu_decoder_feed(&decoder,wire,n);assert(atomic_load(&s.raw)==-1);
    n=hmu_frame_encode(HMU_DST_APP,1,event,3,wire,sizeof(wire));hmu_decoder_feed(&decoder,wire,n);
    assert(atomic_load(&s.raw)==5); // 2.5 percent, zero and 100 percent are distinct from unknown.
    puts("PASS: real events and matched query replies (carrier + duty cycle); counter reuse, CRC, reset, unknown and 0.5 percent precision");
}
