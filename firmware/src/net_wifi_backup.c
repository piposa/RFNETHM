// SPDX-License-Identifier: GPL-2.0-or-later
//
// net_wifi_backup.c — WLAN-Reserve über den ESP32-C6 des P4-NANO.
// Bedienung und Verhalten: net_wifi_backup.h.

#include "net_wifi_backup.h"
#include "diagnostics.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

#include "lwip/sockets.h"

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_hosted.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#ifndef RFNETHM_WIFI_JUMPER_GPIO
#error "RFNETHM_WIFI_JUMPER_GPIO must be defined for the WiFi backup build"
#endif

static const char *TAG = "net-wifi";

#define NET_NVS_NS    "rfnethm"     // identisch zum S3 (net.c)
#define NET_NVS_SSID  "wifi_ssid"
#define NET_NVS_PASS  "wifi_pass"
#define NET_NVS_EN    "wifi_bkp_en" // WebUI-Schalter WLAN-Reserve (u8)

// Ethernet hat ESP_NETIF_DEFAULT_ETH route_prio 50; WLAN darunter, damit die
// Default-Route nur ohne Ethernet-Adresse auf WLAN liegt.
#define WIFI_ROUTE_PRIO     10
#define POLL_MS             500     // Jumper-Abfrage
#define JUMPER_STABLE_POLLS 2       // 2 × 500 ms = 1 s stabil
#define BACKOFF_MIN_MS      5000
#define BACKOFF_MAX_MS      60000

#define BIT_SCAN_DONE BIT0

// Captive-AP: läuft, solange WLAN an ist und keine Zugangsdaten gespeichert
// sind.  Nach erfolgreicher STA-Verbindung bleibt er noch AP_LINGER_MS an,
// damit der Browser im AP die neue Adresse noch angezeigt bekommt.
#define AP_LINGER_MS        30000
#define AP_IP               "192.168.4.1"

typedef enum {
    WB_OFF = 0,        // weder Jumper noch Schalter
    WB_STARTING,       // C6/esp_hosted wird hochgefahren
    WB_NO_CREDS,       // läuft, aber keine SSID gespeichert
    WB_CONNECTING,
    WB_CONNECTED,
    WB_FAILED,         // C6 nicht erreichbar / WiFi-Init gescheitert
} wb_state_t;

static atomic_bool   s_jumper;          // entprellter Jumper-Zustand
static atomic_bool   s_switch;          // NVS-Schalter
static atomic_bool   s_running;         // esp_wifi gestartet
static atomic_bool   s_up;              // verbunden + IPv4
static atomic_bool   s_sta_started;     // WIFI_EVENT_STA_START gesehen
static atomic_int    s_state = WB_OFF;
static bool          s_stack_ready;     // esp_hosted + esp_wifi_init erledigt (einmalig)
static bool          s_stack_failed;    // Init gescheitert → bis Neustart nicht erneut
static char          s_ip[16] = "0.0.0.0";
static char          s_ssid[33];
static char          s_pass[65];
static char          s_host[32];
static esp_netif_t  *s_sta;
static esp_netif_t  *s_ap_netif;
static atomic_bool   s_ap;              // Captive-AP aktiv
static char          s_ap_ssid[33];     // "RFNetHM XXXX"
static uint32_t      s_up_since_ms;     // STA verbunden seit (für AP_LINGER_MS)
static TaskHandle_t  s_dns_task;
static EventGroupHandle_t s_eg;
static SemaphoreHandle_t  s_mux;        // schützt Zugangsdaten + WiFi-Aufrufe
static TaskHandle_t  s_task;
static atomic_bool   s_reconnect_now;   // neue Zugangsdaten → sofort verbinden

// ─── NVS ────────────────────────────────────────────────────────────────

