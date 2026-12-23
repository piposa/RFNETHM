// SPDX-License-Identifier: GPL-2.0-or-later
#include "speaker.h"
#include "oled.h"
#include "diagnostics.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"

#define ES8311_ADDR  0x18
#define I2C_WAIT_MS  50
#define TICK_MS      500
#define CHUNK        320            // 20 ms
#define NVS_NS       "rfn_audio"
#define NVS_KEY      "cfg"

static const char *TAG = "speaker";

typedef struct {
    bool     tones, gong, quiet;            // Alarmtöne, CCU-Gong, Nachtruhe an
    uint8_t  tones_volume, gong_volume;     // 1–100 %
    uint8_t  repeat_min;                    // Alarm wiederholen, 0 = nie
    uint16_t quiet_from, quiet_to;          // Minuten seit Mitternacht
} speaker_cfg_t;

typedef struct { tone_id_t id; uint8_t repeat; bool forced; } request_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static speaker_cfg_t s_cfg = {
    .tones = true, .gong = true, .quiet = false, .tones_volume = 40, .gong_volume = 50,
    .repeat_min = 0, .quiet_from = 22 * 60, .quiet_to = 7 * 60,
};
static i2c_master_dev_handle_t s_codec;
static i2s_chan_handle_t s_tx;
static QueueHandle_t s_queue;       // NULL = kein Codec
static bool s_sntp;

static speaker_cfg_t get_cfg(void)
{
    portENTER_CRITICAL(&s_mux);
    speaker_cfg_t c = s_cfg;
    portEXIT_CRITICAL(&s_mux);
    return c;
}

// ───── ES8311 ───────────────────────────────────────────────────────────
static esp_err_t write_regs(const uint8_t (*r)[2], size_t n)
{
    for (size_t i = 0; i < n; i++)
        ESP_RETURN_ON_ERROR(i2c_master_transmit(s_codec, r[i], 2, I2C_WAIT_MS), TAG,
                            "ES8311 Register 0x%02x", r[i][0]);
    return ESP_OK;
}

// Werte wie im Espressif-Treiber (esp_codec_dev) für 16 kHz, MCLK 256×, I2S 16 Bit.
static esp_err_t codec_on(void)
{
    static const uint8_t regs[][2] = {
        {0x44, 0x08}, {0x44, 0x08},     // Störfestigkeit; der erste Zugriff kann verloren gehen
        {0x01, 0x30}, {0x02, 0x00}, {0x03, 0x10}, {0x16, 0x24}, {0x04, 0x20}, {0x05, 0x00},
        {0x0B, 0x00}, {0x0C, 0x00}, {0x10, 0x1F}, {0x11, 0x7F}, {0x00, 0x80}, {0x01, 0x3F},
        {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF}, {0x13, 0x10}, {0x1B, 0x0A}, {0x1C, 0x6A},
        {0x09, 0x0C}, {0x0A, 0x4C},     // DAC-Eingang an, Mikrofonausgang stumm
        {0x17, 0xBF}, {0x0E, 0x02}, {0x12, 0x00}, {0x14, 0x1A}, {0x0D, 0x01}, {0x15, 0x40},
        {0x37, 0x08}, {0x45, 0x00}, {0x32, 0xB8}, {0x31, 0x00},   // -3,5 dB, Ton an
    };
    return write_regs(regs, sizeof(regs) / sizeof(regs[0]));
}

static void codec_off(void)
{
    static const uint8_t regs[][2] = {
        {0x32, 0x00}, {0x17, 0x00}, {0x0E, 0xFF}, {0x12, 0x02}, {0x14, 0x00}, {0x0D, 0xFA},
        {0x15, 0x00}, {0x02, 0x10}, {0x00, 0x00}, {0x00, 0x1F}, {0x01, 0x30}, {0x01, 0x00},
        {0x45, 0x00}, {0x0D, 0xFC}, {0x02, 0x00},
    };
    write_regs(regs, sizeof(regs) / sizeof(regs[0]));
}

