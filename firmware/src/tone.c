// SPDX-License-Identifier: GPL-2.0-or-later
#include "tone.h"
#include <math.h>
#include <string.h>

typedef struct { uint16_t hz, ms; } note_t;     // hz 0 = Pause
typedef struct { const char *name; bool bell; uint8_t count; note_t n[12]; } sound_t;

// 600–2000 Hz: tiefer gibt ein kleiner Lautsprecher kaum etwas wieder.
static const sound_t SOUND[TONE_COUNT]={
    [TONE_STICK]   ={"stick",false,5,{{880,120},{0,80},{880,120},{0,80},{880,120}}},
    [TONE_NET]     ={"netz",false,3,{{1175,180},{0,60},{784,350}}},
    [TONE_CCU]     ={"ccu",false,5,{{1319,160},{0,50},{1047,160},{0,50},{784,350}}},
    [TONE_OK]      ={"ok",false,3,{{784,110},{1047,110},{1568,220}}},
    [TONE_DINGDONG]={"dingdong",true,2,{{1319,550},{1047,1100}}},
    [TONE_GONG]    ={"gong",true,3,{{1568,500},{1319,500},{1047,1200}}},
    [TONE_NOTICE]  ={"hinweis",true,2,{{1047,250},{1568,600}}},
    [TONE_ALARM]   ={"alarm",false,12,{{1760,180},{1319,180},{1760,180},{1319,180},{1760,180},{1319,180},
                                       {1760,180},{1319,180},{1760,180},{1319,180},{1760,180},{1319,180}}},
};

const char *tone_name(tone_id_t t){return t>=0&&t<TONE_COUNT?SOUND[t].name:"";}
tone_id_t tone_find(const char *name)
{
    for(int i=0;i<TONE_COUNT;i++)if(!strcmp(name,SOUND[i].name))return (tone_id_t)i;
    return TONE_NONE;
}
void tone_start(tone_player_t *p,tone_id_t id){memset(p,0,sizeof(*p));p->id=id;}

size_t tone_fill(tone_player_t *p,int16_t *buf,size_t n,uint8_t volume)
{
    if(p->id<0||p->id>=TONE_COUNT)return 0;
    const sound_t *s=&SOUND[p->id];
    const float v=(volume>100?100:volume)/100.0f;
    const float amp=v*v*24000.0f;               // quadratisch: gleichmäßig fürs Ohr
    const uint32_t edge=TONE_RATE*6/1000;       // 6 ms Rampe gegen Knackser
    size_t i=0;
    while(i<n&&p->note<s->count){
        const note_t *t=&s->n[p->note];
        const uint32_t len=(uint32_t)t->ms*TONE_RATE/1000;
        float y=0;
        if(t->hz){
            float env=p->pos<edge?(float)p->pos/edge:1.0f;
            if(len-p->pos<edge)env*=(float)(len-p->pos)/edge;
            if(s->bell)env*=expf(-3.5f*(float)p->pos/(float)len);
            y=env*(0.8f*sinf(p->phase)+0.2f*sinf(2*p->phase));
            p->phase+=6.2831853f*t->hz/TONE_RATE;
            if(p->phase>6.2831853f)p->phase-=6.2831853f;
        }
        buf[i++]=(int16_t)(amp*y);
        if(++p->pos>=len){p->pos=0;p->phase=0;p->note++;}
    }
    return i;
}

bool quiet_now(unsigned from,unsigned to,unsigned now)
{
    return from<=to?now>=from&&now<to:now>=from||now<to;
}

tone_id_t alarm_step(alarm_state_t *s,const alarm_input_t *in)
{
    static const tone_id_t TONE[]={TONE_NONE,TONE_STICK,TONE_NET,TONE_CCU};
    const rf_led_status_t h=in->health;
    if(h.state==RF_LED_BOOT||h.state==RF_LED_OTA)return TONE_NONE;
    if(h.state==RF_LED_READY||h.state==RF_LED_CCU)s->radio_seen=true;

    unsigned code=0;
    uint32_t hold=3000;
    if(h.state==RF_LED_ERROR&&h.error<=3)code=h.error;
    // Ein abgezogener Stick ist für die LED kein Fehler, hier schon.
    else if(h.state==RF_LED_USB&&s->radio_seen){code=1;hold=10000;}
    // Folgefehler abwarten: nach "Netz weg" braucht die CCU etwas zum Verbinden.
    if(s->active&&code!=s->active)hold=30000;

    if(code!=s->candidate){s->candidate=code;s->candidate_ms=in->ms;}
    if(h.state==RF_LED_READY){
        bool tell=s->active&&s->audible&&in->allowed;
        s->active=0;s->audible=false;
        return tell?TONE_OK:TONE_NONE;
    }
    if(code&&code!=s->active&&in->ms-s->candidate_ms>=hold){s->active=code;s->audible=false;}
    if(!code||code!=s->active||!in->allowed)return TONE_NONE;
    // In der Nachtruhe begonnene Fehler werden danach gemeldet, wenn sie noch bestehen.
    if(s->audible&&(!in->repeat_ms||in->ms-s->played_ms<in->repeat_ms))return TONE_NONE;
    s->audible=true;s->played_ms=in->ms;
    return TONE[code];
}
