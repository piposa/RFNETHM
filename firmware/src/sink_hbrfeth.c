// SPDX-License-Identifier: GPL-2.0-or-later
//
// HB-RF-ETH-UDP-Listener — C-Port aus CULFW32
// (firmware/components/transport_hbrfeth_udp/src/hbrfeth_listener.cpp).
// Inhaltlich identisch, nur ohne C++-shared_ptr/std::array.

#include "sink_hbrfeth.h"
#include "bridge.h"
#include "hmu_frame.h"
#include "carrier_override.h"
#include "net.h"
#include "source_uart.h"
#include "hm_led.h"
#include "runtime_monitor.h"
#include "diagnostics.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include <string.h>
#include <errno.h>

static const char *TAG = "sink-hb";
static carrier_override_t s_carrier_filter;

#define T_CONNECT     0
#define T_DISCONNECT  1
#define T_KEEPALIVE   2
#define T_LED         3
#define T_RESET       4
#define T_STARTCONN   5
#define T_STOPCONN    6
#define T_FRAME       7

#define KA_TIMEOUT_US      5000000ULL
#define KA_OUT_PERIOD_US   1000000ULL

typedef struct {
    bool      connected;
    bool      started;
    uint32_t  ip;          // network-byte-order
    uint16_t  port;        // host-byte-order
    uint8_t   endpoint_id; // V2 reconnect tracking
    uint8_t   tx_counter;  // our outgoing counter
    int64_t   last_rx_us;
    bool      inherited;   // slot took over an evicted same-IP session
#ifdef RFNETHM_WIFI_JUMPER_GPIO
    uint32_t  local_ip;    // P4-NANO: lokale Ziel-IP der CCU (network-byte-order)
#endif
} hb_client_t;

static struct {
    sink_t                self;
    uint16_t              port;
    int                   sock;
    SemaphoreHandle_t     mtx;
    hb_client_t           clients[SINK_HBRFETH_MAX_CLIENTS];
    sink_hbrfeth_stats_t  stats;
    bool                  started_flag;
} S;

// ───── Helpers ──────────────────────────────────────────────────────────

static void client_disconnect(hb_client_t *c);
static void on_rx_unfiltered(sink_t *self, const uint8_t *data, size_t len);

static hb_client_t *find(uint32_t ip, uint16_t port)
{
    for (int i = 0; i < SINK_HBRFETH_MAX_CLIENTS; i++) {
        if (S.clients[i].connected && S.clients[i].ip == ip && S.clients[i].port == port) {
            return &S.clients[i];
        }
    }
    return NULL;
}

static hb_client_t *find_or_create(uint32_t ip, uint16_t port)
{
    hb_client_t *c = find(ip, port);
    if (c) return c;

    // Same-IP-Eviction: A.R.s hb_rf_eth.ko macht beim try_connect jedesmal
    // einen frischen sock_create_kern, also kommt jeder Retry mit neuem
    // ephemeren Source-Port.  Ohne diese Eviction füllen 4 Retry-Bursts
    // sofort alle SLOTS, neue CONNECTs werden abgelehnt, der Kernel
    // hängt im "Timeout occured while connecting"-Loop.  Beobachtet
    // 2026-05-07 nach OTA-Reboot.
    //
    // Session-Vererbung: Der Kernel macht den Reconnect aus seinem
    // Receiver-Thread heraus, ohne /dev/raw-uart zu schliessen.  Er
    // schickt danach KEIN neues StartConn (cmd=5) -- das kommt nur beim
    // ersten open().  Wer hier den Slot mit started=false neu anlegt,
    // verwirft ab dann jedes Modul-Frame still (tx_dropped_not_started),
    // waehrend TX Richtung Modul weiter funktioniert: CCU sieht
    // "Duty cycle response timeout", alle Geraete "Geraetekommunikation
    // gestoert".  Beobachtet 2026-10-17 bis 2026-10-20 auf OpenCCU.
    // A.R.s HB-RF-ETH-Firmware behaelt _connectionStarted beim
    // Reconnect ebenfalls bei (rawuartudplistener.cpp, case 0 / V2).
    bool    inherited       = false;
    bool    inherit_started = false;
    uint8_t inherit_ep      = 1;
    for (int i = 0; i < SINK_HBRFETH_MAX_CLIENTS; i++) {
        if (S.clients[i].connected && S.clients[i].ip == ip) {
            inherited       = true;
            inherit_started = S.clients[i].started;
            inherit_ep      = S.clients[i].endpoint_id;
            client_disconnect(&S.clients[i]);
        }
    }

    for (int i = 0; i < SINK_HBRFETH_MAX_CLIENTS; i++) {
        if (!S.clients[i].connected) {
            memset(&S.clients[i], 0, sizeof(S.clients[i]));
            S.clients[i].ip            = ip;
            S.clients[i].port          = port;
            S.clients[i].endpoint_id   = inherit_ep;
            S.clients[i].started       = inherit_started;
            S.clients[i].inherited     = inherited;
            S.clients[i].last_rx_us    = esp_timer_get_time();
            return &S.clients[i];
        }
    }
    return NULL;   // all slots taken
}

