// SPDX-License-Identifier: GPL-2.0-or-later
#include "diagnostics.h"
#ifdef RFNETHM_OLED_SDA_GPIO
#include "oled.h"
#endif
#include "diag_journal.h"
#include "runtime_policy.h"
#include "runtime_monitor.h"
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>
#if !CONFIG_IDF_TARGET_ESP32P4
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#ifndef RFNETHM_BOARD_LED_GPIO
#define RFNETHM_BOARD_LED_GPIO 48
#endif
#else
#define RFNETHM_BOARD_LED_GPIO (-1)
#endif
#define HISTORY RF_DIAG_HISTORY
typedef rf_diag_record_t record_t;
typedef rf_diag_disk_t disk_t;
static struct {
    disk_t disk;
    diag_phase_t phase;
    diag_usb_t usb;
    bool wifi, radio, hb, hb_seen, supervisor_seen, usb_daemon_seen, ota, led_ready, usb_error_latched;
    uint32_t boot_ms, phase_ms, wifi_ms, hb_ms, sup_ms, usb_ms, daemon_ms, timeout_ms;
    unsigned timeouts, wifi_disconnects, usb_failures, revision;
    int storage_error;
    rf_led_status_t led;
    uint32_t led_ms;            // since when S.led.state holds
} S;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t s_task;
static nvs_handle_t s_nvs;
static const char *TAG="diagnostics";
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time()/1000); }
static const char *phase_name(unsigned n) {
    static const char *names[]={"boot","network_init","services_init","radio_init","running"};
    return n<5?names[n]:"unknown";
}
static const char *error_name(unsigned n) {
    static const char *names[]={"none","usb_error","wifi_timeout","ccu_lost","radio_timeouts","progress_stalled"};
    return n<6?names[n]:"unknown";
}
void diagnostics_phase(diag_phase_t phase) {
    portENTER_CRITICAL(&s_mux);S.phase=phase;S.phase_ms=now_ms();S.disk.current.phase=phase;S.revision++;portEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG,"boot phase=%s",phase_name(phase));
    if(s_task)xTaskNotifyGive(s_task);
}
void diagnostics_fault(unsigned code,int detail) {
    portENTER_CRITICAL(&s_mux);
    if(S.disk.current.error!=code || S.disk.current.detail!=detail) { S.disk.current.error=code;S.disk.current.detail=detail;S.revision++; }
    portEXIT_CRITICAL(&s_mux);
    if(s_task)xTaskNotifyGive(s_task);
}
void diagnostics_wifi(bool up,int reason) {
    portENTER_CRITICAL(&s_mux);S.wifi=up;if(up)S.wifi_ms=now_ms();
    else {S.wifi_disconnects++;if(S.disk.current.wifi_reason!=reason){S.disk.current.wifi_reason=reason;S.revision++;}}
    portEXIT_CRITICAL(&s_mux);
}
void diagnostics_usb(diag_usb_t state) {
    portENTER_CRITICAL(&s_mux);if(S.usb!=state){S.usb=state;S.usb_ms=now_ms();if(state==DIAG_USB_FAILED){S.usb_failures++;S.usb_error_latched=true;}if(state==DIAG_USB_READY||state==DIAG_USB_MISSING)S.usb_error_latched=false;}portEXIT_CRITICAL(&s_mux);
}
void diagnostics_usb_daemon_progress(void) {
    runtime_monitor_progress(RT_USB_HOST);
    portENTER_CRITICAL(&s_mux);S.usb_daemon_seen=true;S.daemon_ms=now_ms();portEXIT_CRITICAL(&s_mux);
}
void diagnostics_runtime_progress(bool network,bool radio,bool hb) {
    runtime_monitor_progress(RT_SUPERVISOR);
    portENTER_CRITICAL(&s_mux);uint32_t ms=now_ms();S.supervisor_seen=true;S.sup_ms=ms;S.wifi=network;S.radio=radio;S.hb=hb;
    if(hb){S.hb_seen=true;S.hb_ms=ms;}portEXIT_CRITICAL(&s_mux);
}
void diagnostics_radio_reply(uint8_t status) {
    portENTER_CRITICAL(&s_mux);uint32_t ms=now_ms();
    if(status==3){S.timeouts=ms-S.timeout_ms>60000?1:S.timeouts+1;S.timeout_ms=ms;}
    else if(status==1)S.timeouts=0;
    portEXIT_CRITICAL(&s_mux);
}
void diagnostics_ota(bool active) {portENTER_CRITICAL(&s_mux);S.ota=active;portEXIT_CRITICAL(&s_mux);}

