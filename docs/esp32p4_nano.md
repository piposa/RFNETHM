# RFNETHM auf dem Waveshare ESP32-P4-NANO

Dritte Zielplattform neben dem ESP32-S3 (`rfnethm`) und der
DEV-KIT-Vorlage (`docs/esp32p4_port.md`). Der P4-NANO verbindet den
**HmIP-RFUSB-Stick am USB-A-Port** über **Ethernet (RJ45)** mit der CCU.
WLAN über den onboard ESP32-C6 ist nur eine Reserve und standardmäßig aus.

Getestet mit: ESP32-P4 Chip-Revision v3.1, 16 MB Flash, 32 MB PSRAM,
ESP-IDF 5.5.6 (pioarduino 55.03.313).

## Was läuft

| Funktion | Stand |
| --- | --- |
| Ethernet (IP101, DHCP, mDNS `rfnethm-XXXX.local`) | getestet |
| WebUI, HB-RF-ETH (UDP 3008), raw-UART (TCP 2329), HMUARTLGW (TCP 2330) | Dienste laufen, WebUI getestet |
| HmIP-RFUSB am USB-A-OTG-Port (High-Speed-Peripheral) | getestet: Erkennung, CP210x-Init, `DualCoPro_App`, Frames |
| Betrieb mit der CCU (HB-RF-ETH) | getestet: verbunden, keine Abbrüche |
| WLAN-Reserve über ESP32-C6 (Jumper oder WebUI-Schalter) | getestet: Ein/Aus zur Laufzeit, Verbindung, CCU bleibt auf Ethernet; C6-Firmware 2.13.1 |
| RPI-RF-MOD als UART-Fallback | vorgesehen, Pins vorläufig, nicht verdrahtet |
| Board-Diagnose-LED (WS2812 beim S3) | gibt es auf dem NANO nicht; Status nur in WebUI und `/api/diagnostics` |

Der USB-Stick hat Vorrang; das RPI-RF-MOD springt nur ein, wenn kein Stick
bereit ist (gleiche Politik wie beim S3).

## Anschlüsse

| Anschluss | Verwendung |
| --- | --- |
| USB-C | Strom, Flashen, Konsole (CH343P an UART0 = GPIO37/38, 115200 Baud) |
| USB-A | HmIP-RFUSB. VBUS ist fest eingeschaltet, es gibt keinen Power-Reset per GPIO |
| RJ45 | Netzwerk |

### Header-GPIOs (Firmware-Belegung)

Die Werte stehen in `firmware/src/CMakeLists.txt` im Block
`RFNETHM_BOARD STREQUAL "p4nano"`.