static esp_err_t i2s_init(void)
{
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    cc.auto_clear = true;
    cc.dma_desc_num = 8;
    cc.dma_frame_num = CHUNK;       // 160 ms Vorrat: der Funk-Task hat Vorrang
    ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, &s_tx, NULL), TAG, "I2S-Kanal");
    i2s_std_config_t sc = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(TONE_RATE),      // MCLK 256×
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = RFNETHM_I2S_MCLK_GPIO, .bclk = RFNETHM_I2S_BCLK_GPIO,
            .ws   = RFNETHM_I2S_WS_GPIO,   .dout = RFNETHM_I2S_DOUT_GPIO,
            .din  = I2S_GPIO_UNUSED,
        },
    };
    esp_err_t err = i2s_channel_init_std_mode(s_tx, &sc);
    if (err != ESP_OK) { i2s_del_channel(s_tx); s_tx = NULL; }
    return err;
}

static bool ota_running(void)
{
    rf_led_status_t h; uint32_t age;
    diagnostics_health(&h, &age);
    return h.state == RF_LED_OTA;
}

static esp_err_t send_chunk(const int16_t *mono, size_t n)
{
    static int16_t stereo[2 * CHUNK];
    for (size_t i = 0; i < n; i++) stereo[2 * i] = stereo[2 * i + 1] = mono ? mono[i] : 0;
    size_t done;
    return i2s_channel_write(s_tx, stereo, n * 2 * sizeof(int16_t), &done, 1000);
}

static void play(const request_t *r)
{
    static int16_t buf[CHUNK];
    esp_err_t err = i2s_channel_enable(s_tx);
    if (err == ESP_OK) err = codec_on();
    if (err == ESP_OK) {
        for (int i = 0; i < 3 && err == ESP_OK; i++) err = send_chunk(NULL, CHUNK);
        gpio_set_level(RFNETHM_AMP_GPIO, 1);
        for (int i = 0; i < 3 && err == ESP_OK; i++) err = send_chunk(NULL, CHUNK);
        for (unsigned k = 0; k < r->repeat && err == ESP_OK; k++) {
            tone_player_t p;
            tone_start(&p, r->id);
            while (err == ESP_OK) {
                // Lautstärke wirkt sofort; Ausschalten bricht den Ton ab.
                speaker_cfg_t c = get_cfg();
                bool gong = tone_is_gong(r->id);
                if (ota_running() || (!r->forced && !(gong ? c.gong : c.tones))) goto end;
                size_t n = tone_fill(&p, buf, CHUNK, gong ? c.gong_volume : c.tones_volume);
                if (!n) break;
                err = send_chunk(buf, n);
            }
            for (int i = 0; i < 15 && err == ESP_OK && k + 1 < r->repeat; i++) err = send_chunk(NULL, CHUNK);
        }
end:
        // DMA-Vorrat ausspielen, bevor der Verstärker abschaltet.
        for (int i = 0; i < 9 && err == ESP_OK; i++) err = send_chunk(NULL, CHUNK);
    }
    gpio_set_level(RFNETHM_AMP_GPIO, 0);
    codec_off();
    i2s_channel_disable(s_tx);
    if (err != ESP_OK) ESP_LOGW(TAG, "Ton '%s': %s", tone_name(r->id), esp_err_to_name(err));
}

// ───── Uhrzeit und Nachtruhe ────────────────────────────────────────────
// Minuten seit Mitternacht oder -1, solange die Uhr nicht gestellt ist.
static int minute_of_day(void)
{
    time_t t = time(NULL);
    struct tm tm;
    if (t < 1700000000 || !localtime_r(&t, &tm)) return -1;
    return tm.tm_hour * 60 + tm.tm_min;
}
static bool quiet_active(const speaker_cfg_t *c)
{
    int now = minute_of_day();
    return c->quiet && now >= 0 && quiet_now(c->quiet_from, c->quiet_to, (unsigned)now);
}