static void load_creds(void)
{
    s_ssid[0] = s_pass[0] = 0;
    nvs_handle_t h;
    if (nvs_open(NET_NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t ls = sizeof(s_ssid), lp = sizeof(s_pass);
    if (nvs_get_str(h, NET_NVS_SSID, s_ssid, &ls) != ESP_OK) s_ssid[0] = 0;
    if (nvs_get_str(h, NET_NVS_PASS, s_pass, &lp) != ESP_OK) s_pass[0] = 0;
    nvs_close(h);
}

static bool load_switch(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(NET_NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    if (nvs_get_u8(h, NET_NVS_EN, &v) != ESP_OK) v = 0;
    nvs_close(h);
    return v != 0;
}

// ─── Jumper ─────────────────────────────────────────────────────────────

static void jumper_gpio_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << RFNETHM_WIFI_JUMPER_GPIO,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
}

// Ein Abtastwert, intern 5-fach entprellt.  true = Jumper nach GND gesteckt.
static bool jumper_sample(void)
{
    int low = 0;
    for (int i = 0; i < 5; i++) {
        if (gpio_get_level(RFNETHM_WIFI_JUMPER_GPIO) == 0) low++;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return low >= 4;
}

// ─── WiFi-Stack ─────────────────────────────────────────────────────────

static void apply_sta_config(void)
{
    wifi_config_t wc = { 0 };
    size_t sl = strlen(s_ssid), pl = strlen(s_pass);
    if (sl > sizeof(wc.sta.ssid)) sl = sizeof(wc.sta.ssid);
    if (pl > sizeof(wc.sta.password)) pl = sizeof(wc.sta.password);
    memcpy(wc.sta.ssid, s_ssid, sl);
    memcpy(wc.sta.password, s_pass, pl);
    wc.sta.threshold.authmode = WIFI_AUTH_OPEN;  // offen ODER WPA2, wie beim S3
    wc.sta.pmf_cfg.capable    = true;
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err != ESP_OK) ESP_LOGW(TAG, "set_config: %s", esp_err_to_name(err));
}

static void event_cb(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        s_sta_started = true;
        if (s_task) xTaskNotifyGive(s_task);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
        s_sta_started = false;
        s_up = false;
        snprintf(s_ip, sizeof(s_ip), "0.0.0.0");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *ev = data;
        bool was_up = s_up;
        s_up = false;
        snprintf(s_ip, sizeof(s_ip), "0.0.0.0");
        if (s_running && s_state == WB_CONNECTED) s_state = WB_CONNECTING;
        if (was_up) diagnostics_wifi(false, ev ? ev->reason : 0);
        if (s_running) ESP_LOGW(TAG, "STA disconnected reason=%d", ev ? ev->reason : 0);
        if (s_task) xTaskNotifyGive(s_task);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        if (s_eg) xEventGroupSetBits(s_eg, BIT_SCAN_DONE);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        s_up = true;
        s_up_since_ms = (uint32_t)(esp_timer_get_time() / 1000);
        s_state = WB_CONNECTED;
        net_eth_route_first();   // Antworten an die CCU weiter über Ethernet
        diagnostics_wifi(true, 0);
        ESP_LOGI(TAG, "WLAN-Reserve verbunden: SSID='%s' IP=%s", s_ssid, s_ip);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        s_up = false;
        snprintf(s_ip, sizeof(s_ip), "0.0.0.0");
        if (s_task) xTaskNotifyGive(s_task);
    }
}

// Einmalig: esp_hosted (SDIO zum C6), STA-netif, esp_wifi_init.
static esp_err_t stack_init_once(void)
{
    if (s_stack_ready) return ESP_OK;
    if (s_stack_failed) return ESP_FAIL;

    s_state = WB_STARTING;
    ESP_LOGI(TAG, "WLAN-Reserve: ESP32-C6 wird über SDIO initialisiert");
    int herr = esp_hosted_init();
    if (herr != ESP_OK) {
        ESP_LOGE(TAG, "esp_hosted_init: %d", herr);
        s_stack_failed = true;
        return ESP_FAIL;
    }

    esp_netif_inherent_config_t base = ESP_NETIF_INHERENT_DEFAULT_WIFI_STA();
    base.route_prio = WIFI_ROUTE_PRIO;
    s_sta = esp_netif_create_wifi(WIFI_IF_STA, &base);
    esp_err_t err = s_sta ? esp_wifi_set_default_wifi_sta_handlers() : ESP_ERR_NO_MEM;
    if (err == ESP_OK && s_host[0]) esp_netif_set_hostname(s_sta, s_host);
    if (err == ESP_OK) {
        // Captive-AP-Schnittstelle (192.168.4.1/24, DHCP-Server), wie beim S3.
        esp_netif_inherent_config_t apbase = ESP_NETIF_INHERENT_DEFAULT_WIFI_AP();
        apbase.route_prio = 1;
        s_ap_netif = esp_netif_create_wifi(WIFI_IF_AP, &apbase);
        err = s_ap_netif ? esp_wifi_set_default_wifi_ap_handlers() : ESP_ERR_NO_MEM;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (err == ESP_OK) err = esp_wifi_init(&cfg);
    if (err == ESP_OK) err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event_cb, NULL);
    if (err == ESP_OK) err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event_cb, NULL);
    if (err == ESP_OK) err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, event_cb, NULL);
    if (err == ESP_OK) err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "WiFi-Init über den C6 fehlgeschlagen: %s", esp_err_to_name(err));
        s_stack_failed = true;
        return err;
    }

    esp_hosted_coprocessor_fwver_t ver = { 0 };
    if (esp_hosted_get_coprocessor_fwversion(&ver) == ESP_OK) {
        ESP_LOGI(TAG, "ESP32-C6 esp_hosted-Firmware %u.%u.%u",
                 (unsigned)ver.major1, (unsigned)ver.minor1, (unsigned)ver.patch1);
    }
    s_stack_ready = true;

    return ESP_OK;
}

