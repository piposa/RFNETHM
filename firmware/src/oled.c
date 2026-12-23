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
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define FRAME_MS     250
#define SEARCH_MS    10000
#define I2C_HZ       400000
#define I2C_WAIT_MS  50
#define MAX_FAILURES 3

static const char *TAG = "oled";
static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static atomic_int s_addr;           // 0 = kein Display
static atomic_int s_ota_percent;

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
#ifdef RFNETHM_OLED_ROTATE180
        0xA0, 0xC0,
#else
        0xA1, 0xC8,
#endif
        0xDA, 0x02,                 // COM-Pins für 32 Zeilen
        0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6,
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

static void oled_task(void *arg)
{
    (void)arg;
    static uint8_t fb[OLED_FB_SIZE], shown[OLED_FB_SIZE];
    static oled_model_t m;
    while (true) {
        while (!search()) vTaskDelay(pdMS_TO_TICKS(SEARCH_MS));
        bool first = true;
        int  contrast = -1, failures = 0;
        while (failures < MAX_FAILURES) {
            collect(&m);
            oled_render(&m, fb);
            esp_err_t err = ESP_OK;
            int want = oled_contrast(&m);
            if (want != contrast) {
                const uint8_t c[] = { 0x81, (uint8_t)want };
                err = send_commands(c, sizeof(c));
                if (err == ESP_OK) contrast = want;
            }
            if (err == ESP_OK && (first || memcmp(fb, shown, sizeof(fb)))) {
                err = send_frame(fb);
                if (err == ESP_OK) memcpy(shown, fb, sizeof(fb));
                if (err == ESP_OK && first) {
                    const uint8_t on = 0xAF;    // erst mit gültigem Bild einschalten
                    err = send_commands(&on, 1);
                    first = err != ESP_OK;
                }
            }
            failures = err == ESP_OK ? 0 : failures + 1;
            vTaskDelay(pdMS_TO_TICKS(FRAME_MS));
        }
        ESP_LOGW(TAG, "Display antwortet nicht mehr, suche neu");
        s_addr = 0;
        i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
}

void oled_init(void)
{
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
    if (xTaskCreate(oled_task, "oled", 4096, NULL, 1, NULL) != pdPASS)
        ESP_LOGW(TAG, "Task-Anlage fehlgeschlagen, kein Display");
}

void oled_ota_progress(int percent) { s_ota_percent = percent; }

const char *oled_status(void)
{
    static const char *const names[] = { "none", "ssd1306@0x3c", "ssd1306@0x3d" };
    int a = s_addr;
    return names[a == 0x3C ? 1 : a == 0x3D ? 2 : 0];
}