#if !CONFIG_IDF_TARGET_ESP32P4
static rmt_channel_handle_t s_channel;
static rmt_encoder_handle_t s_encoder;
static esp_err_t led_init(void) {
    if(RFNETHM_BOARD_LED_GPIO<0)return ESP_ERR_NOT_SUPPORTED;
    rmt_tx_channel_config_t c={.gpio_num=RFNETHM_BOARD_LED_GPIO,.clk_src=RMT_CLK_SRC_DEFAULT,.resolution_hz=10000000,.mem_block_symbols=64,.trans_queue_depth=1};
    esp_err_t err=rmt_new_tx_channel(&c,&s_channel);if(err!=ESP_OK)return err;
    rmt_copy_encoder_config_t e={};err=rmt_new_copy_encoder(&e,&s_encoder);
    if(err!=ESP_OK){rmt_del_channel(s_channel);s_channel=NULL;return err;}
    err=rmt_enable(s_channel);if(err!=ESP_OK){rmt_del_encoder(s_encoder);rmt_del_channel(s_channel);s_encoder=NULL;s_channel=NULL;}
    return err;
}
static esp_err_t led_write(const uint8_t rgb[3]) {
    static rmt_symbol_word_t symbols[25];
    memset(symbols,0,sizeof(symbols));uint8_t grb[3]={rgb[1],rgb[0],rgb[2]};
    for(unsigned i=0;i<24;i++){bool b=(grb[i/8]>>(7-i%8))&1;symbols[i].level0=1;symbols[i].duration0=b?8:4;symbols[i].level1=0;symbols[i].duration1=b?4:8;}
    symbols[24].duration0=500;symbols[24].duration1=500;
    rmt_transmit_config_t c={.loop_count=0,.flags.queue_nonblocking=true};esp_err_t err=rmt_transmit(s_channel,s_encoder,symbols,sizeof(symbols),&c);
    return err==ESP_OK?rmt_tx_wait_all_done(s_channel,50):err;
}
#endif