static void client_disconnect(hb_client_t *c)
{
    if (!c->connected) return;
    memset(c, 0, sizeof(*c));
    S.stats.active_clients--;
    S.stats.total_disconnects++;
}

// Lokale Anzeige auf der RPI-RF-MOD-LED.  Referenz (A.R.s HB-RF-ETH-
// Firmware, rawuartudplistener.cpp): gelb bei CONNECT, aus bei DISCONNECT,
// rot bei Keepalive-Timeout, danach exakt das, was der Host per Typ 3
// schickt.  Wir verfeinern das um den StartConn-Zustand:
//   kein Client            → aus; nach Keepalive-Timeout rot
//   Client ohne StartConn  → gelb (rot+grün): Link steht, Frames ruhen
//   Client mit StartConn   → grün: Frames fliessen
// Sobald die CCU selbst einen Zustand gesetzt hat (src == HOST), lassen
// wir ihn in Ruhe.  Nur "alle Clients weg" greift weiterhin, wie in der
// Referenz.  hb_rf_eth.ko schickt den Zustand beim Reconnect NICHT erneut
// (gpio_value geht nur bei Änderung raus) — deshalb setzt der V2-Resume
// unten den zuletzt bekannten CCU-Zustand selbst wieder
// (hm_led_resume_host(), auch über unseren eigenen Neustart hinweg).
// Caller hält S.mtx.
static void led_local_update_locked(bool after_timeout)
{
    int n_conn = 0, n_started = 0;
    for (int i = 0; i < SINK_HBRFETH_MAX_CLIENTS; i++) {
        if (!S.clients[i].connected) continue;
        n_conn++;
        if (S.clients[i].started) n_started++;
    }
    if (n_conn == 0) {
        hm_led_set(after_timeout, false, false, HM_LED_SRC_LOCAL);
        return;
    }
    hm_led_state_t ls;
    hm_led_get_state(&ls);
    if (ls.src == HM_LED_SRC_HOST || ls.hold) return;   // Test-Hold hat Vorrang
    hm_led_set(n_started == 0, true, false, HM_LED_SRC_LOCAL);
}

// Build [type, cnt, payload, crc-be] and sendto().  Reiner I/O-Helper —
// kein Mutex-Take, kein State-Mutate; Caller liefert cnt explizit.
// MSG_DONTWAIT: UDP-sendto kann bei voller TX-Queue blockieren; wir wollen
// das in keinem Pfad (on_rx-Fanout, keepalive im esp_timer-Task, in-mutex
// CONNECT-Reply).
static void emit_typed(uint32_t ip, uint16_t port, uint8_t type, uint8_t cnt,
                       const uint8_t *payload, size_t plen)
{
    uint8_t buf[1500];
    if (plen + 4 > sizeof(buf)) return;
    buf[0] = type;
    buf[1] = cnt;
    if (plen) memcpy(buf + 2, payload, plen);
    uint16_t crc = hmu_crc16(buf, 2 + plen);
    buf[2 + plen]     = (uint8_t)((crc >> 8) & 0xff);
    buf[2 + plen + 1] = (uint8_t)( crc       & 0xff);

    struct sockaddr_in dst = {
        .sin_family      = AF_INET,
        .sin_addr.s_addr = ip,
        .sin_port        = htons(port),
    };
    ssize_t w = sendto(S.sock, buf, plen + 4, MSG_DONTWAIT,
                       (struct sockaddr *)&dst, sizeof(dst));
    if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        S.stats.tx_dropped_eagain++;
    }
}