// ─── Captive-AP ─────────────────────────────────────────────────────────

// Minimaler DNS-Responder: jede Anfrage im AP-Netz bekommt 192.168.4.1, damit
// Handys und Laptops die WebUI als Captive-Portal öffnen.  Bindet nur an die
// AP-Adresse; über Ethernet antwortet er nicht.
static void captive_dns_task(void *arg)
{
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(53) };
    a.sin_addr.s_addr = inet_addr(AP_IP);
    if (sock < 0 || bind(sock, (struct sockaddr *)&a, sizeof(a)) < 0) {
        ESP_LOGE(TAG, "captive DNS: socket/bind fehlgeschlagen");
        if (sock >= 0) close(sock);
        s_dns_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    uint8_t buf[256];
    while (true) {
        struct sockaddr_in src;
        socklen_t sl = sizeof(src);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&src, &sl);
        if (n < 12 || !s_ap) continue;
        int p = 12;
        while (p < n && buf[p] != 0) {
            if (buf[p] >= 0xc0) { p += 2; goto qtype; }
            p += 1 + buf[p];
        }
        if (p >= n) continue;
        p++;
qtype:
        p += 4;                                 // QTYPE + QCLASS
        if (p > n || p + 16 > (int)sizeof(buf)) continue;
        buf[2] = 0x84; buf[3] = 0x80;           // Antwort, AA, RA
        buf[6] = 0; buf[7] = 1;                 // ANCOUNT = 1
        buf[8] = buf[9] = buf[10] = buf[11] = 0;
        const uint8_t ans[16] = { 0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1 };
        memcpy(buf + p, ans, sizeof(ans));
        sendto(sock, buf, p + sizeof(ans), 0, (struct sockaddr *)&src, sl);
    }
}