static void diag_task(void *arg) {
    (void)arg;unsigned saved_revision=0;uint32_t saved_ms=0,saved_phase=UINT32_MAX;uint8_t prev_rgb[3]={255,255,255};
    rf_led_status_t previous={RF_LED_BOOT,UINT32_MAX};
    uint32_t checkpoint_ms=now_ms();
    while(true){
        uint32_t ms=now_ms();
        portENTER_CRITICAL(&s_mux);bool ota=S.ota;portEXIT_CRITICAL(&s_mux);
        unsigned stalled=runtime_monitor_tick(ota);
        bool runtime_fault=runtime_monitor_take_fault();
        rf_health_input_t h;disk_t disk;unsigned rev;bool led_ready;
        portENTER_CRITICAL(&s_mux);
        if(S.wifi)S.wifi_ms=ms;
        uint32_t progress_age=S.supervisor_seen?ms-S.sup_ms:0;
        if(S.usb_daemon_seen && ms-S.daemon_ms>progress_age)progress_age=ms-S.daemon_ms;
        h=(rf_health_input_t){.running=S.phase==DIAG_RUNNING,.ota=S.ota,.wifi=S.wifi,.radio_ready=S.radio,
            .usb_failed=S.usb_error_latched,.usb_probing=S.usb==DIAG_USB_STARTING||S.usb==DIAG_USB_PROBING,
            .hb=S.hb,.hb_seen=S.hb_seen,.supervisor_seen=S.supervisor_seen,.radio_timeouts=S.timeouts,
            .boot_ms=ms-S.boot_ms,.phase_ms=ms-S.phase_ms,.offline_ms=ms-S.wifi_ms,.usb_stage_ms=ms-S.usb_ms,
            .hb_age_ms=ms-S.hb_ms,.supervisor_age_ms=progress_age,.radio_timeout_age_ms=ms-S.timeout_ms};
        if(stalled){h.supervisor_seen=true;h.supervisor_age_ms=3001;}
        rf_led_state_t before=S.led.state;
        S.led=rf_health_decide(&h);if(S.led.state!=before)S.led_ms=ms;
        if(stalled && S.disk.current.detail!=(int)stalled){S.disk.current.detail=stalled;S.revision++;}
        if(runtime_fault)S.revision++;
        if(ms-checkpoint_ms>=600000){checkpoint_ms=ms;S.revision++;}
        if(S.led.state==RF_LED_ERROR && (S.disk.current.error!=S.led.error ||
            previous.state!=RF_LED_ERROR || previous.error!=S.led.error)){
            if(S.disk.current.error!=S.led.error)S.disk.current.detail=stalled?(int)stalled:0;
            S.disk.current.error=S.led.error;S.revision++;
        }
        S.disk.current.uptime_s=(ms-S.boot_ms)/1000;disk=S.disk;rev=S.revision;led_ready=S.led_ready;
        rf_led_status_t led=S.led;portEXIT_CRITICAL(&s_mux);
        if(led.state!=previous.state || led.error!=previous.error){
            ESP_LOGI(TAG,"LED state=%s blink=%u phase=%s",rf_led_name(led.state),led.error,phase_name(disk.current.phase));
            previous=led;
        }
        uint8_t rgb[3];rf_led_pixel(led,ms-S.boot_ms,rgb);
#if !CONFIG_IDF_TARGET_ESP32P4
        if(led_ready && memcmp(rgb,prev_rgb,3)){
            esp_err_t err=led_write(rgb);
            if(err!=ESP_OK){ESP_LOGE(TAG,"board LED: %s",esp_err_to_name(err));portENTER_CRITICAL(&s_mux);S.led_ready=false;portEXIT_CRITICAL(&s_mux);}
        }
#else
        (void)led_ready;
#endif
        memcpy(prev_rgb,rgb,3);
        // Save phase checkpoints promptly, runtime faults at most every 10 s.
        if(s_nvs && rev!=saved_revision && (disk.current.phase!=saved_phase || ms-saved_ms>=10000)){
            esp_err_t err=nvs_set_blob(s_nvs,"state",&disk,sizeof(disk));if(err==ESP_OK)err=runtime_monitor_save(s_nvs);if(err==ESP_OK)err=nvs_commit(s_nvs);
            portENTER_CRITICAL(&s_mux);S.storage_error=err;portEXIT_CRITICAL(&s_mux);
            if(err==ESP_OK){saved_revision=rev;saved_phase=disk.current.phase;}saved_ms=ms;
        }
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(100));
    }
}
void diagnostics_init(void) {
    memset(&S,0,sizeof(S));S.boot_ms=S.phase_ms=S.wifi_ms=S.usb_ms=S.hb_ms=now_ms();
    esp_err_t err=nvs_flash_init();
    if(err==ESP_OK)err=nvs_open("rfn_diag",NVS_READWRITE,&s_nvs);
    bool loaded=false;
    if(err==ESP_OK){size_t n=sizeof(S.disk);err=nvs_get_blob(s_nvs,"state",&S.disk,&n);loaded=err==ESP_OK && n==sizeof(S.disk);}
    else S.storage_error=err;
    rf_diag_journal_boot(&S.disk,loaded,esp_reset_reason());
    uint32_t boot=S.disk.current.boot;S.revision=1;
    runtime_monitor_init(boot,s_nvs);
    if(s_nvs){err=nvs_set_blob(s_nvs,"state",&S.disk,sizeof(S.disk));if(err==ESP_OK)err=nvs_commit(s_nvs);S.storage_error=err;}
#if !CONFIG_IDF_TARGET_ESP32P4
    err=led_init();S.led_ready=err==ESP_OK;if(err!=ESP_OK)ESP_LOGW(TAG,"board LED unavailable: %s",esp_err_to_name(err));
#endif
    ESP_LOGW(TAG,"boot=%lu reset=%lu previous_phase=%s previous_error=%s detail=%ld",(unsigned long)boot,(unsigned long)S.disk.current.reset,
        phase_name(S.disk.history[0].phase),error_name(S.disk.history[0].error),(long)S.disk.history[0].detail);
    int core=0;
#if !CONFIG_FREERTOS_UNICORE
    core=1;
#endif
    if(xTaskCreatePinnedToCore(diag_task,"diag_led",4096,NULL,2,&s_task,core)!=pdPASS){s_task=NULL;ESP_LOGE(TAG,"diagnostic task allocation failed");}
}
void diagnostics_health(rf_led_status_t *status,uint32_t *ccu_age_ms) {
    portENTER_CRITICAL(&s_mux);*status=rf_health_alert(S.led,now_ms()-S.led_ms);*ccu_age_ms=now_ms()-S.hb_ms;portEXIT_CRITICAL(&s_mux);
}
static const char *reset_name(unsigned reason) {
    switch(reason){
    case ESP_RST_POWERON:return "POWERON";case ESP_RST_SW:return "SW";
    case ESP_RST_EXT:return "EXT";case ESP_RST_PANIC:return "PANIC";
    case ESP_RST_INT_WDT:return "INT_WDT";case ESP_RST_TASK_WDT:return "TASK_WDT";
    case ESP_RST_WDT:return "WDT";case ESP_RST_BROWNOUT:return "BROWNOUT";
    case ESP_RST_DEEPSLEEP:return "DEEPSLEEP";case ESP_RST_PWR_GLITCH:return "POWER_GLITCH";
    default:return "UNKNOWN";
    }
}
static cJSON *record_json(record_t r) {
    cJSON *o=cJSON_CreateObject();if(!o)return NULL;
    cJSON_AddNumberToObject(o,"boot",r.boot);cJSON_AddNumberToObject(o,"reset_reason",r.reset);cJSON_AddStringToObject(o,"reset_reason_name",reset_name(r.reset));
    cJSON_AddStringToObject(o,"phase",phase_name(r.phase));cJSON_AddStringToObject(o,"last_error",error_name(r.error));
    cJSON_AddNumberToObject(o,"detail",r.detail);cJSON_AddNumberToObject(o,"wifi_reason",r.wifi_reason);
    cJSON_AddNumberToObject(o,"uptime_checkpoint_s",r.uptime_s);return o;
}
char *diagnostics_json(void) {
    disk_t d;rf_led_status_t led;unsigned wifi_drops,usb_fail,timeouts;bool ready,wifi,radio,hb;int storage;uint32_t sup_age,usb_age;
    portENTER_CRITICAL(&s_mux);d=S.disk;led=S.led;wifi_drops=S.wifi_disconnects;usb_fail=S.usb_failures;ready=S.led_ready;storage=S.storage_error;wifi=S.wifi;radio=S.radio;hb=S.hb;timeouts=S.timeouts;sup_age=now_ms()-S.sup_ms;usb_age=now_ms()-S.daemon_ms;portEXIT_CRITICAL(&s_mux);
    cJSON *o=cJSON_CreateObject();if(!o)return NULL;
    cJSON_AddStringToObject(o,"led_state",rf_led_name(led.state));cJSON_AddNumberToObject(o,"blink_code",led.error);
    cJSON_AddBoolToObject(o,"board_led_ready",ready);cJSON_AddNumberToObject(o,"board_led_gpio",RFNETHM_BOARD_LED_GPIO);
    cJSON_AddBoolToObject(o,"wifi_connected",wifi);cJSON_AddBoolToObject(o,"radio_ready",radio);cJSON_AddBoolToObject(o,"ccu_connected",hb);
    cJSON_AddNumberToObject(o,"supervisor_age_ms",sup_age);cJSON_AddNumberToObject(o,"usb_daemon_age_ms",usb_age);
    cJSON_AddNumberToObject(o,"consecutive_radio_timeouts",timeouts);
    cJSON_AddNumberToObject(o,"storage_error",storage);cJSON_AddNumberToObject(o,"wifi_disconnects",wifi_drops);cJSON_AddNumberToObject(o,"usb_failures",usb_fail);
    cJSON_AddItemToObject(o,"current",record_json(d.current));cJSON *a=cJSON_AddArrayToObject(o,"previous_boots");
    for(unsigned i=0;i<HISTORY;i++)if(d.history[i].boot)cJSON_AddItemToArray(a,record_json(d.history[i]));
#ifdef RFNETHM_OLED_SDA_GPIO
    cJSON_AddStringToObject(o,"display",oled_status());
#endif
    cJSON_AddItemToObject(o,"runtime",runtime_monitor_json());
    char *out=cJSON_PrintUnformatted(o);cJSON_Delete(o);return out;
}
