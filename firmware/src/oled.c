// SPDX-License-Identifier: GPL-2.0-or-later
#include "oled.h"
#include "oled_view.h"
#include "version.h"
#include "diagnostics.h"
#include "net.h"
#include "net_wifi_backup.h"
#include "sink_hbrfeth.h"
#include "sink_hmuartlgw_legacy.h"
#include "sink_tcp.h"
#include "source_uart.h"
#include "source_usb.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#define FRAME_MS     250
#define SEARCH_MS    10000
#define I2C_HZ       400000
#define I2C_WAIT_MS  50
#define MAX_FAILURES 3
#define PREVIEW_MS   3000
#define NVS_NS       "rfn_oled"
#define NVS_KEY      "cfg"

static const char *TAG = "oled";
static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static atomic_int s_addr;           // 0 = kein Display
static atomic_int s_ota_percent;
static TaskHandle_t s_task;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;   // s_cfg, s_preview*
static oled_settings_t s_cfg = OLED_SETTINGS_DEFAULT;
static uint8_t  s_preview;          // Helligkeit, die der Regler gerade zeigt
static uint32_t s_preview_end;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static oled_settings_t get_cfg(void)
{
    portENTER_CRITICAL(&s_mux);
    oled_settings_t c = s_cfg;
    portEXIT_CRITICAL(&s_mux);
    return c;
}

static esp_err_t send_commands(const uint8_t *cmd, size_t n)
{
    uint8_t b[32] = { 0x00 };       // Control-Byte: nur Kommandos
    if (n >= sizeof(b)) return ESP_ERR_INVALID_SIZE;
    memcpy(b + 1, cmd, n);
    return i2c_master_transmit(s_dev, b, n + 1, I2C_WAIT_MS);
}

static esp_err_t panel_start(void)
{
    static const uint8_t init[] = {
        0xAE, 0xD5, 0x80, 0xA8, OLED_H - 1, 0xD3, 0x00, 0x40,
        0x8D, 0x14,                 // Ladungspumpe an
        0x20, 0x00,                 // Adressierung horizontal
        0xDA, 0x02,                 // COM-Pins für 32 Zeilen
        0xA4, 0xA6,
    };
    return send_commands(init, sizeof(init));
}

static esp_err_t send_frame(const uint8_t *fb)
{
    static const uint8_t window[] = { 0x21, 0, OLED_W - 1, 0x22, 0, OLED_H / 8 - 1 };
    esp_err_t err = send_commands(window, sizeof(window));
    uint8_t b[1 + OLED_W];
    b[0] = 0x40;                    // Control-Byte: Bilddaten
    for (int page = 0; err == ESP_OK && page < OLED_H / 8; page++) {
        memcpy(b + 1, fb + page * OLED_W, OLED_W);
        err = i2c_master_transmit(s_dev, b, sizeof(b), I2C_WAIT_MS);
    }
    return err;
}

static bool search(void)
{
    static const uint8_t addrs[] = { 0x3C, 0x3D };
    for (size_t i = 0; i < sizeof(addrs); i++) {
        if (i2c_master_probe(s_bus, addrs[i], I2C_WAIT_MS) != ESP_OK) continue;
        i2c_device_config_t dc = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address  = addrs[i],
            .scl_speed_hz    = I2C_HZ,
        };
        if (i2c_master_bus_add_device(s_bus, &dc, &s_dev) != ESP_OK) return false;
        if (panel_start() == ESP_OK) {
            s_addr = addrs[i];
            ESP_LOGI(TAG, "SSD1306 128x32 an 0x%02x gefunden", addrs[i]);
            return true;
        }
        i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
    return false;
}

