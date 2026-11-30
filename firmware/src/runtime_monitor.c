// SPDX-License-Identifier: GPL-2.0-or-later
#include "runtime_monitor.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/tcpip.h"
#include <string.h>
#include <stdatomic.h>
#define RT_MAGIC 0x52544d31u
#define RT_SAMPLES 4
ESP_EVENT_DEFINE_BASE(RFNETHM_DIAG_EVENT);
typedef struct {
    uint32_t boot, uptime_s, heap_free, heap_min, heap_largest, stalled_task;
    uint32_t rx_dropped, rx_highwater, tx_errors, tx_max_ms, ka_skips, wifi_reconciliations;
    int32_t wifi_rssi;
    uint32_t age_ms[RT_TASK_COUNT];
} sample_t;
typedef struct { uint32_t magic, version; sample_t samples[RT_SAMPLES], last_fault; } saved_t;
static struct {
    uint32_t boot, boot_ms, beat[RT_TASK_COUNT], registered[RT_TASK_COUNT];
    bool expected[RT_TASK_COUNT], seen[RT_TASK_COUNT];
    bool tx_active, probing, was_ota, fault_dirty;
    uint32_t tx_start,tx_last_ms,tx_max_ms,tx_errors,rx_dropped,rx_highwater,ka_skips,wifi_reconciliations;
    int tx_result,wifi_rssi;
    char tx_owner[24];
    uint32_t last_probe,last_sample,last_memory,grace_until,probe_drops;
    sample_t live;saved_t saved;
} S;
static portMUX_TYPE s_mux=portMUX_INITIALIZER_UNLOCKED;
static atomic_bool s_event_pending,s_tcpip_pending;
static uint32_t clock_ms(void){return (uint32_t)(esp_timer_get_time()/1000);}
static const char *names[]={"source_supervisor","usb_host","usb_receive","wifi_recovery","hb_keepalive","event_loop","tcpip"};
void runtime_monitor_init(uint32_t boot,nvs_handle_t nvs){
    memset(&S,0,sizeof(S));S.boot=boot;S.boot_ms=clock_ms();S.wifi_rssi=-127;
    S.last_sample=S.boot_ms-30000;S.last_memory=S.boot_ms-1000;
    if(nvs){size_t size=sizeof(S.saved);if(nvs_get_blob(nvs,"runtime",&S.saved,&size)!=ESP_OK || size!=sizeof(S.saved) || S.saved.magic!=RT_MAGIC || S.saved.version!=1)memset(&S.saved,0,sizeof(S.saved));}
    S.saved.magic=RT_MAGIC;S.saved.version=1;
}
void runtime_monitor_watch(runtime_task_t task){
    if(task>=RT_TASK_COUNT)return;
    portENTER_CRITICAL(&s_mux);S.expected[task]=true;S.registered[task]=clock_ms();portEXIT_CRITICAL(&s_mux);
}
void runtime_monitor_progress(runtime_task_t task){
    if(task>=RT_TASK_COUNT)return;
    portENTER_CRITICAL(&s_mux);S.expected[task]=S.seen[task]=true;S.beat[task]=clock_ms();portEXIT_CRITICAL(&s_mux);
}
static void event_probe(void *arg,esp_event_base_t base,int32_t id,void *data){
    (void)arg;(void)base;(void)id;(void)data;runtime_monitor_progress(RT_EVENT_LOOP);s_event_pending=false;
}
static void tcpip_probe(void *arg){(void)arg;runtime_monitor_progress(RT_TCPIP);s_tcpip_pending=false;}
void runtime_monitor_start_network_probes(void){
    if(esp_event_handler_register(RFNETHM_DIAG_EVENT,1,event_probe,NULL)!=ESP_OK)return;
    runtime_monitor_watch(RT_EVENT_LOOP);runtime_monitor_watch(RT_TCPIP);
    portENTER_CRITICAL(&s_mux);S.probing=true;portEXIT_CRITICAL(&s_mux);
}
void runtime_monitor_rx_queue(unsigned depth,unsigned dropped){
    portENTER_CRITICAL(&s_mux);if(depth>S.rx_highwater)S.rx_highwater=depth;S.rx_dropped+=dropped;portEXIT_CRITICAL(&s_mux);
}
void runtime_monitor_keepalive_skip(void){portENTER_CRITICAL(&s_mux);S.ka_skips++;portEXIT_CRITICAL(&s_mux);}
void runtime_monitor_wifi_state_reconciled(void){portENTER_CRITICAL(&s_mux);S.wifi_reconciliations++;portEXIT_CRITICAL(&s_mux);}
void runtime_monitor_wifi_rssi(int rssi){portENTER_CRITICAL(&s_mux);S.wifi_rssi=rssi;portEXIT_CRITICAL(&s_mux);}
void runtime_monitor_usb_tx_begin(void){
    portENTER_CRITICAL(&s_mux);S.tx_active=true;S.tx_start=clock_ms();
    const char *name=pcTaskGetName(NULL);strncpy(S.tx_owner,name?name:"?",sizeof(S.tx_owner)-1);portEXIT_CRITICAL(&s_mux);
}
void runtime_monitor_usb_tx_end(int result){
    portENTER_CRITICAL(&s_mux);S.tx_last_ms=clock_ms()-S.tx_start;if(S.tx_last_ms>S.tx_max_ms)S.tx_max_ms=S.tx_last_ms;
    S.tx_result=result;if(result)S.tx_errors++;S.tx_active=false;portEXIT_CRITICAL(&s_mux);
}
unsigned runtime_monitor_tick(bool ota){
    uint32_t ms=clock_ms();bool probing;
    portENTER_CRITICAL(&s_mux);probing=S.probing;
    if(S.was_ota&&!ota)S.grace_until=ms+5000;
    if(S.grace_until && (int32_t)(ms-S.grace_until)>=0)S.grace_until=0;
    S.was_ota=ota;
    portEXIT_CRITICAL(&s_mux);
    if(probing && ms-S.last_probe>=1000){
        S.last_probe=ms;
        if(!atomic_exchange(&s_event_pending,true)){
            if(esp_event_post(RFNETHM_DIAG_EVENT,1,NULL,0,0)!=ESP_OK){s_event_pending=false;portENTER_CRITICAL(&s_mux);S.probe_drops++;portEXIT_CRITICAL(&s_mux);}
        }
        if(!atomic_exchange(&s_tcpip_pending,true)){
            if(tcpip_try_callback(tcpip_probe,NULL)!=ERR_OK){s_tcpip_pending=false;portENTER_CRITICAL(&s_mux);S.probe_drops++;portEXIT_CRITICAL(&s_mux);}
        }
    }
    uint32_t free=0,min=0,largest=0;
    bool memory_due=ms-S.last_memory>=1000;
    if(memory_due){S.last_memory=ms;free=esp_get_free_heap_size();min=esp_get_minimum_free_heap_size();largest=heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);}
    portENTER_CRITICAL(&s_mux);
    // Probe callbacks may have advanced a heartbeat after the initial timestamp.
    // Sample the clock under the same lock to avoid unsigned age underflow.
    ms=clock_ms();
    unsigned stalled=0;
    for(unsigned i=0;i<RT_TASK_COUNT;i++){
        S.live.age_ms[i]=S.expected[i]?ms-(S.seen[i]?S.beat[i]:S.registered[i]):0;

    }
    stalled=rf_runtime_stalled(S.expected,S.live.age_ms,S.tx_active,ms-S.tx_start,
        ota || (S.grace_until && (int32_t)(S.grace_until-ms)>0));
    S.live.boot=S.boot;S.live.uptime_s=(ms-S.boot_ms)/1000;S.live.stalled_task=stalled;
    if(memory_due){S.live.heap_free=free;S.live.heap_min=min;S.live.heap_largest=largest;}
    S.live.rx_dropped=S.rx_dropped;S.live.rx_highwater=S.rx_highwater;S.live.tx_errors=S.tx_errors;S.live.tx_max_ms=S.tx_max_ms;S.live.ka_skips=S.ka_skips;S.live.wifi_rssi=S.wifi_rssi;S.live.wifi_reconciliations=S.wifi_reconciliations;
    const sample_t *fault=&S.saved.last_fault;
    bool new_fault=(stalled && (fault->boot!=S.boot || fault->stalled_task!=stalled)) ||
        (S.tx_errors && (fault->boot!=S.boot || S.tx_errors>fault->tx_errors)) ||
        (S.rx_dropped && (fault->boot!=S.boot || S.rx_dropped>fault->rx_dropped)) ||
        (S.live.heap_free && S.live.heap_free<16384 && (fault->boot!=S.boot || S.live.heap_free<fault->heap_free));
    if(new_fault){S.saved.last_fault=S.live;S.fault_dirty=true;}
    if(ms-S.last_sample>=30000 || (stalled && S.saved.samples[0].stalled_task!=stalled)){
        S.last_sample=ms;for(unsigned i=RT_SAMPLES-1;i>0;i--)S.saved.samples[i]=S.saved.samples[i-1];S.saved.samples[0]=S.live;
    }
    portEXIT_CRITICAL(&s_mux);return stalled;
}
bool runtime_monitor_take_fault(void){portENTER_CRITICAL(&s_mux);bool dirty=S.fault_dirty;S.fault_dirty=false;portEXIT_CRITICAL(&s_mux);return dirty;}
esp_err_t runtime_monitor_save(nvs_handle_t nvs){
    saved_t saved;portENTER_CRITICAL(&s_mux);
    if(S.saved.samples[0].boot!=S.live.boot || S.saved.samples[0].uptime_s!=S.live.uptime_s){
        for(unsigned i=RT_SAMPLES-1;i>0;i--)S.saved.samples[i]=S.saved.samples[i-1];
        S.saved.samples[0]=S.live;
    }
    saved=S.saved;portEXIT_CRITICAL(&s_mux);
    return nvs_set_blob(nvs,"runtime",&saved,sizeof(saved));
}
static cJSON *sample_json(const sample_t *s){
    cJSON *o=cJSON_CreateObject();if(!o)return NULL;
    cJSON_AddNumberToObject(o,"boot",s->boot);cJSON_AddNumberToObject(o,"uptime_s",s->uptime_s);
    cJSON_AddNumberToObject(o,"heap_free",s->heap_free);cJSON_AddNumberToObject(o,"heap_min",s->heap_min);cJSON_AddNumberToObject(o,"heap_largest",s->heap_largest);
    cJSON_AddStringToObject(o,"stalled_task",s->stalled_task?(s->stalled_task<=RT_TASK_COUNT?names[s->stalled_task-1]:"usb_tx"):"");
    cJSON_AddNumberToObject(o,"rx_dropped_bytes",s->rx_dropped);cJSON_AddNumberToObject(o,"rx_queue_highwater",s->rx_highwater);
    cJSON_AddNumberToObject(o,"usb_tx_errors",s->tx_errors);cJSON_AddNumberToObject(o,"usb_tx_max_ms",s->tx_max_ms);
    cJSON_AddNumberToObject(o,"wifi_state_reconciliations",s->wifi_reconciliations);
    cJSON_AddNumberToObject(o,"hb_keepalive_lock_skips",s->ka_skips);cJSON_AddNumberToObject(o,"wifi_rssi",s->wifi_rssi);
    cJSON *ages=cJSON_AddArrayToObject(o,"task_ages_ms");
    for(unsigned i=0;i<RT_TASK_COUNT;i++)cJSON_AddItemToArray(ages,cJSON_CreateNumber(s->age_ms[i]));
    return o;
}
cJSON *runtime_monitor_json(void){
    sample_t live;saved_t saved;bool expected[RT_TASK_COUNT],seen[RT_TASK_COUNT],tx;
    uint32_t duration,txlast,drops;int result;char owner[24];
    portENTER_CRITICAL(&s_mux);live=S.live;saved=S.saved;memcpy(expected,S.expected,sizeof(expected));memcpy(seen,S.seen,sizeof(seen));
    tx=S.tx_active;duration=tx?clock_ms()-S.tx_start:0;txlast=S.tx_last_ms;result=S.tx_result;drops=S.probe_drops;memcpy(owner,S.tx_owner,sizeof(owner));portEXIT_CRITICAL(&s_mux);
    cJSON *o=sample_json(&live);if(!o)return NULL;
    cJSON_AddBoolToObject(o,"usb_tx_active",tx);cJSON_AddNumberToObject(o,"usb_tx_active_ms",duration);cJSON_AddNumberToObject(o,"usb_tx_last_ms",txlast);
    cJSON_AddNumberToObject(o,"usb_tx_last_result",result);cJSON_AddStringToObject(o,"usb_tx_owner",owner);cJSON_AddNumberToObject(o,"probe_post_failures",drops);
    cJSON *tasks=cJSON_AddArrayToObject(o,"tasks");
    for(unsigned i=0;i<RT_TASK_COUNT;i++){cJSON *t=cJSON_CreateObject();cJSON_AddStringToObject(t,"name",names[i]);cJSON_AddBoolToObject(t,"watched",expected[i]);cJSON_AddBoolToObject(t,"seen",seen[i]);cJSON_AddNumberToObject(t,"age_ms",live.age_ms[i]);cJSON_AddItemToArray(tasks,t);}
    if(saved.last_fault.boot)cJSON_AddItemToObject(o,"last_fault",sample_json(&saved.last_fault));
    cJSON *history=cJSON_AddArrayToObject(o,"runtime_samples");for(unsigned i=0;i<RT_SAMPLES;i++)if(saved.samples[i].boot)cJSON_AddItemToArray(history,sample_json(&saved.samples[i]));
    return o;
}