static void speaker_task(void *arg)
{
    (void)arg;
    alarm_state_t alarm = {0};
    while (true) {
        request_t r;
        if (xQueueReceive(s_queue, &r, pdMS_TO_TICKS(TICK_MS)) == pdTRUE) play(&r);
        speaker_cfg_t c = get_cfg();
        alarm_input_t in = { .ms = (uint32_t)(esp_timer_get_time() / 1000),
                             .allowed = c.tones && !quiet_active(&c),
                             .repeat_ms = c.repeat_min * 60000u };
        uint32_t age;
        diagnostics_health(&in.health, &age);
        // Der Zeitserver wird nur gefragt, wenn die Nachtruhe ihn braucht.
        if (c.quiet && !s_sntp && in.health.state != RF_LED_BOOT) {
            esp_sntp_config_t sc = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            s_sntp = true;
            esp_err_t err = esp_netif_sntp_init(&sc);
            if (err != ESP_OK) ESP_LOGW(TAG, "Zeitserver: %s", esp_err_to_name(err));
        }
        tone_id_t id = alarm_step(&alarm, &in);
        if (id != TONE_NONE) {
            ESP_LOGI(TAG, "Alarmton '%s'", tone_name(id));
            play(&(request_t){ .id = id, .repeat = 1 });
        }
    }
}

// ───── Einstellungen ────────────────────────────────────────────────────
static bool valid(const speaker_cfg_t *c)
{
    return c->tones_volume >= 1 && c->tones_volume <= 100 && c->gong_volume >= 1 && c->gong_volume <= 100 &&
           c->repeat_min <= 240 && c->quiet_from < 1440 && c->quiet_to < 1440;
}

static void load_cfg(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    uint16_t v[8];
    size_t n = sizeof(v);
    if (nvs_get_blob(h, NVS_KEY, v, &n) == ESP_OK && n == sizeof(v)) {
        speaker_cfg_t c = { v[0] != 0, v[1] != 0, v[2] != 0, (uint8_t)v[3], (uint8_t)v[4],
                            (uint8_t)v[5], v[6], v[7] };
        if (valid(&c)) s_cfg = c;
    }
    nvs_close(h);
}

static esp_err_t save_cfg(const speaker_cfg_t *c)
{
    const uint16_t v[8] = { c->tones, c->gong, c->quiet, c->tones_volume, c->gong_volume,
                            c->repeat_min, c->quiet_from, c->quiet_to };
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, NVS_KEY, v, sizeof(v));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

char *speaker_settings_json(void)
{
    speaker_cfg_t c = get_cfg();
    char now[6] = "";
    int m = minute_of_day();
    if (m >= 0) snprintf(now, sizeof(now), "%02u:%02u", (unsigned)m / 60 % 24, (unsigned)m % 60);
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    cJSON_AddBoolToObject(o, "tones", c.tones);
    cJSON_AddBoolToObject(o, "gong", c.gong);
    cJSON_AddNumberToObject(o, "tones_volume", c.tones_volume);
    cJSON_AddNumberToObject(o, "gong_volume", c.gong_volume);
    cJSON_AddNumberToObject(o, "repeat_min", c.repeat_min);
    cJSON_AddBoolToObject(o, "quiet", c.quiet);
    cJSON_AddNumberToObject(o, "quiet_from", c.quiet_from);
    cJSON_AddNumberToObject(o, "quiet_to", c.quiet_to);
    cJSON_AddBoolToObject(o, "quiet_active", quiet_active(&c));
    cJSON_AddStringToObject(o, "time", now);        // "" = Uhr nicht gestellt
    cJSON_AddStringToObject(o, "status", s_queue ? "es8311@0x18" : "none");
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
static bool read_int(const cJSON *o, const char *key, int min, int max, int *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!v) return true;
    if (!cJSON_IsNumber(v) || v->valuedouble < min || v->valuedouble > max) return false;
    *out = (int)v->valuedouble;
    return true;
}

