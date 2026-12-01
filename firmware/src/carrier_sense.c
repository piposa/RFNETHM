// SPDX-License-Identifier: GPL-2.0-or-later
#include "carrier_sense.h"
static void tx_frame(void *ctx,uint8_t dst,uint8_t cnt,const uint8_t *p,size_t n)
{
    carrier_sense_t *s=ctx;
    if(dst==HMU_DST_APP)atomic_store(&s->query[cnt],n==1 && p[0]==0x0a);
}
void carrier_sense_reset(carrier_sense_t *s)
{
    for(unsigned i=0;i<256;i++)atomic_store(&s->query[i],false);
    atomic_store(&s->raw,-1);
    hmu_decoder_init(&s->tx,tx_frame,s);
}
void carrier_sense_init(carrier_sense_t *s)
{
    for(unsigned i=0;i<256;i++)atomic_init(&s->query[i],false);
    atomic_init(&s->raw,-1);
    hmu_decoder_init(&s->tx,tx_frame,s);
}
void carrier_sense_tx(carrier_sense_t *s,const uint8_t *p,size_t n)
{hmu_decoder_feed(&s->tx,p,n);}
void carrier_sense_rx(carrier_sense_t *s,uint8_t dst,uint8_t cnt,const uint8_t *p,size_t n)
{
    if(dst!=HMU_DST_APP || !n)return;
    if(p[0]==0x0b && n==3)atomic_store(&s->raw,p[1]);
    else if(p[0]==0x04){
        bool query=atomic_exchange(&s->query[cnt],false);
        if(query && n==3 && p[1]==0x01)atomic_store(&s->raw,p[2]);
    }
}