// In-mutex Variant: nimmt den counter aus clients[].  Caller MUSS mtx
// halten.  Wird nur noch aus handle_packet (CONNECT-Reply) gerufen, wo
// der Mutex ohnehin gehalten ist.
static void send_typed_locked(uint32_t ip, uint16_t port, uint8_t type,
                              const uint8_t *payload, size_t plen,
                              const uint8_t *cnt_override)
{
    uint8_t cnt;
    if (cnt_override) {
        cnt = *cnt_override;
    } else {
        hb_client_t *c = find(ip, port);
        cnt = c ? c->tx_counter++ : 0;
    }
    emit_typed(ip, port, type, cnt, payload, plen);
}

// ───── Packet handling ──────────────────────────────────────────────────

static void handle_packet(const uint8_t *data, size_t len, uint32_t ip, uint16_t port)
{
    if (len < 4) return;
    uint16_t crc_calc = hmu_crc16(data, len - 2);
    uint16_t crc_recv = ((uint16_t)data[len - 2] << 8) | data[len - 1];
    if (crc_calc != crc_recv) {
        S.stats.bad_crc++;
        ESP_LOGW(TAG, "bad CRC from %d.%d.%d.%d:%u (calc %04x recv %04x)",
                 (int)((ip      ) & 0xff), (int)((ip >>  8) & 0xff),
                 (int)((ip >> 16) & 0xff), (int)((ip >> 24) & 0xff),
                 port, crc_calc, crc_recv);
        return;
    }

    uint8_t       type    = data[0];
    uint8_t       cnt     = data[1];   // mutable for counter_override
    const uint8_t *payload = data + 2;
    size_t        plen    = len - 4;

    xSemaphoreTake(S.mtx, portMAX_DELAY);

    hb_client_t *c = (type == T_CONNECT) ? find_or_create(ip, port)
                                         : find(ip, port);
    if (!c) {
        // Non-CONNECT from unknown client → ignore (matches HB-RF-ETH source).
        if (type == T_CONNECT) {
            // find_or_create returned NULL → all slots full
            ESP_LOGW(TAG, "all client slots taken — reject CONNECT");
        }
        xSemaphoreGive(S.mtx);
        return;
    }
    c->last_rx_us = esp_timer_get_time();

    switch (type) {
    case T_CONNECT: {
        bool fresh_record = !c->connected;   // Slot kam eben aus find_or_create
        if (fresh_record) {
            c->connected = true;
            S.stats.active_clients++;
            S.stats.total_connects++;
        }
        if (plen == 1 && payload[0] == 1) {
            // V1: reply [status=1, mirror_cnt]
            c->started = false;
            c->endpoint_id += 2;
            hm_led_forget_host();   // neue Session, alter CCU-Zustand gilt nicht
            uint8_t resp[2] = { 1, cnt };
            send_typed_locked(ip, port, T_CONNECT, resp, 2, NULL);
            ESP_LOGI(TAG, "V1 CONNECT from %d.%d.%d.%d:%u (ep_id=%u)",
                     (int)((ip      )&0xff), (int)((ip >>  8)&0xff),
                     (int)((ip >> 16)&0xff), (int)((ip >> 24)&0xff),
                     port, c->endpoint_id);
        } else if (plen == 2 && payload[0] == 2) {
            // V2: reply [status=2, mirror_cnt, server_ep_id]
            //
            // Semantik des V2-CONNECT (aus hb_rf_eth.ko-Verhalten):
            //   client_ep == 0  → erste Verbindung, Server wählt ep_id.
            //   client_ep != 0  → Kernel meldet sich mit dem in der
            //                     vorherigen Session zugewiesenen ep_id
            //                     zurück (z.B. nach unserem Reboot).
            //                     Wir adoptieren seinen Wert; Session
            //                     fühlt sich für den Kernel kontinuierlich
            //                     an.  Frühere Logik hat den Mismatch
            //                     verworfen → Endlos-Reconnect-Loop weil
            //                     find_or_create() den Slot frisch mit
            //                     ep_id=1 startet, der Kernel aber seinen
            //                     gespeicherten Wert (z.B. 3) immer wieder
            //                     schickt.  Verifiziert 2026-05-07 mit
            //                     v0.12 nach OTA-Reboot: ~1.6 Hz cycle.
            uint8_t client_ep = payload[1];
            if (client_ep == 0) {
                c->endpoint_id += 2;
                c->started = false;
                // Erste Verbindung dieses Kernel-Treibers (z.B. neu
                // geladen): dessen LED-Sicht beginnt bei "aus", ein
                // gemerkter CCU-Zustand gehört zur alten Session.
                hm_led_forget_host();
            } else {
                c->endpoint_id = client_ep;   // adopt + resume
                // started NICHT anfassen: Reconnect = laufende Session,
                // der Kernel schickt kein neues StartConn.  Hat dieser
                // ESP keine Vorgaenger-Session (frisch gebootet, z.B.
                // nach OTA/Stromausfall), ist /dev/raw-uart kernelseitig
                // trotzdem offen -> als gestartet annehmen, sonst bleibt
                // der RX-Pfad bis zum naechsten CCU-Neustart tot.
                if (fresh_record && !c->inherited) {
                    c->started = true;
                    ESP_LOGW(TAG, "V2 resume into fresh session - assuming StartConn");
                }
                // Kernel-Sicht der Modul-LED ist unverändert, er schickt
                // sie aber nicht neu: letzten CCU-Zustand wieder setzen,
                // bevor led_local_update_locked() eine lokale Farbe wählt.
                hm_led_resume_host();
            }
            uint8_t resp[3] = { 2, cnt, c->endpoint_id };
            send_typed_locked(ip, port, T_CONNECT, resp, 3, NULL);
            ESP_LOGI(TAG, "V2 CONNECT from %d.%d.%d.%d:%u (ep_id=%u%s)",
                     (int)((ip      )&0xff), (int)((ip >>  8)&0xff),
                     (int)((ip >> 16)&0xff), (int)((ip >> 24)&0xff),
                     port, c->endpoint_id,
                     client_ep == 0 ? "" : " resume");
        }
        led_local_update_locked(false);
        break;
    }
    case T_DISCONNECT:
        ESP_LOGI(TAG, "DISCONNECT from client");
        client_disconnect(c);
        led_local_update_locked(false);
        break;
    case T_KEEPALIVE:
        // last_rx_us already updated above
        break;
    case T_LED:
        // Typ 3: ein Byte, Bit0 rot, Bit1 grün, Bit2 blau.  Kommt vom
        // hb_rf_eth.ko, sobald die CCU /sys/class/leds/rpi_rf_mod:*
        // beschreibt (rpi_rf_mod_led.ko → hb-rf-eth-gpio-Chip → cmd 3).
        // Ab jetzt hat der Host das Sagen über die Modul-LED, siehe
        // led_local_update_locked().  Referenz prüft die Länge genauso.
        if (plen != 1) {
            ESP_LOGW(TAG, "LED packet with bad length %u (expected 1)",
                     (unsigned)plen);
            break;
        }
        S.stats.led_cmds++;
        hm_led_set_bits(payload[0], HM_LED_SRC_HOST);
        break;
    case T_RESET:
        // cmd=4 = piVCCU-Standard-Primitive (siehe
        // refs/piVCCU/hb_rf_eth.c::hb_rf_eth_send_reset).  Reiner
        // Hardware-Pulse, KEINE Application-Layer-Semantik.
        //
        // Wichtig: cmd=4 wird in piVCCU bei JEDEM connect() automatisch
        // geschickt — also auch bei normalen Container-Starts ohne
        // Flash-Intent.  Wir dürfen daher hier NICHT flash_lock setzen
        // (würde jeden normalen Container-Start 5 Min im flash-Modus
        // sticken; user-Argument 2026-05-08).
        //
        // Wie beim Original-HB-RF-ETH ist cmd=4 ein Reset-Puls auf dem
        // Modul; OpenCCU (detect_radio_module, hmip-copro-update,
        // multimacd/rfd) bringt das Modul danach selbst vom Bootloader in
        // die App.  Die UART-Source bleibt dabei an der Bridge.  Nur wenn
        // das Modul seit dem ESP-Start noch nie erkannt wurde, läuft der
        // volle BL→App-Boot-Probe.  Asynchron, damit dieser rx_task die
        // Keepalives weiter beantwortet.
        //
        // Auf USB-Source ist cmd=4 ein Noop (HmIP-RFUSB-Stick hat keinen
        // am ESP32 schaltbaren RST-Pin, siehe pcb_basics_must_have).
        {
            esp_err_t r = source_uart_recover_after_hbrfeth_reset();
            if (r == ESP_OK) {
                ESP_LOGW(TAG, "T_RESET (cmd=4): UART reset scheduled");
            } else {
                ESP_LOGW(TAG, "T_RESET (cmd=4): UART reset scheduling → %s "
                              "(kein UART-Modul gesteckt? USB-only-Setup?)",
                         esp_err_to_name(r));
            }
        }
        break;
    case T_STARTCONN:
        c->started = true;
        ESP_LOGI(TAG, "StartConn — frames will now flow");
        led_local_update_locked(false);
        break;
    case T_STOPCONN:
        c->started = false;
        ESP_LOGI(TAG, "StopConn — frames suspended");
        led_local_update_locked(false);
        break;
    case T_FRAME: {
        // Forward raw 0xfd-bytes to the source (USB stick).
        // Release mutex first — bridge_tx_to_source may block in
        // cdc_acm_host_data_tx_blocking().
        S.stats.rx_frames_from_clients++;
        xSemaphoreGive(S.mtx);
        carrier_override_observe_tx(&s_carrier_filter, payload, plen);
        bridge_tx_to_source(&S.self, payload, plen);
        return;  // mtx already released
    }
    default:
        S.stats.unknown_type++;
        ESP_LOGW(TAG, "unknown type=%u", type);
        break;
    }

    xSemaphoreGive(S.mtx);
}

