// SPDX-License-Identifier: GPL-2.0-or-later
#include "oled_view.h"
#include <stdio.h>
#include <string.h>

// 5x7-Font, spaltenweise, Bit 0 = oben.  Nur Großbuchstaben, Ziffern und
// wenige Zeichen; Kleinbuchstaben werden groß gezeichnet, Unbekanntes leer.
static const uint8_t FONT[64][5]={
    ['0'-32]={0x3E,0x51,0x49,0x45,0x3E},
    ['1'-32]={0x00,0x42,0x7F,0x40,0x00},
    ['2'-32]={0x42,0x61,0x51,0x49,0x46},
    ['3'-32]={0x21,0x41,0x45,0x4B,0x31},
    ['4'-32]={0x18,0x14,0x12,0x7F,0x10},
    ['5'-32]={0x27,0x45,0x45,0x45,0x39},
    ['6'-32]={0x3C,0x4A,0x49,0x49,0x30},
    ['7'-32]={0x01,0x71,0x09,0x05,0x03},
    ['8'-32]={0x36,0x49,0x49,0x49,0x36},
    ['9'-32]={0x06,0x49,0x49,0x29,0x1E},
    ['A'-32]={0x7E,0x11,0x11,0x11,0x7E},
    ['B'-32]={0x7F,0x49,0x49,0x49,0x36},
    ['C'-32]={0x3E,0x41,0x41,0x41,0x22},
    ['D'-32]={0x7F,0x41,0x41,0x22,0x1C},
    ['E'-32]={0x7F,0x49,0x49,0x49,0x41},
    ['F'-32]={0x7F,0x09,0x09,0x09,0x01},
    ['G'-32]={0x3E,0x41,0x49,0x49,0x7A},
    ['H'-32]={0x7F,0x08,0x08,0x08,0x7F},
    ['I'-32]={0x00,0x41,0x7F,0x41,0x00},
    ['J'-32]={0x20,0x40,0x41,0x3F,0x01},
    ['K'-32]={0x7F,0x08,0x14,0x22,0x41},
    ['L'-32]={0x7F,0x40,0x40,0x40,0x40},
    ['M'-32]={0x7F,0x02,0x0C,0x02,0x7F},
    ['N'-32]={0x7F,0x04,0x08,0x10,0x7F},
    ['O'-32]={0x3E,0x41,0x41,0x41,0x3E},
    ['P'-32]={0x7F,0x09,0x09,0x09,0x06},
    ['Q'-32]={0x3E,0x41,0x51,0x21,0x5E},
    ['R'-32]={0x7F,0x09,0x19,0x29,0x46},
    ['S'-32]={0x46,0x49,0x49,0x49,0x31},
    ['T'-32]={0x01,0x01,0x7F,0x01,0x01},
    ['U'-32]={0x3F,0x40,0x40,0x40,0x3F},
    ['V'-32]={0x1F,0x20,0x40,0x20,0x1F},
    ['W'-32]={0x3F,0x40,0x38,0x40,0x3F},
    ['X'-32]={0x63,0x14,0x08,0x14,0x63},
    ['Y'-32]={0x07,0x08,0x70,0x08,0x07},
    ['Z'-32]={0x61,0x51,0x49,0x45,0x43},
    ['%'-32]={0x23,0x13,0x08,0x64,0x62},
    ['.'-32]={0x00,0x60,0x60,0x00,0x00},
    ['-'-32]={0x08,0x08,0x08,0x08,0x08},
    [':'-32]={0x00,0x36,0x36,0x00,0x00},
};

