// SPDX-License-Identifier: GPL-2.0-or-later
#include "carrier_sense.h"
// APP-Kommandos des Hosts: 0x0a GetCarrierSense, 0x03 GetDutyCycle.  Die
// Antwort 04 01 <wert> trägt nur den Zähler; welcher Wert gemeint ist,
// ergibt sich aus der zuletzt mit diesem Zähler gesendeten Anfrage.
enum { Q_NONE = 0, Q_CARRIER = 1, Q_DUTY = 2 };
static void tx_frame(void *ctx,uint8_t dst,uint8_t cnt,const uint8_t *p,size_t n)
{
    carrier_sense_t *s=ctx;
    if(dst!=HMU_DST_APP)return;
    unsigned char q=Q_NONE;
    if(n==1 && p[0]==0x0a)q=Q_CARRIER;
    else if(n==1 && p[0]==0x03)q=Q_DUTY;
    atomic_store(&s->query[cnt],q);
}
void carrier_sense_reset(carrier_sense_t *s)
{
    for(unsigned i=0;i<256;i++)atomic_store(&s->query[i],Q_NONE);
    atomic_store(&s->raw,-1);
    atomic_store(&s->duty,-1);
    hmu_decoder_init(&s->tx,tx_frame,s);
}
void carrier_sense_init(carrier_sense_t *s)
{
    for(unsigned i=0;i<256;i++)atomic_init(&s->query[i],Q_NONE);
    atomic_init(&s->raw,-1);
    atomic_init(&s->duty,-1);
    hmu_decoder_init(&s->tx,tx_frame,s);
}
void carrier_sense_tx(carrier_sense_t *s,const uint8_t *p,size_t n)
{hmu_decoder_feed(&s->tx,p,n);}
void carrier_sense_rx(carrier_sense_t *s,uint8_t dst,uint8_t cnt,const uint8_t *p,size_t n)
{
    if(dst!=HMU_DST_APP || !n)return;
    if(p[0]==0x0b && n==3)atomic_store(&s->raw,p[1]);
    else if(p[0]==0x04){
        unsigned char q=atomic_exchange(&s->query[cnt],Q_NONE);
        if(n==3 && p[1]==0x01){
            if(q==Q_CARRIER)atomic_store(&s->raw,p[2]);
            else if(q==Q_DUTY)atomic_store(&s->duty,p[2]);
        }
    }
}