// ───── Tasks ────────────────────────────────────────────────────────────

static void rx_task(void *arg)
{
    (void)arg;

    while (!net_is_connected()) vTaskDelay(pdMS_TO_TICKS(500));

    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) {
        ESP_LOGE(TAG, "socket failed errno=%d", errno);
        vTaskDelete(NULL);
        return;
    }
    struct sockaddr_in addr = {
        .sin_family      = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port        = htons(S.port),
    };
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "bind(:%u) errno=%d", S.port, errno);
        close(s);
        vTaskDelete(NULL);
        return;
    }
    S.sock = s;
    S.started_flag = true;
    ESP_LOGI(TAG, "HB-RF-ETH UDP-listener bound on :%u", S.port);

    uint8_t buf[1500];
    struct sockaddr_in src;
    socklen_t srclen;
#ifdef RFNETHM_WIFI_JUMPER_GPIO
    // P4-NANO: Ziel-IP jedes Pakets mitlesen (Ethernet oder WLAN).
    int one = 1;
    if (setsockopt(s, IPPROTO_IP, IP_PKTINFO, &one, sizeof(one)) < 0)
        ESP_LOGW(TAG, "IP_PKTINFO errno=%d", errno);
    union { struct cmsghdr h; uint8_t b[CMSG_SPACE(sizeof(struct in_pktinfo))]; } cbuf;
