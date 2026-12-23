// SPDX-License-Identifier: GPL-2.0-or-later
// Host-Test des Displaylayouts.  Mit Argument schreibt er alle Anzeigen
// untereinander als PBM-Bild zur Sichtprüfung.
//   cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
//      -I firmware/src tests/test_oled_view.c firmware/src/oled_view.c -o /tmp/t && /tmp/t
#include "oled_view.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static bool at(const uint8_t *fb,int x,int y){return fb[(y>>3)*OLED_W+x]>>(y&7)&1;}
static int lit(const uint8_t *fb,int x0,int y0,int x1,int y1)
{int n=0;for(int y=y0;y<y1;y++)for(int x=x0;x<x1;x++)n+=at(fb,x,y);return n;}
#define N 16
int main(int argc,char **argv)
{
    static uint8_t fb[N][OLED_FB_SIZE];
    oled_model_t ok={.health={RF_LED_READY,0},.ms=500,.uptime_s=273600,.net_up=true,.eth=true,.radio=true,.ccu=true,
        .duty_raw=24,.carrier_raw=4,.ip="192.168.99.164",.host="rfnethm-B65E",.version="0.19.30",.ap_ssid="RFNetHM B65E"},m;
    int n=0;
    oled_render(&ok,fb[n++]);
    m=ok;m.ms=10500;oled_render(&m,fb[n++]);
    assert(memcmp(fb[0],fb[1],OLED_FB_SIZE));                  // zweite Seite
    m=ok;m.ms=13500;oled_render(&m,fb[n]);assert(!memcmp(fb[0],fb[n],OLED_FB_SIZE)); // und zurück
    m=ok;m.health.state=RF_LED_CCU;m.ccu=false;oled_render(&m,fb[n++]);
    // Feld "ETH" gefüllt; bei "CCU" fehlt der gefüllte Rand.
    assert(at(fb[0],0,0)&&at(fb[0],64,0)&&!at(fb[2],64,0));
    m=ok;m.health.state=RF_LED_USB;m.radio=m.ccu=false;oled_render(&m,fb[n++]);
    m=ok;m.health.state=RF_LED_WIFI;m.net_up=m.eth=false;oled_render(&m,fb[n++]);
    for(unsigned e=1;e<=5;e++){
        m=ok;m.health=(rf_led_status_t){RF_LED_ERROR,e};m.ccu_lost_s=125;oled_render(&m,fb[n]);
        assert(at(fb[n],0,0)&&at(fb[n],127,8));n++;
        assert(oled_contrast(&m)==255);
    }
    uint8_t b[OLED_FB_SIZE];m.ms=0;oled_render(&m,b);assert(!at(b,0,0)); // Balken blinkt
    m=ok;m.ap=true;m.net_up=m.eth=m.ccu=false;m.health=(rf_led_status_t){RF_LED_ERROR,2};oled_render(&m,fb[n++]);
    m=ok;m.health.state=RF_LED_BOOT;oled_render(&m,fb[n++]);
    m=ok;m.health.state=RF_LED_OTA;m.ota_percent=62;oled_render(&m,fb[n++]);
    assert(lit(fb[n-1],2,28,126,30)==2*(124*62/100));
    // Große Schrift: der Strich jeder "1" und "4" ist 2 px breit (Zeile durch den Strich).
    m=ok;strcpy(m.ip,"1");oled_render(&m,b);assert(lit(b,0,16,128,17)==2);
    m=ok;strcpy(m.ip,"4");oled_render(&m,b);assert(lit(b,0,22,128,23)==2);
    // Breitester Normalfall: längste IP, alle Felder, maximale Verschiebung.
    m=ok;m.wifi=true;m.duty_raw=m.carrier_raw=200;strcpy(m.ip,"255.255.255.255");
    m.ms=364500;oled_render(&m,fb[n++]);
    assert(m.ms%13000<10000 && lit(fb[n-1],127,0,128,32)==0);
    m=ok;m.duty_raw=m.carrier_raw=-1;m.radio_uart=true;oled_render(&m,fb[n++]);
    assert(oled_contrast(&ok)<128);
    // Überlange und leere Texte dürfen nicht über den Puffer schreiben (ASan).
    m=ok;m.ms=10500;memset(m.host,'W',32);oled_render(&m,b);m.host[0]=0;oled_render(&m,b);
    if(argc>1){
        FILE *f=fopen(argv[1],"w");assert(f);fprintf(f,"P1\n%d %d\n",OLED_W+4,n*36);
        for(int i=0;i<n;i++)for(int y=-2;y<34;y++){
            for(int x=-2;x<130;x++)fputs(x<0||x>127||y<0||y>31?"0 ":at(fb[i],x,y)?"1 ":"0 ",f);
            fputc('\n',f);
        }
        fclose(f);
    }
    puts("PASS: status, page change, waiting, errors, AP, boot, OTA, widest layout");
}
