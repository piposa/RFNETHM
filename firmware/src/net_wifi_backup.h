// SPDX-License-Identifier: GPL-2.0-or-later
//
// net_wifi_backup.h — WLAN-Reserve des Waveshare ESP32-P4-NANO.
//
// Der P4 hat kein eigenes WLAN; der onboard ESP32-C6 liefert es über SDIO
// (esp_hosted + esp_wifi_remote).  Ethernet bleibt der Hauptweg, WLAN ist nur
// eine Reserve und ab Werk AUS.
//
// Eingeschaltet ist sie, wenn
//     Jumper RFNETHM_WIFI_JUMPER_GPIO → GND gesteckt   ODER
//     der WebUI-Schalter an ist (im NVS gespeichert, Default aus).
// Der Jumper wird zur Laufzeit abgefragt (alle 500 ms, Änderung gilt nach 1 s
// stabil); der Schalter wirkt sofort.  Steckt der Jumper, ist WLAN zwangsweise
// an und der Schalter kann es nicht ausschalten.
//
// Ausschalten stoppt das WLAN (Funk des C6 aus).  Der C6 bleibt danach bis
// zum nächsten Neustart initialisiert; ist beim Booten weder Jumper noch
// Schalter gesetzt, wird er gar nicht angesprochen.
//
// Läuft WLAN, sind Ethernet und WLAN parallel aktiv; die Default-Route bleibt
// auf Ethernet (niedrigere route_prio für WLAN), solange Ethernet eine Adresse
// hat.  Die Zugangsdaten liegen im selben NVS-Namespace wie beim S3
// (`rfnethm`, `wifi_ssid`/`wifi_pass`).

#ifndef RFNETHM_NET_WIFI_BACKUP_H
#define RFNETHM_NET_WIFI_BACKUP_H

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "net.h"

#ifdef __cplusplus
extern "C" {
#endif

// Startet den Überwachungs-Task (Jumper, Schalter, Verbindung).  Muss nach
// nvs_flash_init(), esp_netif_init() und esp_event_loop_create_default()
// laufen.  Blockiert den Boot nicht, auch wenn der C6 nicht antwortet.
void wifi_backup_init(const char *hostname);

bool        wifi_backup_jumper(void);      // Jumper aktuell gesteckt
bool        wifi_backup_switch(void);      // WebUI-Schalter (NVS)
bool        wifi_backup_enabled(void);     // Jumper ODER Schalter
bool        wifi_backup_connected(void);   // STA verbunden und IPv4 vorhanden
const char *wifi_backup_ip(void);          // "0.0.0.0" wenn keine Adresse
const char *wifi_backup_ssid(void);        // gespeicherte SSID oder ""
const char *wifi_backup_state(void);       // Kurzstatus für WebUI/Log
bool        wifi_backup_ap_active(void);   // Captive-AP läuft (WLAN an, keine Zugangsdaten)
const char *wifi_backup_ap_ssid(void);     // "RFNetHM XXXX"

// Schalter setzen und im NVS speichern; wirkt sofort.
esp_err_t wifi_backup_set_switch(bool on);

// Zugangsdaten speichern; läuft WLAN, werden sie sofort übernommen.
esp_err_t wifi_backup_persist_creds(const char *ssid, const char *psk);
esp_err_t wifi_backup_clear_creds(void);
bool      wifi_backup_has_creds(void);

// Ethernet-IPv4 oder "" ohne Adresse (net_ethernet.c).
const char *net_eth_ip(void);
// Ethernet in lwIPs netif-Liste nach vorn (Vorrang im lokalen Subnetz).
void net_eth_route_first(void);

// ESP_ERR_INVALID_STATE, solange WLAN aus ist.
esp_err_t wifi_backup_scan(net_scan_entry_t *out, size_t cap, size_t *got);

#ifdef __cplusplus
}
#endif

#endif // RFNETHM_NET_WIFI_BACKUP_H