#endif
    while (1) {
        srclen = sizeof(src);
#ifdef RFNETHM_WIFI_JUMPER_GPIO
        struct iovec iov = { .iov_base = buf, .iov_len = sizeof(buf) };
        struct msghdr msg = {
            .msg_name = &src, .msg_namelen = srclen,
            .msg_iov = &iov, .msg_iovlen = 1,
            .msg_control = &cbuf, .msg_controllen = sizeof(cbuf),
        };
        int n = recvmsg(s, &msg, 0);
#else
        int n = recvfrom(s, buf, sizeof(buf), 0, (struct sockaddr *)&src, &srclen);
#endif
        if (n < 0) {
            if (errno == EINTR) continue;
            ESP_LOGW(TAG, "recvfrom errno=%d", errno);
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        handle_packet(buf, (size_t)n, src.sin_addr.s_addr, ntohs(src.sin_port));
#ifdef RFNETHM_WIFI_JUMPER_GPIO
        uint32_t dst_ip = 0;
        for (struct cmsghdr *cm = CMSG_FIRSTHDR(&msg); cm; cm = CMSG_NXTHDR(&msg, cm)) {
            if (cm->cmsg_level == IPPROTO_IP && cm->cmsg_type == IP_PKTINFO) {
                struct in_pktinfo pi;
                memcpy(&pi, CMSG_DATA(cm), sizeof(pi));
                dst_ip = pi.ipi_addr.s_addr;
            }
        }
        if (dst_ip) {
            xSemaphoreTake(S.mtx, portMAX_DELAY);
            hb_client_t *c = find(src.sin_addr.s_addr, ntohs(src.sin_port));
            if (c) c->local_ip = dst_ip;
            xSemaphoreGive(S.mtx);
        }
#endif
    }
}