// Nur vom HTTP-Server-Task aufgerufen, daher kein Wettlauf zweier Schreiber.
esp_err_t speaker_settings_apply(const char *json)
{
    cJSON *o = cJSON_Parse(json);
    speaker_cfg_t c = get_cfg();
    int tv = c.tones_volume, gv = c.gong_volume, rep = c.repeat_min, from = c.quiet_from, to = c.quiet_to;
    bool save = true;
    bool ok = cJSON_IsObject(o) &&
              read_bool(o, "tones", &c.tones) && read_bool(o, "gong", &c.gong) &&
              read_bool(o, "quiet", &c.quiet) && read_bool(o, "save", &save) &&
              read_int(o, "tones_volume", 1, 100, &tv) && read_int(o, "gong_volume", 1, 100, &gv) &&
              read_int(o, "repeat_min", 0, 240, &rep) &&
              read_int(o, "quiet_from", 0, 1439, &from) && read_int(o, "quiet_to", 0, 1439, &to);
    cJSON_Delete(o);
    if (!ok) return ESP_ERR_INVALID_ARG;
    c.tones_volume = (uint8_t)tv;
    c.gong_volume  = (uint8_t)gv;
    c.repeat_min   = (uint8_t)rep;
    c.quiet_from   = (uint16_t)from;
    c.quiet_to     = (uint16_t)to;
    portENTER_CRITICAL(&s_mux);
    s_cfg = c;
    portEXIT_CRITICAL(&s_mux);
    return save ? save_cfg(&c) : ESP_OK;
}

// ───── Aufrufe von außen ────────────────────────────────────────────────
static speaker_result_t enqueue(request_t r)
{
    if (!s_queue) return SPEAKER_NO_CODEC;
    return xQueueSend(s_queue, &r, 0) == pdTRUE ? SPEAKER_PLAYED : SPEAKER_BUSY;
}
speaker_result_t speaker_gong(tone_id_t id, unsigned repeat, bool night)
{
    speaker_cfg_t c = get_cfg();
    if (!s_queue) return SPEAKER_NO_CODEC;
    if (!c.gong) return SPEAKER_DISABLED;
    if (!night && quiet_active(&c)) return SPEAKER_QUIET;
    return enqueue((request_t){ .id = id, .repeat = (uint8_t)repeat });
}
speaker_result_t speaker_test(tone_id_t id)
{
    return enqueue((request_t){ .id = id, .repeat = 1, .forced = true });
}
const char *speaker_result_name(speaker_result_t r)
{
    static const char *const names[] = { "played", "disabled", "quiet", "busy", "no_codec" };
    return names[r];
}

void speaker_init(void)
{
    // Verstärker zuerst aus, sonst rauscht oder knackt er.
    gpio_reset_pin(RFNETHM_AMP_GPIO);
    gpio_set_direction(RFNETHM_AMP_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(RFNETHM_AMP_GPIO, 0);
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    load_cfg();

    i2c_master_bus_handle_t bus = oled_i2c_bus();
    if (!bus || i2c_master_probe(bus, ES8311_ADDR, I2C_WAIT_MS) != ESP_OK) {
        ESP_LOGW(TAG, "ES8311 nicht gefunden, kein Ton");
        return;
    }
    i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = ES8311_ADDR, .scl_speed_hz = 100000,
    };
    if (i2c_master_bus_add_device(bus, &dc, &s_codec) != ESP_OK || i2s_init() != ESP_OK) {
        ESP_LOGW(TAG, "Audio-Start fehlgeschlagen, kein Ton");
        return;
    }
    codec_off();
    QueueHandle_t q = xQueueCreate(4, sizeof(request_t));
    if (!q) return;
    s_queue = q;
    // Niedrigste Priorität: der Funkverkehr hat immer Vorrang.
    if (xTaskCreate(speaker_task, "speaker", 4096, NULL, 1, NULL) != pdPASS) {
        s_queue = NULL;
        vQueueDelete(q);
        ESP_LOGW(TAG, "Task-Anlage fehlgeschlagen, kein Ton");
        return;
    }
    ESP_LOGI(TAG, "ES8311 bereit");
}