static void px(uint8_t *fb,int x,int y,bool on)
{
    if(x<0||x>=OLED_W||y<0||y>=OLED_H)return;
    uint8_t bit=(uint8_t)(1u<<(y&7)),*p=&fb[(y>>3)*OLED_W+x];
    if(on)*p|=bit;else *p&=(uint8_t)~bit;
}
static void fill(uint8_t *fb,int x,int y,int w,int h)
{
    for(int j=0;j<h;j++)for(int i=0;i<w;i++)px(fb,x+i,y+j,true);
}
// Spaltenbreiten der großen Schrift: der senkrechte Strich ist immer 2 px breit,
// egal in welcher Spalte er liegt.  Zusammen 7 px.
static const uint8_t *big_widths(char c)
{
    static const uint8_t outer[5]={2,1,1,1,2},middle[5]={1,2,2,2,0},tee[5]={2,1,2,1,1},
                         four[5]={1,2,1,2,1},dot[5]={1,1,3,1,1};
    switch(c){
    case '1':case 'I':return middle;
    case 'T':case 'Y':return tee;
    case '4':return four;
    case '.':case ':':return dot;
    default:return outer;
    }
}
// big: 7x14, sonst 5x7.
static void glyph(uint8_t *fb,int x,int y,char c,bool big,bool on)
{
    if(c>='a'&&c<='z')c=(char)(c-32);
    if(c<=32||c>=96)return;
    const uint8_t *g=FONT[c-32],*w=big_widths(c);
    for(int i=0;i<5;i++)for(int k=0;k<(big?w[i]:1);k++,x++)
        for(int r=0;r<7;r++)if(g[i]>>r&1){
            if(big){px(fb,x,y+2*r,on);px(fb,x,y+2*r+1,on);}
            else px(fb,x,y+r,on);
        }
}
static void text(uint8_t *fb,int x,int y,const char *s,bool big,bool on)
{
    for(;*s;s++,x+=big?8:6)glyph(fb,x,y,*s,big,on);
}
static void centered(uint8_t *fb,int shift,int y,const char *s,bool big)
{
    text(fb,(OLED_W-(int)strlen(s)*(big?8:6))/2+shift,y,s,big,true);
}
// Gefülltes Feld = verbunden, nur Schrift = fehlt.
static int tag(uint8_t *fb,int x,const char *s,bool on)
{
    int w=(int)strlen(s)*6+3;
    if(on)fill(fb,x,0,w,9);
    text(fb,x+2,1,s,false,!on);
    return x+w+5;
}
static void percent(char *out,size_t cap,int raw)
{
    if(raw<0)snprintf(out,cap,"--");
    else snprintf(out,cap,"%d.%d%%",raw/2,raw%2*5);
}
static void duration(char *out,size_t cap,uint32_t s)
{
    if(s<60)snprintf(out,cap,"%uS",(unsigned)s);
    else if(s<3600)snprintf(out,cap,"%uMIN",(unsigned)(s/60));
    else if(s<86400)snprintf(out,cap,"%uH",(unsigned)(s/3600));
    else snprintf(out,cap,"%uT",(unsigned)(s/86400));
}