static void keepalive_tick(void *arg)
{
    (void)arg;
    if (!S.started_flag) return;
    int64_t now = esp_timer_get_time();

    // Own task: never block the shared ESP timer service.
    // Snapshot der KA-fälligen Clients unter Mutex, dann sendto ohne
    // Mutex über emit_typed (MSG_DONTWAIT).
    struct { uint32_t ip; uint16_t port; uint8_t cnt; } snap[SINK_HBRFETH_MAX_CLIENTS];
    int  nsnap     = 0;
    bool timed_out = false;

    if(xSemaphoreTake(S.mtx,pdMS_TO_TICKS(10))!=pdTRUE){runtime_monitor_keepalive_skip();return;}
    for (int i = 0; i < SINK_HBRFETH_MAX_CLIENTS; i++) {
        hb_client_t *c = &S.clients[i];
        if (!c->connected) continue;
        if ((uint64_t)(now - c->last_rx_us) > KA_TIMEOUT_US) {
            ESP_LOGW(TAG, "keepalive timeout for %d.%d.%d.%d:%u",
                     (int)((c->ip      )&0xff), (int)((c->ip >>  8)&0xff),
                     (int)((c->ip >> 16)&0xff), (int)((c->ip >> 24)&0xff),
                     c->port);
            S.stats.keepalive_timeouts++;
            client_disconnect(c);
            timed_out = true;
            continue;
        }
        snap[nsnap].ip   = c->ip;
        snap[nsnap].port = c->port;
        snap[nsnap].cnt  = c->tx_counter++;
        nsnap++;
    }
    if (timed_out) led_local_update_locked(true);
    xSemaphoreGive(S.mtx);

    for (int i = 0; i < nsnap; i++) {
        emit_typed(snap[i].ip, snap[i].port, T_KEEPALIVE, snap[i].cnt, NULL, 0);
    }

}

static void keepalive_task(void *arg)
{
    (void)arg;runtime_monitor_watch(RT_HB_KEEPALIVE);
    while(true){keepalive_tick(NULL);runtime_monitor_progress(RT_HB_KEEPALIVE);vTaskDelay(pdMS_TO_TICKS(1000));}
}

// ───── sink_t-Hooks ─────────────────────────────────────────────────────

// USB-Source hat RX-Bytes geliefert → für jeden „started" Client als
// Type-7-Frame raussenden.  Bytes sind die rohen 0xfd-HMUARTLGW-Frames
// die das hb_rf_eth-Kernel-Modul direkt erwartet.
static void on_rx_unfiltered(sink_t *self, const uint8_t *data, size_t len)
{
    (void)self;
    if (!data || !len) return;

    // Snapshot der TX-Empfänger unter Mutex (auch tx_counter-Inkrement),
    // dann emit_typed ohne Mutex — sonst stallt ein langsamer sendto
    // (lwIP-TX-Queue) andere Bridge-Tasks (z.B. den Source-Supervisor)
    // beim Versuch S.mtx zu nehmen.
    struct { uint32_t ip; uint16_t port; uint8_t cnt; } snap[SINK_HBRFETH_MAX_CLIENTS];
    int nsnap = 0;

    xSemaphoreTake(S.mtx, portMAX_DELAY);
    for (int i = 0; i < SINK_HBRFETH_MAX_CLIENTS; i++) {
        hb_client_t *c = &S.clients[i];
        if (!c->connected) continue;
        if (!c->started) {
            S.stats.tx_dropped_not_started++;
            continue;
        }
        snap[nsnap].ip   = c->ip;
        snap[nsnap].port = c->port;
        snap[nsnap].cnt  = c->tx_counter++;
        nsnap++;
        S.stats.tx_frames_to_clients++;
    }
    xSemaphoreGive(S.mtx);

    for (int i = 0; i < nsnap; i++) {
        emit_typed(snap[i].ip, snap[i].port, T_FRAME, snap[i].cnt, data, len);
    }
}

