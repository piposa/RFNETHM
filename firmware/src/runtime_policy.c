// SPDX-License-Identifier: GPL-2.0-or-later
#include "runtime_policy.h"
rf_net_action_t rf_net_decide(const rf_net_input_t *s)
{
    if (!s->started || s->external_control || s->connected) return RF_NET_IDLE;
    if (s->connecting) return s->attempt_ms >= 20000 ? RF_NET_ABORT_CONNECT : RF_NET_IDLE;
    if (!s->ap_active && ((!s->credentials && s->offline_ms >= 130000) ||
        (s->credentials && (s->offline_ms >= 60000 || s->attempts >= 8)))) return RF_NET_START_AP;
    if (s->credentials && (s->attempts == 0 || s->attempt_ms >= 5000)) return RF_NET_CONNECT;
    return RF_NET_IDLE;
}
rf_led_status_t rf_health_decide(const rf_health_input_t *s)
{
    if (s->ota) return (rf_led_status_t){RF_LED_OTA,0};
    if ((!s->running && s->phase_ms >= 15000) ||
        (s->running && (!s->supervisor_seen ? s->boot_ms >= 5000 : s->supervisor_age_ms >= 3000)))
        return (rf_led_status_t){RF_LED_ERROR,5};
    if (!s->running) return (rf_led_status_t){RF_LED_BOOT,0};
    if (!s->wifi) return (rf_led_status_t){s->offline_ms >= 60000 ? RF_LED_ERROR : RF_LED_WIFI, s->offline_ms >= 60000 ? 2 : 0};
    if (!s->radio_ready) {
        if (s->usb_failed || (s->usb_probing && s->usb_stage_ms >= 15000)) return (rf_led_status_t){RF_LED_ERROR,1};
        return (rf_led_status_t){RF_LED_USB,0};
    }
    if (!s->hb) return (rf_led_status_t){s->hb_seen && s->hb_age_ms >= 10000 ? RF_LED_ERROR : RF_LED_CCU,
                                       s->hb_seen && s->hb_age_ms >= 10000 ? 3 : 0};
    if (s->radio_timeouts >= 3 && s->radio_timeout_age_ms <= 60000) return (rf_led_status_t){RF_LED_ERROR,4};
    return (rf_led_status_t){RF_LED_READY,0};
}
rf_led_status_t rf_health_alert(rf_led_status_t s, uint32_t state_ms)
{
    return s.state==RF_LED_USB && state_ms>=15000 ? (rf_led_status_t){RF_LED_ERROR,1} : s;
}
void rf_led_pixel(rf_led_status_t s, uint32_t ms, uint8_t rgb[3])
{
    rgb[0]=rgb[1]=rgb[2]=0;
    bool on;
    if(s.state==RF_LED_ERROR) { on=(ms % (s.error*400+2000)) < s.error*400 && (ms%400)<200; if(on)rgb[0]=8; return; }
    if(s.state==RF_LED_OTA) { unsigned t=ms%2000;unsigned b=1+(t<1000?t:2000-t)*7/1000;rgb[0]=rgb[2]=(uint8_t)b;return; }
    on=s.state==RF_LED_READY ? ms%2000<100 : s.state==RF_LED_BOOT ? ms%500<250 : ms%1000<500;
    if(!on)return;
    switch(s.state) {
    case RF_LED_BOOT:rgb[0]=rgb[1]=rgb[2]=8;break;
    case RF_LED_WIFI:rgb[2]=8;break;
    case RF_LED_USB:rgb[0]=rgb[1]=8;break;
    case RF_LED_CCU:rgb[1]=rgb[2]=8;break;
    case RF_LED_READY:rgb[1]=8;break;
    default:break;
    }
}
const char *rf_led_name(rf_led_state_t s)
{
    static const char *names[]={"boot","wifi_wait","usb_wait","ccu_wait","ready","ota","error"};
    return (unsigned)s<sizeof(names)/sizeof(names[0])?names[s]:"unknown";
}

unsigned rf_runtime_stalled(const bool expected[RT_TASK_COUNT],const uint32_t ages[RT_TASK_COUNT],bool tx,uint32_t tx_ms,bool suspended)
{
    if(suspended)return 0;
    // Prefer lower-level stalled services when several dependent tasks stall.
    static const runtime_task_t order[]={RT_EVENT_LOOP,RT_TCPIP,RT_USB_RX,RT_USB_HOST,RT_HB_KEEPALIVE,RT_WIFI,RT_SUPERVISOR};
    for(unsigned i=0;i<RT_TASK_COUNT;i++){
        unsigned task=order[i],limit=task==RT_WIFI?15000:5000;
        if(expected[task] && ages[task]>=limit)return task+1;
    }
    return tx && tx_ms>2000?RT_TASK_COUNT+1:0;
}
