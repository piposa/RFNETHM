// SPDX-License-Identifier: GPL-2.0-or-later
#include "runtime_policy.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    // STA start can arrive before or after Improv opens its idle window:
    // only an actual provisioning operation is allowed to own networking.
    rf_net_input_t n={.started=true,.credentials=true};
    assert(rf_net_decide(&n)==RF_NET_CONNECT);
    n.external_control=true;assert(rf_net_decide(&n)==RF_NET_IDLE);
    n.external_control=false;assert(rf_net_decide(&n)==RF_NET_CONNECT);
    n.attempts=1;n.connecting=true;n.attempt_ms=19999;assert(rf_net_decide(&n)==RF_NET_IDLE);
    n.attempt_ms=20000;assert(rf_net_decide(&n)==RF_NET_ABORT_CONNECT);
    n.connecting=false;assert(rf_net_decide(&n)==RF_NET_CONNECT);
    n.offline_ms=60000;assert(rf_net_decide(&n)==RF_NET_START_AP);
    n.ap_active=true;assert(rf_net_decide(&n)==RF_NET_CONNECT);
    n.connected=true;assert(rf_net_decide(&n)==RF_NET_IDLE);
    n=(rf_net_input_t){.started=true,.offline_ms=129999};assert(rf_net_decide(&n)==RF_NET_IDLE);
    n.offline_ms=130000;assert(rf_net_decide(&n)==RF_NET_START_AP);
    rf_health_input_t h={.running=true,.wifi=true,.radio_ready=true,.hb=true,.supervisor_seen=true};
    assert(rf_health_decide(&h).state==RF_LED_READY);
    uint8_t rgb[3];rf_led_pixel(rf_health_decide(&h),0,rgb);assert(rgb[1]==8);
    rf_led_pixel(rf_health_decide(&h),100,rgb);assert(!rgb[0]&&!rgb[1]&&!rgb[2]);
    h.supervisor_age_ms=3000;assert(rf_health_decide(&h).error==5);h.supervisor_age_ms=0;
    h.wifi=false;assert(rf_health_decide(&h).state==RF_LED_WIFI);
    h.offline_ms=60000;assert(rf_health_decide(&h).error==2);h.wifi=true;
    h.radio_ready=false;assert(rf_health_decide(&h).state==RF_LED_USB);
    h.usb_failed=true;assert(rf_health_decide(&h).error==1);h.radio_ready=true;
    h.hb=false;assert(rf_health_decide(&h).state==RF_LED_CCU);
    h.hb_seen=true;h.hb_age_ms=10000;assert(rf_health_decide(&h).error==3);h.hb=true;
    h.radio_timeouts=3;assert(rf_health_decide(&h).error==4);
    h.radio_timeout_age_ms=60001;assert(rf_health_decide(&h).state==RF_LED_READY);
    h.ota=true;assert(rf_health_decide(&h).state==RF_LED_OTA);
    rf_led_pixel((rf_led_status_t){RF_LED_ERROR,3},2500,rgb);assert(rgb[0]==0);
    bool watched[RT_TASK_COUNT]={0};uint32_t ages[RT_TASK_COUNT]={0};
    watched[RT_SUPERVISOR]=watched[RT_TCPIP]=true;
    assert(rf_runtime_stalled(watched,ages,false,0,false)==0);
    ages[RT_SUPERVISOR]=6000;ages[RT_TCPIP]=6000;
    assert(rf_runtime_stalled(watched,ages,false,0,false)==RT_TCPIP+1);
    assert(rf_runtime_stalled(watched,ages,false,0,true)==0);
    ages[RT_SUPERVISOR]=ages[RT_TCPIP]=0;
    assert(rf_runtime_stalled(watched,ages,true,500,false)==0);
    assert(rf_runtime_stalled(watched,ages,true,2001,false)==RT_TASK_COUNT+1);
    watched[RT_WIFI]=true;ages[RT_WIFI]=14999;
    assert(rf_runtime_stalled(watched,ages,false,0,false)==0);
    ages[RT_WIFI]=15000;assert(rf_runtime_stalled(watched,ages,false,0,false)==RT_WIFI+1);
    puts("PASS: startup/provisioning ordering, stalled DHCP, recovery without disconnect event, AP fallback, LED priorities and heartbeat");
}