static void emit_filtered(void *ctx, const uint8_t *data, size_t len)
{
    on_rx_unfiltered((sink_t *)ctx, data, len);
}

static void on_rx(sink_t *self, const uint8_t *data, size_t len)
{
    carrier_override_rx(&s_carrier_filter, data, len, emit_filtered, self);
}

static const char *describe(sink_t *s)
{
    (void)s;
    static char buf[48];
    snprintf(buf, sizeof(buf), "HB-RF-ETH UDP :%u (%d/%d clients)",
             S.port, S.stats.active_clients, SINK_HBRFETH_MAX_CLIENTS);
    return buf;
}

static esp_err_t op_start(sink_t *s)
{
    (void)s;
    // Stack 6 KB — rx_task hat einen 1500-Byte-Buffer auf dem Stack plus
    // den lwIP-Pfad durch recvfrom() (eigene Stack-Tiefe).  4 KB reicht
    // nicht (Stack-Overflow bei eingehendem CONNECT, gemessen 2026-05-07).
    xTaskCreate(rx_task, "hb_rx", 6144, NULL, 4, NULL);

    if(xTaskCreate(keepalive_task,"hb_keepalive",4096,NULL,4,NULL)!=pdPASS){
        diagnostics_fault(3,ESP_ERR_NO_MEM);return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static const struct sink_ops s_ops = {
    .on_source_rx = on_rx,
    .start        = op_start,
    .stop         = NULL,
    .describe     = describe,
};

sink_t *sink_hbrfeth_init(uint16_t port)
{
    memset(&S, 0, sizeof(S));
    S.port = port ? port : SINK_HBRFETH_DEFAULT_PORT;
    S.sock = -1;
    S.mtx  = xSemaphoreCreateMutex();
    S.self.ops = &s_ops;
    carrier_override_init(&s_carrier_filter);
    if (RFNETHM_CARRIER_SENSE_OVERRIDE >= 0)
        ESP_LOGW(TAG, "TEST MODE: Carrier Sense to CCU forced to %d percent", RFNETHM_CARRIER_SENSE_OVERRIDE);
    return &S.self;
}

#ifdef RFNETHM_WIFI_JUMPER_GPIO
uint32_t sink_hbrfeth_ccu_local_ip(void)
{
    uint32_t ip = 0;
    if (!S.mtx) return 0;
    xSemaphoreTake(S.mtx, portMAX_DELAY);
    for (int i = 0; i < SINK_HBRFETH_MAX_CLIENTS && !ip; i++)
        if (S.clients[i].connected) ip = S.clients[i].local_ip;
    xSemaphoreGive(S.mtx);
    return ip;
}
#endif

void sink_hbrfeth_get_stats(sink_hbrfeth_stats_t *out)
{
    if (!out) return;
    xSemaphoreTake(S.mtx, portMAX_DELAY);
    *out = S.stats;
    out->port = S.port;
    out->started_clients=0;
    for(int i=0;i<SINK_HBRFETH_MAX_CLIENTS;i++)
        if(S.clients[i].connected && S.clients[i].started)out->started_clients++;
    out->carrier_override = RFNETHM_CARRIER_SENSE_OVERRIDE;
    out->carrier_events_rewritten = atomic_load(&s_carrier_filter.events_rewritten);
    out->carrier_replies_rewritten = atomic_load(&s_carrier_filter.replies_rewritten);
    xSemaphoreGive(S.mtx);
}