static void ap_start(void)
{
    if (s_ap) return;
    wifi_config_t apc = { 0 };
    size_t l = strlen(s_ap_ssid);
    memcpy(apc.ap.ssid, s_ap_ssid, l);
    apc.ap.ssid_len        = l;
    apc.ap.channel         = 6;
    apc.ap.authmode        = WIFI_AUTH_OPEN;   // offen, wie der Captive-AP des S3
    apc.ap.max_connection  = 4;
    apc.ap.beacon_interval = 100;
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_AP, &apc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Captive-AP: %s", esp_err_to_name(err));
        return;
    }
    s_ap = true;
    net_eth_route_first();
    if (!s_dns_task) xTaskCreate(captive_dns_task, "wb_dns", 3072, NULL, 4, &s_dns_task);
    ESP_LOGW(TAG, "Captive-AP '%s' an (" AP_IP ") — Zugangsdaten über die WebUI setzen", s_ap_ssid);
}

static void ap_stop(const char *why)
{
    if (!s_ap) return;
    s_ap = false;
    if (s_running) esp_wifi_set_mode(WIFI_MODE_STA);
    ESP_LOGI(TAG, "Captive-AP aus (%s)", why);
}

static void wifi_on(const char *why)
{
    ESP_LOGI(TAG, "WLAN-Reserve an (%s)", why);
    esp_err_t err = stack_init_once();
    if (err == ESP_OK) {
        if (s_ssid[0]) apply_sta_config();
        else esp_wifi_set_mode(WIFI_MODE_STA);   // AP setzt der Task bei Bedarf
        err = esp_wifi_start();
        if (err == ESP_OK) esp_wifi_set_ps(WIFI_PS_NONE);
    }
    if (err != ESP_OK) {
        s_state = WB_FAILED;
        diagnostics_fault(2, err);
        ESP_LOGE(TAG, "WLAN-Reserve konnte nicht starten: %s", esp_err_to_name(err));
        return;
    }
    s_running = true;
    s_state = s_ssid[0] ? WB_CONNECTING : WB_NO_CREDS;
    s_reconnect_now = true;
    if (!s_ssid[0]) ESP_LOGW(TAG, "WLAN-Reserve an, aber keine Zugangsdaten — über die WebUI setzen");
}

static void wifi_off(const char *why)
{
    ESP_LOGI(TAG, "WLAN-Reserve aus (%s)", why);
    ap_stop("WLAN aus");
    s_running = false;
    if (s_stack_ready) esp_wifi_stop();
    s_up = false;
    s_sta_started = false;
    snprintf(s_ip, sizeof(s_ip), "0.0.0.0");
    s_state = WB_OFF;
}

// ─── Überwachungs-Task ──────────────────────────────────────────────────