void oled_render(const oled_model_t *m,uint8_t fb[OLED_FB_SIZE])
{
    memset(fb,0,OLED_FB_SIZE);
    // Einbrennschutz: Inhalt wandert alle 3 min um 1 px (0,1,2,1).
    static const uint8_t SHIFT[4]={0,1,2,1};
    const int sh=SHIFT[(m->ms/180000)&3];
    const bool blink=(m->ms/500)&1;
    const char *big="",*title=NULL;
    char low[48]="",buf[48];
    bool tags=false;

    if(m->health.state==RF_LED_OTA){
        int p=m->ota_percent<0?0:m->ota_percent>100?100:m->ota_percent;
        text(fb,sh,1,"NICHT AUSSCHALTEN",false,true);
        snprintf(buf,sizeof(buf),p>=100?"NEUSTART":"UPDATE %d%%",p);
        centered(fb,sh,10,buf,true);
        fill(fb,0,26,OLED_W,1);fill(fb,0,31,OLED_W,1);
        fill(fb,0,26,1,6);fill(fb,OLED_W-1,26,1,6);
        fill(fb,2,28,(OLED_W-4)*p/100,2);
        return;
    }
    if(m->ap && !m->net_up){                    // Einrichtung über den Captive-AP
        tags=true;big="192.168.4.1";
        snprintf(low,sizeof(low),"WLAN %.15s",m->ap_ssid);
    }else switch(m->health.state){
    case RF_LED_BOOT:
        title="RFNETHM P4-NANO";big="STARTET";
        snprintf(low,sizeof(low),"V%s",m->version);
        break;
    case RF_LED_ERROR:{
        static const char *const names[]={"FEHLER","STICK FEHLER","KEIN NETZ","CCU WEG","FUNK TIMEOUT","SYSTEM HAENGT"};
        unsigned e=m->health.error;
        big=names[e<6?e:0];
        if(e==1&&!m->stick)big="KEIN STICK";
        if(e==1)snprintf(low,sizeof(low),m->stick?"STICK NEU EINSTECKEN":"BITTE EINSTECKEN");
        else if(e==2)snprintf(low,sizeof(low),"LAN-KABEL PRUEFEN");
        else if(e==3){duration(buf,sizeof(buf),m->ccu_lost_s);snprintf(low,sizeof(low),"%s %s",m->ip,buf);}
        else snprintf(low,sizeof(low),"%s",m->ip);
        snprintf(buf,sizeof(buf),"FEHLER %u",e);
        int x=(OLED_W-(int)strlen(buf)*6)/2;
        if(blink)fill(fb,0,0,OLED_W,9);
        text(fb,x,1,buf,false,!blink);
        break;}
    case RF_LED_WIFI:tags=true;big="WARTE AUF NETZ";snprintf(low,sizeof(low),"%.21s",m->host);break;
    case RF_LED_USB: tags=true;big="KEIN STICK";snprintf(low,sizeof(low),"%s",m->ip);break;
    case RF_LED_CCU: tags=true;big="WARTE AUF CCU";snprintf(low,sizeof(low),"%s",m->ip);break;
    default:
        tags=true;
        if(m->ms%13000<10000){                  // 10 s Hauptseite, 3 s Geräteseite
            char dc[12],cs[12];percent(dc,sizeof(dc),m->duty_raw);percent(cs,sizeof(cs),m->carrier_raw);
            big=m->ip;snprintf(low,sizeof(low),"DC %s  CS %s",dc,cs);
        }else{
            unsigned d=(unsigned)(m->uptime_s/86400),h=(unsigned)(m->uptime_s/3600%24),min=(unsigned)(m->uptime_s/60%60);
            big=m->host;
            if(d)snprintf(low,sizeof(low),"V%s  %uT %uH",m->version,d,h);
            else snprintf(low,sizeof(low),"V%s  %uH %uMIN",m->version,h,min);
        }
    }
    if(title)text(fb,sh,1,title,false,true);
    if(tags){
        int x=sh;
        x=tag(fb,x,"ETH",m->eth);
        if(m->ap)x=tag(fb,x,"AP",true);
        else if(m->wifi)x=tag(fb,x,"WIFI",true);
        x=tag(fb,x,m->radio_uart?"RFMOD":"STICK",m->radio);
        tag(fb,x,"CCU",m->ccu);
        if(blink)fill(fb,122+sh,3,3,3);         // Lebenszeichen
    }
    centered(fb,sh,10,big,true);
    centered(fb,sh,25,low,false);
}

uint8_t oled_level(const oled_settings_t *s,const rf_led_status_t *health)
{
    if(!s->enabled||!s->on)return 0;
    if(s->screensaver&&health->state!=RF_LED_ERROR)return 0;
    return health->state==RF_LED_READY?s->bright_standby:s->bright_on;
}

void oled_dim_commands(uint8_t percent,uint8_t cmd[OLED_DIM_LEN])
{
    unsigned p=percent<1?1:percent>100?100:percent;
    // Kontrast allein dimmt einen SSD1306 nur mäßig; kürzere Precharge und
    // kleinere VCOMH-Spannung machen ihn deutlich dunkler.  Der Kontrast läuft
    // quadratisch, das wirkt fürs Auge gleichmäßig.
    cmd[0]=0x81;cmd[1]=(uint8_t)(p*p*255/10000);
    cmd[2]=0xD9;cmd[3]=(uint8_t)((1+p*14/100)<<4|1);
    cmd[4]=0xDB;cmd[5]=p<34?0x00:p<67?0x20:0x40;
}