static void collect(oled_model_t *m)
{
    memset(m, 0, sizeof(*m));
    uint32_t ccu_age;
    diagnostics_health(&m->health, &ccu_age);
    m->ccu_lost_s  = ccu_age / 1000;
    m->ms          = (uint32_t)(esp_timer_get_time() / 1000);
    m->uptime_s    = (uint32_t)(esp_timer_get_time() / 1000000);
    m->ota_percent = s_ota_percent;
    snprintf(m->version, sizeof(m->version), "%s", FW_VERSION_STRING);
    // Vor DIAG_RUNNING sind Netz, Sinks und Quellen noch nicht initialisiert.
    if (m->health.state == RF_LED_BOOT) return;

    m->net_up = net_is_connected();
    m->eth    = net_eth_ip()[0] != 0;
    m->wifi   = wifi_backup_connected();
    m->ap     = wifi_backup_ap_active();
    snprintf(m->host, sizeof(m->host), "%s", net_hostname());
    snprintf(m->ap_ssid, sizeof(m->ap_ssid), "%s", wifi_backup_ap_ssid());

    source_usb_stats_t  us; source_usb_get_stats(&us);
    source_uart_stats_t ut; source_uart_get_stats(&ut);
    bool stick    = us.stick_connected && us.boot_done;
    m->stick      = us.stick_connected;
    m->radio_uart = !stick && ut.boot_done;
    m->radio      = stick || ut.boot_done;
    m->duty_raw   = us.duty_cycle_raw;
    m->carrier_raw = us.carrier_sense_raw;

    sink_hbrfeth_stats_t hb;          sink_hbrfeth_get_stats(&hb);
    sink_tcp_stats_t tcp;             sink_tcp_get_stats(&tcp);
    sink_hmuartlgw_legacy_stats_t lg; sink_hmuartlgw_legacy_get_stats(&lg);
    m->ccu = hb.started_clients > 0 || tcp.active_clients > 0 || lg.active_clients > 0;

    // Die Adresse, die die CCU benutzt; ohne CCU der aktive Netzweg.
    uint32_t ip = sink_hbrfeth_ccu_local_ip();
    if (!ip) ip = sink_hmuartlgw_legacy_ccu_local_ip();
    if (ip) {
        struct in_addr a = { .s_addr = ip };
        inet_ntoa_r(a, m->ip, sizeof(m->ip));
    } else {
        snprintf(m->ip, sizeof(m->ip), "%s", net_ip_str());
    }
}

// Aktuelle Helligkeit; während ein Regler bewegt wird, dessen Wert.
static uint8_t current_level(const oled_settings_t *cfg, const oled_model_t *m)
{
    portENTER_CRITICAL(&s_mux);
    uint8_t  preview = s_preview;
    uint32_t end     = s_preview_end;
    portEXIT_CRITICAL(&s_mux);
    if (preview && cfg->enabled && cfg->on && (int32_t)(end - now_ms()) > 0) return preview;
    return oled_level(cfg, &m->health);
}

// Läuft, bis das Display nicht mehr antwortet oder abgeschaltet wird.
static void show(void)
{
    static uint8_t fb[OLED_FB_SIZE], shown[OLED_FB_SIZE];
    static oled_model_t m;
    const uint8_t off = 0xAE, on = 0xAF;
    int  level = 0, rotate = -1, failures = 0;     // level 0: Panel ist aus
    bool redraw = true;
    while (failures < MAX_FAILURES) {
        oled_settings_t cfg = get_cfg();
        if (!cfg.enabled) { send_commands(&off, 1); return; }
        collect(&m);
        int want = current_level(&cfg, &m);
        esp_err_t err = ESP_OK;
        if (want == 0) {
            if (level != 0) err = send_commands(&off, 1);
            if (err == ESP_OK) { level = 0; redraw = true; }
        } else {
            if (cfg.rotate != rotate) {
                // Spaltenrichtung gilt nur für neue Bilddaten: neu zeichnen.
                const uint8_t dir[] = { cfg.rotate ? 0xA0 : 0xA1, cfg.rotate ? 0xC0 : 0xC8 };
                err = send_commands(dir, sizeof(dir));
                if (err == ESP_OK) { rotate = cfg.rotate; redraw = true; }
            }
            if (err == ESP_OK && want != level) {
                uint8_t dim[OLED_DIM_LEN];
                oled_dim_commands((uint8_t)want, dim);
                err = send_commands(dim, sizeof(dim));
            }
            oled_render(&m, fb);
            if (err == ESP_OK && (redraw || memcmp(fb, shown, sizeof(fb)))) {
                err = send_frame(fb);
                if (err == ESP_OK) { memcpy(shown, fb, sizeof(fb)); redraw = false; }
            }
            // Erst mit gültigem Bild einschalten.
            if (err == ESP_OK && level == 0) err = send_commands(&on, 1);
            if (err == ESP_OK) level = want;
        }
        failures = err == ESP_OK ? 0 : failures + 1;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FRAME_MS));
    }
    ESP_LOGW(TAG, "Display antwortet nicht mehr, suche neu");
}

static void oled_task(void *arg)
{
    (void)arg;
    bool parked = false;
    while (true) {
        // Auch abgeschaltet einmal suchen: nach einem Neustart könnte das
        // Display noch das alte Bild zeigen, search() schaltet es dunkel.
        if (!parked && search()) {
            show();
            s_addr = 0;
            i2c_master_bus_rm_device(s_dev);
            s_dev = NULL;
        }
        parked = !get_cfg().enabled;
        ulTaskNotifyTake(pdTRUE, parked ? portMAX_DELAY : pdMS_TO_TICKS(SEARCH_MS));
        if (get_cfg().enabled) parked = false;
    }
}