static void wifi_backup_task(void *arg)
{
    (void)arg;
    // Startzustand des Jumpers ohne Verzögerung übernehmen.
    bool raw = jumper_sample();
    s_jumper = raw;
    int same = JUMPER_STABLE_POLLS;
    bool last_raw = raw;

    if (!s_jumper && !s_switch) {
        ESP_LOGI(TAG, "WLAN-Reserve aus — einschalten per WebUI-Schalter oder Jumper GPIO%d → GND; "
                      "der ESP32-C6 wird nicht angesprochen", RFNETHM_WIFI_JUMPER_GPIO);
    }

    uint32_t backoff_ms = BACKOFF_MIN_MS, last_attempt_ms = 0;
    while (true) {
        // Jumper entprellen: Änderung gilt nach JUMPER_STABLE_POLLS gleichen Werten.
        raw = jumper_sample();
        if (raw == last_raw) { if (same < JUMPER_STABLE_POLLS) same++; }
        else { same = 1; last_raw = raw; }
        if (same >= JUMPER_STABLE_POLLS && raw != s_jumper) {
            s_jumper = raw;
            ESP_LOGI(TAG, "Jumper GPIO%d %s", RFNETHM_WIFI_JUMPER_GPIO,
                     raw ? "gesteckt (GND)" : "offen");
        }

        bool want = s_jumper || s_switch;
        xSemaphoreTake(s_mux, portMAX_DELAY);
        if (want && !s_running && !s_stack_failed) {
            wifi_on(s_jumper ? "Jumper" : "WebUI-Schalter");
        } else if (!want && s_running) {
            wifi_off(s_stack_ready ? "C6 bleibt bis zum Neustart initialisiert" : "");
        }

        // Captive-AP: an ohne Zugangsdaten, aus nach erfolgreicher Verbindung.
        if (s_running && !s_ssid[0]) {
            ap_start();
        } else if (s_ap && s_up &&
                   (uint32_t)(esp_timer_get_time() / 1000) - s_up_since_ms >= AP_LINGER_MS) {
            ap_stop("mit dem WLAN verbunden");
        }

        // Verbindung halten (Backoff 5 s → 60 s).
        if (s_running && s_sta_started && s_ssid[0] && !s_up) {
            uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
            bool now_req = atomic_exchange(&s_reconnect_now, false);
            if (now_req) backoff_ms = BACKOFF_MIN_MS;
            if (now_req || now - last_attempt_ms >= backoff_ms) {
                wifi_ap_record_t ap;
                if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
                    esp_err_t err = esp_wifi_connect();
                    ESP_LOGI(TAG, "connect SSID='%s': %s", s_ssid, esp_err_to_name(err));
                    s_state = WB_CONNECTING;
                }
                last_attempt_ms = now;
                if (!now_req && backoff_ms < BACKOFF_MAX_MS) backoff_ms *= 2;
                if (backoff_ms > BACKOFF_MAX_MS) backoff_ms = BACKOFF_MAX_MS;
            }
        }
        if (s_up) backoff_ms = BACKOFF_MIN_MS;
        xSemaphoreGive(s_mux);

        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(POLL_MS));
    }
}

void wifi_backup_init(const char *hostname)
{
    snprintf(s_host, sizeof(s_host), "%s", hostname ? hostname : "");
    // "rfnethm-B65E" → "RFNetHM B65E" (gleiches Schema wie der S3-AP)
    const char *dash = strrchr(s_host, '-');
    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "RFNetHM %s", dash ? dash + 1 : "P4");
    load_creds();
    s_switch = load_switch();
    jumper_gpio_init();
    s_eg  = xEventGroupCreate();
    s_mux = xSemaphoreCreateMutex();
    if (!s_eg || !s_mux ||
        xTaskCreate(wifi_backup_task, "wifi_bkp", 4096, NULL, 4, &s_task) != pdPASS) {
        ESP_LOGE(TAG, "WLAN-Reserve: Task-Anlage fehlgeschlagen");
        s_state = WB_FAILED;
    }
}

// ─── Getter ─────────────────────────────────────────────────────────────

bool wifi_backup_jumper(void)     { return s_jumper; }
bool wifi_backup_switch(void)     { return s_switch; }
bool wifi_backup_enabled(void)    { return s_jumper || s_switch; }
bool wifi_backup_connected(void)  { return s_up; }
bool wifi_backup_ap_active(void)  { return s_ap; }
const char *wifi_backup_ap_ssid(void) { return s_ap_ssid; }
const char *wifi_backup_ip(void)  { return s_ip; }
const char *wifi_backup_ssid(void){ return s_ssid; }

const char *wifi_backup_state(void)
{
    switch ((wb_state_t)s_state) {
    case WB_OFF:        return "aus";
    case WB_STARTING:   return "startet";
    case WB_NO_CREDS:   return s_ap ? "Captive-AP" : "keine Zugangsdaten";
    case WB_CONNECTING: return "verbindet";
    case WB_CONNECTED:  return "verbunden";
    case WB_FAILED:     return "Fehler (C6)";
    }
    return "?";
}

// ─── Schalter und Zugangsdaten ──────────────────────────────────────────