| Funktion | GPIO | Hinweis |
| --- | --- | --- |
| WLAN-Reserve-Jumper | 46 | interner Pull-up; Jumper nach GND = WLAN an (zur Laufzeit) |
| Statusdisplay SDA / SCL | 7 / 8 | I2C-Bus des Boards; optional, siehe [Statusdisplay](#statusdisplay-optional) |
| Lautsprecher (ES8311) MCLK / BCLK / WS / DOUT | 13 / 12 / 10 / 9 | auf dem Board verdrahtet, siehe [Lautsprecher](#lautsprecher) |
| Verstärker ein | 53 | auf dem Board verdrahtet, HIGH nur solange ein Ton spielt |
| RPI-RF-MOD UART TX (P4 → Modul) | 20 | vorläufig |
| RPI-RF-MOD UART RX (Modul → P4) | 21 | vorläufig, interner Pull-up |
| RPI-RF-MOD Reset (aktiv HIGH) | 22 | vorläufig |
| RPI-RF-MOD LED rot / grün / blau | 23 / 5 / 4 | vorläufig |
| HM-MOD-RPI-PCB Reset | – | nicht vorhanden (`-1`) |

GPIO37/38 sind die Konsole und bleiben frei. GPIO14–19 und 54 gehören zum
ESP32-C6 (SDIO und Reset), die Ethernet-Pins (28–31, 34, 35, 49–52) sind
belegt.

Offener Punkt: Ohne angeschlossenes Modul meldet die UART-Quelle trotz
Pull-up auf GPIO21 `uart present=true`. Das wird mit den endgültigen Pins
geprüft. Weil USB Vorrang hat, stört es den Betrieb nicht.

## Statusdisplay (optional)

OLED 0,91 Zoll, 128x32, SSD1306, I2C. Ohne Display startet und läuft die
Firmware unverändert; sie sucht es alle 10 s an Adresse 0x3C und 0x3D.
Mit und ohne Display am NANO getestet (Adresse 0x3C).

| Display | P4-NANO, Leiste an der Lautsprecher-Seite |
| --- | --- |
| VCC | Pin 1 (3V3, nicht 5 V: die Pull-ups des Moduls hängen an VCC) |
| SDA | Pin 3 (GPIO7) |
| SCL | Pin 5 (GPIO8) |
| GND | Pin 6 |

Das PoE-Modul sitzt über der anderen Leiste, beides passt zusammen. Den
Stecker nur stromlos anschließen.

- **Oben:** `ETH`, `WIFI`/`AP`, `STICK` (oder `RFMOD`), `CCU`. Gefülltes Feld =
  verbunden, nur Schrift = fehlt. Der blinkende Punkt zeigt, dass die Firmware
  läuft.
- **Mitte:** IP-Adresse (die der CCU, sonst die des aktiven Netzwegs) oder die
  wichtigste Meldung.
- **Unten:** Duty Cycle und Carrier Sense. Alle 10 s erscheinen für 3 s
  Gerätename, Version und Laufzeit.
- **Fehler** 1–5 (Stick, Netz, CCU, Funk-Timeouts, System) haben dieselben
  Nummern wie `blink_code` in `/api/diagnostics`; der Balken oben blinkt.
  Fehlt der Stick länger als 15 s, ist das hier Fehler 1 (`KEIN STICK`),
  während `/api/diagnostics` weiter `usb_wait` meldet.
- Eigene Anzeigen für Start, Captive-AP und Firmware-Update.
- Der Inhalt wandert alle 3 Minuten um einen Pixel gegen Einbrennen.

Einstellungen in der WebUI unter **Settings** (gelten sofort, im NVS
gespeichert) oder per `GET`/`POST /api/display`; beim `POST` genügen die
geänderten Felder, `"save":false` übernimmt ohne zu speichern:

| Feld | Vorgabe | Bedeutung |
| --- | --- | --- |
| `enabled` | `true` | Display verwenden; `false` = nicht ansprechen, nicht suchen |
| `on` | `true` | Anzeige; `false` = immer dunkel, auch bei Fehlern |
| `screensaver` | `false` | dunkel, nur bei Fehlern 1–5 an |
| `rotate` | `false` | um 180° gedreht |
| `bright_standby` | 10 | Helligkeit 1–100 % im Normalbetrieb |
| `bright_on` | 60 | Helligkeit 1–100 % bei Start, Warten, Update und Fehlern |

`/api/diagnostics` meldet unter `display` die gefundene Adresse, `none`
oder `disabled`. Layout:
`firmware/src/oled_view.c` (Host-Test `tests/test_oled_view.c`), Treiber:
`firmware/src/oled.c`.

## Lautsprecher

Alarmtöne und Gong über den Audio-Chip ES8311 des Boards (I2C 0x18, gleicher
Bus wie das Display). Ob ein Lautsprecher angesteckt ist, kann die Firmware
nicht erkennen.

**Alarmtöne:** Stick weg oder defekt, Netz weg, CCU weg, und ein Ton, wenn alles
wieder läuft. Ein Fehler wird erst gemeldet, wenn er ansteht (Netz nach 60 s,
CCU nach gut 10 s, fehlender Stick nach knapp 20 s). Nach einem
Start bleibt das Gerät still, bis Stick und CCU einmal verbunden waren.

**Gong** für CCU-Programme (Aktion „Skript“):

```
system.Exec("wget -q -O /dev/null 'http://<IP>/api/gong?sound=dingdong'");
```

| Parameter | Werte |
| --- | --- |
| `sound` | `dingdong` (Vorgabe), `gong`, `hinweis`, `alarm` |
| `repeat` | 1–10 |
| `night` | `1` = auch in der Nachtruhe |

Die Antwort nennt das Ergebnis: `played`, `disabled`, `quiet`, `busy` (vier Töne
warten schon) oder `no_codec`. Ist ein Zugriffs-Token gesetzt, muss der Aufruf
den Header `X-Auth-Token` mitschicken.

Einstellungen in der WebUI unter **Settings** oder per `GET`/`POST /api/speaker`:

| Feld | Vorgabe | Bedeutung |
| --- | --- | --- |
| `tones`, `gong` | `true` | Alarmtöne bzw. Gong an |
| `tones_volume`, `gong_volume` | 40, 50 | Lautstärke 1–100 %, getrennt |
| `repeat_min` | 0 | Alarm alle n Minuten wiederholen (0–240, 0 = nie) |
| `quiet` | `false` | Nachtruhe |
| `quiet_from`, `quiet_to` | 1320, 420 | Zeitraum in Minuten seit Mitternacht (22:00–7:00) |

Die Nachtruhe braucht die Uhrzeit von `pool.ntp.org` (Zeitzone fest
Mitteleuropa); gefragt wird nur, wenn sie eingeschaltet ist. Ohne Uhrzeit gilt
sie nicht. `POST /api/speaker/test?sound=ccu` spielt jeden Ton (auch `stick`,
`netz`, `ok`), ohne Rücksicht auf Schalter und Nachtruhe.

Töne und Alarmlogik: `firmware/src/tone.c` (Host-Test `tests/test_tone.c`),
Treiber: `firmware/src/speaker.c`.

## WLAN-Reserve

WLAN ist an, wenn **Jumper GPIO46 → GND gesteckt ODER der WebUI-Schalter
„WLAN-Reserve“ an ist**. Beides wirkt zur Laufzeit, ein Neustart ist nicht
nötig.

- **Anzeige**: Die Netzwerk-Kachel zeigt die Ethernet-IP und, wenn Wifi
  verbunden ist, darunter die Wifi-IP. Die Adresse, an die die CCU sendet
  (HB-RF-ETH, sonst HMUARTLGW), ist groß und mit „CCU“ markiert; ohne CCU
  sind beide gleich groß.
- **Schalter** „Wifi“ in der Netzwerk-Kachel. Er wird im NVS gespeichert
  (`rfnethm/wifi_bkp_en`, Standard aus) und gilt sofort.
- **Jumper**: Der Pin wird alle 500 ms gelesen; eine Änderung gilt, wenn sie
  1 s stabil ist. Steckt der Jumper, ist WLAN zwangsweise an. Die Kachel
  zeigt dann „(Jumper)“, und der Schalter lässt sich nicht bedienen.
- **Aus**: „WiFi konfigurieren…“ ist ausgegraut, ein Scan liefert HTTP 409.
- **Ausschalten** stoppt das WLAN des C6. Der C6 bleibt danach bis zum
  nächsten Neustart initialisiert. Ist beim Booten weder Jumper noch
  Schalter gesetzt, wird der C6 gar nicht angesprochen.
- **Zugangsdaten** werden unter „WiFi konfigurieren…“ gesetzt und sofort
  übernommen, ohne Neustart. „Creds löschen → AP-Mode“ startet ebenfalls nicht
  neu.
- **Captive-AP**: Ist WLAN an und keine SSID gespeichert, öffnet der C6 den
  offenen AP „RFNetHM XXXX“ (192.168.4.1, DHCP, DNS-Antworten auf die
  AP-Adresse), unabhängig vom Ethernet-Link. Die WebUI ist dort erreichbar;
  Handys und Laptops öffnen sie als Captive-Portal. 30 s nach erfolgreicher
  WLAN-Verbindung geht der AP aus, ebenso beim Ausschalten von WLAN. In der
  Kachel steht dann „Captive-AP …“, die Kopfzeile zeigt `AP`. API:
  `net.wifi_backup.ap` und `ap_ssid`.
- Ethernet und WLAN laufen parallel. Solange Ethernet einen Link hat,
  gehen alle Pakete über Ethernet, auch ins eigene Subnetz: Die Firmware
  stellt die Ethernet-Schnittstelle in lwIPs Liste nach vorn, sonst würden
  Antworten an die CCU über WLAN mit der WLAN-Adresse als Absender
  rausgehen und die CCU-Verbindung abbrechen. Die CCU muss deshalb die
  Ethernet-IP nutzen. WLAN übernimmt erst, wenn Ethernet keinen Link hat;
  dann sind die Dienste über die WLAN-Adresse erreichbar.
- Die Kopfzeile der Netzwerk-Kachel zeigt die aktiven Verbindungen
  (`ETH`, `WIFI`, `ETH + WIFI` oder `offline`).
- API: `/api/status` enthält `net.wifi_backup` mit `jumper`, `switch`,
  `enabled`, `up`, `state`, `ssid` und `ip`, dazu `net.eth_ip` und
  `net.ccu_ip`. `POST /api/wifi/enable` mit
  `{"enabled":true|false}` setzt den Schalter (Auth wie die übrigen
  WLAN-Endpunkte). Beides gibt es nur auf dem NANO.
- Technik: `esp_hosted` 2.x und `esp_wifi_remote` über SDIO (GPIO14–19,
  C6-Reset GPIO54). Beim ersten Einschalten steht die Firmware-Version des
  C6 im Log (`net-wifi: ESP32-C6 esp_hosted-Firmware x.y.z`). Passt sie
  nicht zur Host-Seite, muss der C6 ein Update bekommen.

### ESP32-C6-Firmware aktualisieren

Ab Werk lief auf dem C6 eine alte esp_hosted-Firmware ohne
Versionsabfrage (Log: `Co-proc [0.0.0]`, „did not report transport
size“). Am 2026-12-02 wurde sie auf **esp_hosted 2.13.1** gebracht, passend
zur Host-Komponente; seitdem meldet das Log `transport size matches`.

Das Update läuft ohne Löten über die SDIO-Verbindung vom P4 aus:

1. C6-Firmware bauen: Paket `espressif/esp_hosted` in der Host-Version aus
   der Component Registry laden, Ordner `slave/`, Ziel `esp32c6`,
   Transport SDIO (`CONFIG_ESP_SDIO_HOST_INTERFACE=y`, Streaming-Modus wie
   der Host). Ergebnis: `network_adapter.bin` (ca. 1,2 MB).
   PlatformIO kann das Projekt nicht direkt bauen; es ging mit CMake und
   Ninja aus den PlatformIO-Paketen (`ESP_IDF_VERSION=5.5`,
   `-DPYTHON_DEPS_CHECKED=1`, Bootloader nicht nötig, `elf2image` mit
   PlatformIOs esptool).
2. Vorübergehend einen Upload-Endpunkt in die P4-Firmware einbauen, der das
   Image mit `esp_hosted_slave_ota_begin`, `…_write` (1400-Byte-Stücke) und
   `…_end` an den C6 gibt; WLAN muss dabei an sein. Alte C6-Firmware
   (< 2.6) schaltet bei `end` selbst um und kennt `activate` nicht.
   Danach den P4 neu starten.
3. Endpunkt wieder entfernen.

Bricht die Übertragung ab, startet der C6 weiter seine alte Firmware.
Notfalls lässt er sich über seine UART flashen (C6_IO9 beim Einschalten
auf GND, P4 im Download-Modus, C6_U0TXD/C6_U0RXD; laut Waveshare-FAQ,
Lötpunkte nicht dokumentiert).

## Bauen und flashen (macOS, PlatformIO)

PlatformIO kommt aus der VS-Code-Extension (`~/.platformio/penv/bin/pio`).
Der globale `build_dir` in `platformio.ini` zeigt auf `/root`, deshalb
auf dem Mac mit eigenem Build-Verzeichnis bauen:

```bash
cd firmware
PLATFORMIO_BUILD_DIR=$HOME/pio-build/rfnethm-build ~/.platformio/penv/bin/pio run -e esp32-p4-nano
```

Flashen über den USB-C-Port. Der Port steht als `upload_port` im Env;
`-t upload` baut vorher erneut:

```bash
PLATFORMIO_BUILD_DIR=$HOME/pio-build/rfnethm-build ~/.platformio/penv/bin/pio run -e esp32-p4-nano -t upload
```

Hinweise zum Build:

- Jeder Build zählt `build_number.esp32-p4-nano.txt` hoch (das S3 zählt in
  `build_number.txt`). Einen Snapshot-Commit des Arbeitsstands legt
  `scripts/version_bump.py` nur mit `RFNETHM_SNAPSHOT_COMMIT=1` an.
- Eigene sdkconfig-Defaults: `firmware/sdkconfig.p4nano.defaults`. Der
  Bootloader loggt nur ab WARN, sonst überlappt er auf dem P4 die
  Partitionstabelle bei 0x8000.
- Wer die Defaults ändert, muss die generierte `firmware/sdkconfig.esp32-p4-nano`
  löschen, damit sie neu erzeugt wird.

## Schaltplan und Board-Layout

Die Waveshare-Unterlagen liegen lokal in `schematics/esp32-p4-nano/`
(per `.gitignore` nicht im Repository). Quelle: Waveshare,
`ESP32-P4-NANO-schematic.pdf` und `ESP32-P4-Nano.zip`.
