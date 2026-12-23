// SPDX-License-Identifier: GPL-2.0-or-later
// Host-Test für Tonfolgen, Alarmlogik und Nachtruhe.
//   cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
//      -I firmware/src tests/test_tone.c firmware/src/tone.c firmware/src/runtime_policy.c -lm -o /tmp/t && /tmp/t
#include "tone.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static alarm_state_t S;
static uint32_t now;
static bool allowed=true;
static uint32_t repeat;
// Lässt den Zustand secs Sekunden stehen, liefert die Anzahl der Töne und den letzten.
static int run(rf_led_state_t st,unsigned err,unsigned secs,tone_id_t *last)
{
    int n=0;*last=TONE_NONE;
    for(unsigned i=0;i<secs*2;i++,now+=500){
        alarm_input_t in={.health={st,err},.ms=now,.allowed=allowed,.repeat_ms=repeat};
        tone_id_t t=alarm_step(&S,&in);
        if(t!=TONE_NONE){n++;*last=t;}
    }
    return n;
}
int main(void)
{
    for(int i=0;i<TONE_COUNT;i++){
        assert(tone_find(tone_name((tone_id_t)i))==(tone_id_t)i);
        tone_player_t p;tone_start(&p,(tone_id_t)i);
        int16_t b[320];size_t n,total=0;int peak=0,prev=0,jump=0;
        while((n=tone_fill(&p,b,320,100)))for(size_t k=0;k<n;k++,total++){
            if(abs(b[k])>peak)peak=abs(b[k]);
            if(abs(b[k]-prev)>jump)jump=abs(b[k]-prev);
            prev=b[k];
        }
        assert(total>TONE_RATE/3&&total<TONE_RATE*3&&peak>12000&&peak<=24000);
        assert(jump<21000&&abs(prev)<400);              // steilster Sinus: 0,83 × 24000; endet leise
        int quiet=0;tone_start(&p,(tone_id_t)i);
        while((n=tone_fill(&p,b,320,10)))for(size_t k=0;k<n;k++)if(abs(b[k])>quiet)quiet=abs(b[k]);
        assert(quiet>0&&quiet<peak/50);
    }
    assert(tone_find("x")==TONE_NONE&&tone_find("")==TONE_NONE);

    assert(quiet_now(1320,420,1320)&&quiet_now(1320,420,0)&&!quiet_now(1320,420,420)&&!quiet_now(1320,420,720));
    assert(quiet_now(720,840,800)&&!quiet_now(720,840,840)&&!quiet_now(600,600,600));

    tone_id_t t;
    // Fehlender Stick: erst Wartezustand, nach 15 s Fehler 1 (Display und Ton).
    const rf_led_status_t usb={RF_LED_USB,0},rdy={RF_LED_READY,0};
    assert(rf_health_alert(usb,14999).state==RF_LED_USB&&rf_health_alert(rdy,99999).state==RF_LED_READY);
    assert(rf_health_alert(usb,15000).state==RF_LED_ERROR&&rf_health_alert(usb,15000).error==1);
    assert(!run(RF_LED_BOOT,0,5,&t)&&!run(RF_LED_USB,0,15,&t));
    // Start: still, bis Stick und CCU einmal da waren, auch bei Fehlern.
    assert(!run(RF_LED_ERROR,1,60,&t)&&!run(RF_LED_ERROR,2,90,&t)&&!run(RF_LED_CCU,0,5,&t)&&!run(RF_LED_ERROR,1,60,&t));
    assert(!run(RF_LED_CCU,0,60,&t)&&!run(RF_LED_READY,0,5,&t));       // erster Start: still
    assert(run(RF_LED_ERROR,3,600,&t)==1&&t==TONE_CCU);                // einmal melden
    assert(run(RF_LED_READY,0,5,&t)==1&&t==TONE_OK);
    assert(!run(RF_LED_ERROR,3,2,&t)&&!run(RF_LED_READY,0,5,&t));      // kurzer Aussetzer: still
    repeat=300000;assert(run(RF_LED_ERROR,2,1000,&t)==4&&t==TONE_NET); // alle 5 min
    assert(!run(RF_LED_ERROR,3,20,&t));                                // Folgefehler während Neuverbindung
    assert(run(RF_LED_READY,0,5,&t)==1&&t==TONE_OK);repeat=0;
    assert(!run(RF_LED_USB,0,15,&t)&&run(RF_LED_ERROR,1,10,&t)==1&&t==TONE_STICK); // Stick gezogen
    assert(!run(RF_LED_ERROR,1,60,&t));                                // selber Fehler, kein zweiter Ton
    assert(run(RF_LED_READY,0,5,&t)==1);
    allowed=false;assert(!run(RF_LED_ERROR,3,600,&t));                 // Nachtruhe
    allowed=true;assert(run(RF_LED_ERROR,3,60,&t)==1&&t==TONE_CCU);    // danach nachholen
    run(RF_LED_READY,0,5,&t);
    allowed=false;run(RF_LED_ERROR,3,60,&t);allowed=true;
    assert(!run(RF_LED_READY,0,5,&t));                                 // nie gemeldet: kein OK-Ton
    assert(!run(RF_LED_ERROR,4,60,&t)&&!run(RF_LED_ERROR,5,60,&t)&&!run(RF_LED_OTA,0,60,&t));
    puts("PASS: sounds, volume, quiet hours, alarm policy");
}