static bool valid(const oled_settings_t *c)
{
    return c->bright_on >= 1 && c->bright_on <= 100 &&
           c->bright_standby >= 1 && c->bright_standby <= 100;
}

static void load_cfg(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t b[6];
    size_t n = sizeof(b);
    if (nvs_get_blob(h, NVS_KEY, b, &n) == ESP_OK && n == sizeof(b)) {
        oled_settings_t c = { b[0] != 0, b[1] != 0, b[2] != 0, b[3] != 0, b[4], b[5] };
        if (valid(&c)) s_cfg = c;
    }
    nvs_close(h);
}

static esp_err_t save_cfg(const oled_settings_t *c)
{
    const uint8_t b[6] = { c->enabled, c->on, c->screensaver, c->rotate, c->bright_on, c->bright_standby };
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, NVS_KEY, b, sizeof(b));   // unveränderte Werte schreibt NVS nicht
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

char *oled_settings_json(void)
{
    oled_settings_t c = get_cfg();
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    cJSON_AddBoolToObject(o, "enabled", c.enabled);
    cJSON_AddBoolToObject(o, "on", c.on);
    cJSON_AddBoolToObject(o, "screensaver", c.screensaver);
    cJSON_AddBoolToObject(o, "rotate", c.rotate);
    cJSON_AddNumberToObject(o, "bright_on", c.bright_on);
    cJSON_AddNumberToObject(o, "bright_standby", c.bright_standby);
    cJSON_AddStringToObject(o, "status", oled_status());
    char *out = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return out;
}

static bool read_bool(const cJSON *o, const char *key, bool *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!v) return true;
    if (!cJSON_IsBool(v)) return false;
    *out = cJSON_IsTrue(v);
    return true;
}

static bool read_percent(const cJSON *o, const char *key, uint8_t *out, uint8_t *preview)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!v) return true;
    if (!cJSON_IsNumber(v) || v->valuedouble < 1 || v->valuedouble > 100) return false;
    *out = *preview = (uint8_t)v->valuedouble;
    return true;
}

// Nur vom HTTP-Server-Task aufgerufen, daher kein Wettlauf zweier Schreiber.
esp_err_t oled_settings_apply(const char *json)
{
    cJSON *o = cJSON_Parse(json);
    oled_settings_t c = get_cfg();
    uint8_t preview = 0;
    bool save = true;
    bool ok = cJSON_IsObject(o) &&
              read_bool(o, "enabled", &c.enabled) && read_bool(o, "on", &c.on) &&
              read_bool(o, "screensaver", &c.screensaver) && read_bool(o, "rotate", &c.rotate) &&
              read_percent(o, "bright_on", &c.bright_on, &preview) &&
              read_percent(o, "bright_standby", &c.bright_standby, &preview) &&
              read_bool(o, "save", &save);
    cJSON_Delete(o);
    if (!ok) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s_mux);
    s_cfg = c;
    s_preview = preview;            // jede andere Änderung beendet die Vorschau
    s_preview_end = now_ms() + PREVIEW_MS;
    portEXIT_CRITICAL(&s_mux);
    if (s_task) xTaskNotifyGive(s_task);
    return save ? save_cfg(&c) : ESP_OK;
}

void oled_init(void)
{
    load_cfg();
    i2c_master_bus_config_t bc = {
        .i2c_port          = -1,
        .sda_io_num        = RFNETHM_OLED_SDA_GPIO,
        .scl_io_num        = RFNETHM_OLED_SCL_GPIO,
        .clk_source        = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bc, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "I2C-Bus: %s, kein Display", esp_err_to_name(err));
        return;
    }
    // Der Treiber meldet jede erfolglose Suche als Fehler; das füllte das Log.
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
    // Niedrigste Priorität: der Funkverkehr hat immer Vorrang.
    if (xTaskCreate(oled_task, "oled", 4096, NULL, 1, &s_task) != pdPASS)
        ESP_LOGW(TAG, "Task-Anlage fehlgeschlagen, kein Display");
}

i2c_master_bus_handle_t oled_i2c_bus(void) { return s_bus; }

void oled_ota_progress(int percent) { s_ota_percent = percent; }

const char *oled_status(void)
{
    static const char *const names[] = { "none", "ssd1306@0x3c", "ssd1306@0x3d" };
    int a = s_addr;
    if (!a && !get_cfg().enabled) return "disabled";
    return names[a == 0x3C ? 1 : a == 0x3D ? 2 : 0];
}