esp_err_t wifi_backup_set_switch(bool on)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NET_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_u8(h, NET_NVS_EN, on ? 1 : 0);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return err;
    s_switch = on;
    ESP_LOGI(TAG, "WebUI-Schalter WLAN-Reserve: %s%s", on ? "an" : "aus",
             (!on && s_jumper) ? " (Jumper hält WLAN an)" : "");
    if (s_task) xTaskNotifyGive(s_task);
    return ESP_OK;
}

esp_err_t wifi_backup_persist_creds(const char *ssid, const char *psk)
{
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NET_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, NET_NVS_SSID, ssid);
    if (err == ESP_OK) err = nvs_set_str(h, NET_NVS_PASS, psk ? psk : "");
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return err;

    xSemaphoreTake(s_mux, portMAX_DELAY);
    snprintf(s_ssid, sizeof(s_ssid), "%s", ssid);
    snprintf(s_pass, sizeof(s_pass), "%s", psk ? psk : "");
    if (s_running) {
        // Sofort übernehmen: alte Verbindung trennen, neue Konfiguration setzen.
        esp_wifi_disconnect();
        apply_sta_config();
        s_state = WB_CONNECTING;
        s_reconnect_now = true;
    }
    xSemaphoreGive(s_mux);
    ESP_LOGI(TAG, "Zugangsdaten gespeichert: SSID='%s'%s", ssid,
             s_running ? " — verbinde" : "");
    if (s_task) xTaskNotifyGive(s_task);
    return ESP_OK;
}

esp_err_t wifi_backup_clear_creds(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NET_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    nvs_erase_key(h, NET_NVS_SSID);
    nvs_erase_key(h, NET_NVS_PASS);
    err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return err;

    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_ssid[0] = s_pass[0] = 0;
    if (s_running) {
        esp_wifi_disconnect();
        apply_sta_config();
        s_state = WB_NO_CREDS;
    }
    xSemaphoreGive(s_mux);
    ESP_LOGW(TAG, "Zugangsdaten gelöscht%s", s_running ? " — Captive-AP startet" : "");
    if (s_task) xTaskNotifyGive(s_task);
    return ESP_OK;
}

bool wifi_backup_has_creds(void) { return s_ssid[0] != 0; }

esp_err_t wifi_backup_scan(net_scan_entry_t *out, size_t cap, size_t *got)
{
    if (got) *got = 0;
    if (!s_running || !s_sta_started || !s_eg) return ESP_ERR_INVALID_STATE;
    xEventGroupClearBits(s_eg, BIT_SCAN_DONE);
    wifi_scan_config_t sc = { 0 };
    sc.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    sc.scan_time.active.min = 100;
    sc.scan_time.active.max = 250;
    esp_err_t err = esp_wifi_scan_start(&sc, false);
    if (err != ESP_OK) return err;
    EventBits_t b = xEventGroupWaitBits(s_eg, BIT_SCAN_DONE, pdTRUE, pdFALSE, pdMS_TO_TICKS(8000));
    if (!(b & BIT_SCAN_DONE)) { esp_wifi_scan_stop(); return ESP_ERR_TIMEOUT; }
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    if (!n || !cap || !out) return ESP_OK;
    uint16_t fetch = n > cap ? (uint16_t)cap : n;
    wifi_ap_record_t *recs = calloc(fetch, sizeof(*recs));
    if (!recs) return ESP_ERR_NO_MEM;
    err = esp_wifi_scan_get_ap_records(&fetch, recs);
    if (err == ESP_OK) {
        for (size_t i = 0; i < fetch; i++) {
            strlcpy(out[i].ssid, (char *)recs[i].ssid, sizeof(out[i].ssid));
            out[i].rssi     = recs[i].rssi;
            out[i].channel  = recs[i].primary;
            out[i].authmode = (uint8_t)recs[i].authmode;
        }
        if (got) *got = fetch;
    }
    free(recs);
    return err;
}
