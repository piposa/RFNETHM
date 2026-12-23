# RFNETHM — HomeMatic-Funk übers Netzwerk

<p align="center">
  <img src="logos/Lab-Setup.jpeg" alt="RFNETHM Lab-Aufbau: HmIP-RFUSB-Stick am ESP32-S3-Devkit" width="420">
</p>

RFNETHM hängt ein **unverändertes eq-3-Funkmodul** (HmIP-RFUSB-Stick,
RPI-RF-MOD oder HM-MOD-RPI-PCB) per ESP32 ins Netzwerk. Für OpenCCU /
RaspberryMatic, piVCCU, FHEM oder Homegear sieht es aus wie ein HB-RF-ETH
oder eine HM-MOD-RPI-PCB-Bridge. Ein Raspberry Pi am Funkstandort ist nicht
nötig.

Die Firmware gibt es für drei Boards: das ursprüngliche **ESP32-S3**-Ziel und
zwei ESP32-P4-Ableger, das **Waveshare ESP32-P4-Module-DEV-KIT** und den
**Waveshare ESP32-P4-NANO**. Die gemeinsamen Teile (Netzwerkdienste, WebUI,
CCU-Anbindung) sind unten einmal beschrieben, danach folgt je Board ein
Abschnitt mit gleichem Aufbau.

## Inhalt

- [Überblick](#überblick)
  - [Datenfluss](#datenfluss)
  - [Wozu das gut ist](#wozu-das-gut-ist)
- [Die drei Ziele im Vergleich](#die-drei-ziele-im-vergleich)
- [Gemeinsame Teile](#gemeinsame-teile)
  - [Netzwerk-Schnittstellen](#netzwerk-schnittstellen)
  - [Funkmodul-Auswahl](#funkmodul-auswahl)
  - [WebUI](#webui)
  - [OTA-Update](#ota-update)
  - [OpenCCU / RaspberryMatic einbinden](#openccu--raspberrymatic-einbinden)
  - [FHEM und Homegear](#fhem-und-homegear)
  - [RGB-LED des RPI-RF-MOD](#rgb-led-des-rpi-rf-mod)
  - [Status — was funktioniert](#status--was-funktioniert)
- [Ziel 1: ESP32-S3 (Bestandsplattform)](#ziel-1-esp32-s3-bestandsplattform)
- [Ziel 2: ESP32-P4-Module-DEV-KIT](#ziel-2-esp32-p4-module-dev-kit)
- [Ziel 3: ESP32-P4-NANO](#ziel-3-esp32-p4-nano)
- [Was RFNETHM nicht ist](#was-rfnethm-nicht-ist)
- [Ist das was für mich?](#ist-das-was-für-mich)
- [Mehr lesen](#mehr-lesen)
- [Lizenz](#lizenz)

---

## Überblick

### Datenfluss

```
   Funkmodul                RFNETHM                    dein Server
   (eq-3 Original)          (ESP32-S3 / ESP32-P4)      (OpenCCU, RaspberryMatic,
                                                        piVCCU, FHEM, Homegear)
   HmIP-RFUSB ── USB ──────►┐
                            ├── Bridge ── Ethernet ──►  hb_rf_eth.ko → /dev/raw-uart
   RPI-RF-MOD ─┐            │             oder WLAN     oder TCP-Socket
   HM-MOD-     ├─ UART ────►┘
   RPI-PCB    ─┘
```

Welche Funkmodule und welcher Netzweg auf welchem Board gehen, steht im
[Vergleich](#die-drei-ziele-im-vergleich).

### Wozu das gut ist

- **Funkstandort frei wählbar.** Das Funkmodul steht da, wo der Empfang gut
  ist (Dachboden, Garage); die Hausautomation läuft woanders.
- **Drop-in für die gängigen Stacks.** Aus Sicht des Servers ist RFNETHM ein
  normales `hb_rf_eth`-Gerät (Kernel-Modul von Alexander Reinert) **oder**
  eine HM-MOD-RPI-PCB-Bridge (TCP 2330). Beide Wege gehen gleichzeitig.
- **Kein zusätzlicher Pi nötig.** Wer einen Pi nur als Funkträger betreibt,
  kann ihn ersetzen.
- **Kein eigener Funk-Stack.** Der Funkteil bleibt das echte eq-3-Modul mit
  eq-3-Firmware; BidCoS-/HmIP-Eigenheiten, AES und Pegel sind wie im
  Original.

---

## Die drei Ziele im Vergleich

| | **ESP32-S3** | **ESP32-P4-Module-DEV-KIT** | **ESP32-P4-NANO** |
| --- | --- | --- | --- |
| Herkunft | Original (tostmann / busware) | Fork [magicx78](https://github.com/magicx78/RFNETHM) | dieser Fork |
| Board | ESP32-S3-Devkit, z. B. YD-ESP32-S3 V1.4 (16 MB Flash) | Waveshare ESP32-P4-Module-DEV-KIT, Chip-Revision < v3 | Waveshare ESP32-P4-NANO, Chip-Revision v3.1, 16 MB Flash, 32 MB PSRAM |
| **HmIP-RFUSB-Stick** (USB) | ja | nein | ja, am USB-A-Port |
| **RPI-RF-MOD** (UART) | ja, über Verdrahtung zum 40-Pin-Header | ja, direkt auf den 40-Pin-Header (zwei Pins angepasst) | vorgesehen, Pins vorläufig, nicht getestet |
| **HM-MOD-RPI-PCB** (UART) | ja | nicht vorgesehen | nein (kein Reset-Pin) |
| Vorrang bei mehreren Modulen | USB vor UART | – (nur UART) | USB vor UART |
| RGB-LED des RPI-RF-MOD | ja | ja | ja (Pins vorläufig) |
| **Ethernet** | nein | ja, IP101 am RJ45 | ja, IP101 am RJ45 (Hauptweg) |
| **WLAN** | ja (Hauptweg) | nein | nur Reserve über den onboard ESP32-C6, per Jumper oder WebUI-Schalter |
| WLAN-Einrichtung | Improv-Serial, Captive-AP, WebUI | – | WebUI, Captive-AP |
| Board-Status-LED | WS2812 (GPIO48) | nein | nein |
| Build | PlatformIO, Env `rfnethm` | ESP-IDF 5.5.x, `firmware/build_p4.ps1` (Windows) | PlatformIO, Env `esp32-p4-nano` |
| ESP-IDF | 5.5.6 (pioarduino 55.03.313) | 5.5.x aus der lokalen ESP-IDF-Installation | 5.5.6 (pioarduino 55.03.313) |
| Fertige Images | [Webflasher](https://install.busware.de/rfnethm/) (Upstream-Stand) | nein | nein |
| Getestet mit CCU | ja | ja (OpenCCU über HB-RF-ETH) | ja (HB-RF-ETH, über Ethernet) |

---

## Gemeinsame Teile

Alles in diesem Abschnitt gilt für alle drei Ziele, sofern nicht anders
vermerkt.

### Netzwerk-Schnittstellen

Alle Dienste sind gleichzeitig offen:

| Port | Format | Wer redet damit |
| --- | --- | --- |
| **UDP 3008** | HB-RF-ETH | `hb_rf_eth.ko` → `/dev/raw-uart` für OpenCCU / RaspberryMatic / piVCCU |
| **TCP 2330** | HMUARTLGW | FHEM `CUL_HM`, Homegear, jeder Stack, der eine HM-MOD-RPI-PCB-Bridge erwartet |
| **TCP 2329** | roher Bytestrom | bmcond, eigene Tools, Analyse |
| **HTTP 80** | WebUI + REST-API | Status, Einstellungen, Live-Log, OTA-Update |
| **mDNS** | `_raw-uart._udp:3008` | `rfnethm-XXXX.local` (XXXX = letzte 4 Hex-Stellen der MAC) und Alias `rfnethm.local` |

Eingehende Funk-Frames gehen an alle verbundenen Clients. Senden ist mit
einem **TX-Master-Soft-Lock** gegen mehrere Schreiber abgesichert: Der erste
Sender bekommt das Modul für 5 s, danach der nächste. In der WebUI lässt
sich ein Sink fest als Sender einstellen.

> Hängen mehrere RFNETHM im selben Netz, bewerben alle `rfnethm.local`;
> welcher antwortet, ist Zufall. Eindeutig ist `rfnethm-XXXX.local` oder die
> IP-Adresse.

### Funkmodul-Auswahl

Beim Start sucht die Firmware die Module, die das Board unterstützt. Am
Pin-Header unterscheidet sie RPI-RF-MOD (DualCoPro) und HM-MOD-RPI-PCB
(Co_CPU) automatisch. Ein HmIP-RFUSB-Stick wird per USB-Host erkannt und vom
Bootloader in die App geschaltet. Sind Stick und Header-Modul da, nimmt die
Firmware den Stick; das Header-Modul springt ein, wenn kein Stick bereit ist.

### WebUI

Die Oberfläche ist unter `http://rfnethm-XXXX.local/`, `http://rfnethm.local/`
oder der IP-Adresse erreichbar. Sie zeigt Quellen, Sinks und System-Status
als Kacheln:

- Reset-Grund, Heap und Stack-Reserven für den Dauerbetrieb
- TX-Master-Lock je Sink, Live-Log, OTA-Update
- Netzwerk-Kachel mit IP-Adresse(n); hat das Board Ethernet und WLAN, ist die
  Adresse hervorgehoben, über die die CCU verbunden ist
- Zustand der RPI-RF-MOD-LED mit Test-Klick (siehe
  [RGB-LED](#rgb-led-des-rpi-rf-mod))
- WLAN-Dialog (S3, NANO): zeigt das gespeicherte Netz, scannt, behält das
  gespeicherte Passwort, wenn das Feld für dasselbe Netz leer bleibt, und
  kennt offene Netze als eigene Option

Schalter und Eingaben gelten sofort und zeigen den Zustand, den das Gerät
zurückmeldet. Light- und Dark-Theme sind in der Kopfzeile umschaltbar
(pro Browser gespeichert, sonst nach OS-Einstellung).

Der Browser cached die Seite sparsam: `index.html` wird bei jedem Aufruf per
ETag geprüft (meist 304 ohne Inhalt), `app.js` und `app.css` sind versioniert
(`?v=N`) und eine Woche im Cache. Wer an der WebUI entwickelt, muss `N` in
`index.html` bei jeder Änderung an JS oder CSS erhöhen.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="logos/webUIDark.png">
    <img alt="RFNETHM WebUI (Light/Dark — folgt der OS-Präferenz)" src="logos/webUI.png" width="460">
  </picture>
</p>

### OTA-Update

Ein neues Anwendungs-Image (`firmware.bin`, kein Factory-Image) lässt sich in
der WebUI hochladen oder direkt senden:

```sh
curl -X POST --data-binary @firmware.bin http://rfnethm-XXXX.local/api/ota
```

Die Update-Prüfung in der WebUI (`/api/update/check`) fragt das Manifest des
S3-Webflashers ab und zeigt eine neuere Version in der Kopfzeile an. Auf den
P4-Zielen ist sie abgeschaltet, weil es dort keine P4-Images gibt.

### OpenCCU / RaspberryMatic einbinden

In OpenCCU bzw. RaspberryMatic unter **System-Optionen → Erweiterte
Einstellungen** die IP-Adresse (oder `rfnethm-XXXX.local`) in das Feld
**„IP-Adresse (HB-RF-ETH)“** eintragen und speichern. Danach lädt die CCU
`hb_rf_eth.ko` neu, und das Funkmodul erscheint als `/dev/raw-uart`.

<p align="center">
  <img src="logos/CCU-Config.png" alt="OpenCCU / RaspberryMatic — IP-Adresse (HB-RF-ETH) eintragen" width="640">
</p>

Bei piVCCU wird `hb_rf_eth.ko` entsprechend mit der IP des RFNETHM geladen.

### FHEM und Homegear

```
define hmusb HMUARTLGW rfnethm-XXXX.local:2330
```

Homegear spricht denselben Port als HM-MOD-RPI-PCB-Bridge an.

### RGB-LED des RPI-RF-MOD

Die LED auf dem RPI-RF-MOD (Header-Pins 36/38/40) treibt RFNETHM selbst:

- **Lokal:** gelb bei Verbindung, grün sobald Frames fließen, rot nach
  Keepalive-Timeout.
- **Von der CCU:** über HB-RF-ETH Typ 3 (`/sys/class/leds/rpi_rf_mod:*`) wie
  beim Original-HB-RF-ETH. Hat die CCU einen Zustand gesetzt, gilt dieser.
- **Nach Neustart:** RFNETHM merkt sich den letzten CCU-Zustand im
  RTC-Speicher und setzt ihn nach einem Software-Neustart (Reboot,
  OTA-Update) wieder, sobald `hb_rf_eth.ko` die Session aufnimmt. Nach einem
  Kaltstart nicht.
- **Test:** Klick auf einen der Farbpunkte in der WebUI bzw. `POST /api/led`
  schaltet die Farbe für 5 s um.

Einschränkung: OpenCCU bis 3.89.11 auf Home Assistant OS schickt nur „aus“,
weil dem HAOS-Kernel die LED-Trigger `timer` und `default-on` fehlen. Nach
einem Stromausfall meldet OpenCCU „WatchDog: hb-rf-eth-connection“; das ist
wie beim Original-HB-RF-ETH erwartet. Details und die Farbtabelle der CCU
stehen in [docs/esp32p4_port.md](docs/esp32p4_port.md#rgb-led-des-rpi-rf-mod).

### Status — was funktioniert

Gegen reale Hardware geprüft (welches Board was kann, steht im
[Vergleich](#die-drei-ziele-im-vergleich)):

- USB-Host-Init und Umschaltung Bootloader → App des HmIP-RFUSB-Sticks
- beide Header-Modul-Familien (RPI-RF-MOD und HM-MOD-RPI-PCB) mit
  Auto-Erkennung beim Start
- HMUARTLGW-Codec byte-genau gegen Live-Mitschnitte; FHEM `CUL_HM` bis
  Phase D (TX, RX, AES-Key-Speicher)
- HB-RF-ETH bis zum Schalten von Aktoren in RaspberryMatic / OpenCCU
- Firmware-Update der Funkmodule über bmcond per UDP (RPI-RF-MOD
  4.4.22 ⇆ 4.2.14, HM-MOD 2.8.6 ⇆ 2.2.1)
- mehrere Clients gleichzeitig, TX-Master-Lock, mDNS, OTA
- Reconnect von `hb_rf_eth.ko` (neuer Quell-Port, gleiche Endpoint-ID)
  übernimmt die laufende Session (seit v0.16.0)
- Modul-Reset der CCU (HB-RF-ETH Typ 4) als reiner Reset-Puls wie beim
  Original (seit v0.18.0)

Nicht fertig:

- AES-Authentifizierung in der HMUARTLGW-Bridge (Phase E; kein Hindernis
  für AES-fähige Geräte)
- eigene Platine (Schaltplan und Pin-Belegung gibt es, aber nicht im Repo)

---

## Ziel 1: ESP32-S3 (Bestandsplattform)

Das ursprüngliche Ziel: ESP32-S3-Devkit mit HmIP-RFUSB-Stick am USB-Port
und/oder einem Funkmodul am Pin-Header, im Netz über WLAN.

### Hardware

- ESP32-S3-Devkit mit 16 MB Flash, z. B. YD-ESP32-S3 V1.4
- HmIP-RFUSB-Stick (eq-3, USB `1B1F:C020`) am USB-OTG-Port und/oder
  RPI-RF-MOD bzw. HM-MOD-RPI-PCB über Steckbrücken zum 40-Pin-Header
- 5-V-Versorgung über USB

### Anschlüsse

| Funktion | ESP32-S3 GPIO | eQ3-/Header-Pin |
| --- | --- | --- |
| UART TX (ESP → Modul) | 17 | 8 |
| UART RX (Modul → ESP) | 18 | 10 |
| HM-MOD-RPI-PCB Reset | 16 | 12 |
| RPI-RF-MOD Reset | 7 | 35 |
| RPI-RF-MOD LED rot / grün / blau | 4 / 5 / 6 | 36 / 38 / 40 |
| Board-LED WS2812 | 48 | – |

Die vollständige Verdrahtung steht in
[docs/breadboard_wiring.md](docs/breadboard_wiring.md). Ein optionaler
VBUS-Schalter für den USB-Port lässt sich per `VBUS_GPIO` in
`platformio.ini` einstellen.

### Netzwerk

WLAN ist der Netzweg. Die Zugangsdaten kommen über
- **Improv-Serial** (der Webflasher fragt sie direkt nach dem Flashen ab;
  das Fenster ist nach dem Start 120 s offen),
- den **Captive-AP** als Rückfall, wenn kein Netz gespeichert ist oder die
  Verbindung nicht klappt,
- oder den Dialog **„WiFi konfigurieren…“** in der WebUI.

### Bauen und flashen

**Fertige Images:** Der Browser-Webflasher unter
<https://install.busware.de/rfnethm/> flasht das S3 ohne Toolchain und richtet
gleich das WLAN ein. Er liefert den Upstream-Stand (laut `manifest.json`
derzeit 0.15.0), ohne die Erweiterungen dieses Forks. Dieselben Dateien
liegen dort zum Herunterladen:

- `factory_rfnethm_esp32s3.bin`: Komplett-Image (Bootloader, Partitionstabelle,
  OTA-Daten, Anwendung) für den Erst-Flash
- `firmware_rfnethm_esp32s3.bin`: nur die Anwendung (Offset `0x10000`), für
  OTA oder einen Re-Flash

```sh
# Erst-Flash (ESP32-S3 im Download-Modus: BOOT halten, RESET kurz, BOOT los)
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 \
    write_flash 0x0 factory_rfnethm_esp32s3.bin

# Nur die Anwendung neu flashen
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 \
    write_flash 0x10000 firmware_rfnethm_esp32s3.bin
```

Auf macOS heißt der Port `/dev/cu.usbmodem*` oder `/dev/cu.wchusbserial*`,
unter Windows `COMx`. `esptool.py` kommt mit PlatformIO oder per
`pip install esptool`.

**Selbst bauen** (PlatformIO, Env `rfnethm`, Standard-Env):

```sh
cd firmware
pio run -e rfnethm
pio run -e rfnethm -t upload
```

Der globale `build_dir` in `platformio.ini` zeigt auf `/root/pio-build`.
Wo das nicht passt (z. B. macOS), das Build-Verzeichnis per
`PLATFORMIO_BUILD_DIR=$HOME/pio-build/rfnethm-build` umlenken.
`scripts/release.sh` baut Factory- und App-Image für den Webflasher unter
`webflasher/` (nicht im Repo).

### Stand

Läuft mit Stick und beiden Header-Modulen, WLAN mit Improv und Captive-AP,
WebUI und OTA. Ethernet hat das S3-Ziel nicht; eine W5500-Erweiterung ist
nur geplant ([docs/ethernet_addition.md](docs/ethernet_addition.md)).

Mehr: [docs/intro.md](docs/intro.md),
[docs/breadboard_wiring.md](docs/breadboard_wiring.md),
[docs/startup_and_board_led.md](docs/startup_and_board_led.md).

---

## Ziel 2: ESP32-P4-Module-DEV-KIT

Ableger aus dem Fork von [magicx78](https://github.com/magicx78/RFNETHM): ein
RPI-RF-MOD direkt auf dem 40-Pin-Header des Waveshare-DEV-KIT, im Netz über
Ethernet. Kein USB-Stick, kein WLAN.

### Hardware

- Waveshare ESP32-P4-Module-DEV-KIT mit RJ45 (IP101); die sdkconfig ist für
  Chip-Revisionen vor v3 eingestellt
- RPI-RF-MOD direkt auf dem 40-Pin-Header
- 5 V über die Hohlbuchse nach Waveshare-Anleitung; das RPI-RF-MOD bekommt
  5 V über Header-Pin 2 oder 4. USB nur zum Flashen, nicht als zweite
  Versorgung.
- LAN-Kabel zu einem Netz mit DHCP

> [!IMPORTANT]
> **RPI-RF-MOD ohne Zwischenadapter aufstecken.** Der Header des DEV-KIT ist
> mechanisch wie beim Raspberry Pi, die GPIO-Belegung aber nicht. Deshalb
> zwei Pins am RPI-RF-MOD umbiegen und eine kurze Drahtbrücke anlöten:
> Modul-Pin **10 (UART-TX)** vom Kontakt zu P4-Pin 10 wegbiegen und mit
> **P4-Pin 15 (GPIO6, UART-RX)** verbinden; Modul-Pin **15** so umbiegen,
> dass er P4-Pin 15 nicht berührt. Board und Modul dabei stromlos machen.
> Skizze und Pinzählung in [docs/esp32p4_port.md](docs/esp32p4_port.md).

### Anschlüsse

| Funktion | P4 GPIO | RPI-RF-MOD-Pin |
| --- | --- | --- |
| UART TX (P4 → Modul) | 37 | 8 |
| UART RX (Modul → P4) | 6 | 10, per Drahtbrücke zu P4-Pin 15 |
| RPI-RF-MOD Reset (aktiv HIGH) | 53 | 35 |
| LED rot / grün / blau | 46 / 27 / 45 | 36 / 38 / 40 |
| Modul-Taster | nicht angesteuert (GPIO54 ist am DEV-KIT der C6-Enable) | 32 |

GPIO45 ist am DEV-KIT zugleich der Power-Enable der SD-Karte; ohne SD-Karte
ist das folgenlos.

### Netzwerk

Nur Ethernet, Adresse per DHCP. WLAN-Einrichtung gibt es auf diesem Ziel
nicht.

### Bauen und flashen

Unter Windows mit ESP-IDF 5.5.x (samt Tools) im ESP-IDF-PowerShell-Terminal:

```powershell
cd firmware
.\build_p4.ps1 build
.\build_p4.ps1 flash -Port COM7
.\build_p4.ps1 monitor -Port COM7
```

`COM7` durch den Port des Boards ersetzen. Das Skript setzt das Ziel
`esp32p4` und nutzt `sdkconfig.p4.defaults`. Danach die vom Router
vergebene IP-Adresse im Browser öffnen.

### Stand

Ethernet, DHCP und WebUI laufen; OpenCCU erkennt das RPI-RF-MOD über
HB-RF-ETH, die Modul-LED folgt der CCU.

Mehr: [docs/esp32p4_port.md](docs/esp32p4_port.md).

---

## Ziel 3: ESP32-P4-NANO

Ableger dieses Forks: HmIP-RFUSB-Stick am USB-A-Port des Waveshare
ESP32-P4-NANO, im Netz über Ethernet. WLAN über den onboard ESP32-C6 ist nur
eine Reserve und ab Werk aus.

### Hardware

- Waveshare ESP32-P4-NANO (Chip-Revision v3.1, 16 MB Flash, 32 MB PSRAM)
- HmIP-RFUSB-Stick am USB-A-Port (VBUS fest an, kein Power-Reset per GPIO)
- Versorgung, Flashen und Konsole über USB-C (CH343P an UART0, 115200 Baud)
- LAN-Kabel zu einem Netz mit DHCP
- optional: Jumper GPIO46 → GND, um die WLAN-Reserve zu erzwingen

### Anschlüsse

| Funktion | P4 GPIO | Hinweis |
| --- | --- | --- |
| WLAN-Reserve-Jumper | 46 | interner Pull-up; nach GND = WLAN an |
| Statusdisplay SDA / SCL (optional) | 7 / 8 | SSD1306 128x32, siehe [NANO-Doku](docs/esp32p4_nano.md#statusdisplay-optional) |
| Lautsprecher (ES8311, Verstärker) | 9, 10, 12, 13, 53 | Alarmtöne und Gong, siehe [NANO-Doku](docs/esp32p4_nano.md#lautsprecher) |
| RPI-RF-MOD UART TX / RX | 20 / 21 | vorläufig, nicht verdrahtet |
| RPI-RF-MOD Reset (aktiv HIGH) | 22 | vorläufig |
| RPI-RF-MOD LED rot / grün / blau | 23 / 5 / 4 | vorläufig |

GPIO37/38 sind die Konsole, GPIO14–19 und 54 gehören zum ESP32-C6, die
Ethernet-Pins sind belegt. Die Werte stehen in `firmware/src/CMakeLists.txt`
im Block `RFNETHM_BOARD STREQUAL "p4nano"`.

### Netzwerk

Ethernet ist der Hauptweg. Die **WLAN-Reserve** ist an, wenn der Jumper
steckt **oder** der Schalter „Wifi“ in der Netzwerk-Kachel an ist; beides
wirkt ohne Neustart.

- Laufen Ethernet und WLAN parallel, gehen alle Pakete über Ethernet, auch
  ins eigene Subnetz. Die CCU muss deshalb die Ethernet-IP nutzen; WLAN
  übernimmt erst, wenn Ethernet keinen Link hat.
- Die Netzwerk-Kachel zeigt die Ethernet-IP und darunter die WLAN-IP; die
  Adresse der CCU ist hervorgehoben.
- Zugangsdaten werden über „WiFi konfigurieren…“ gesetzt und sofort
  übernommen. Ist WLAN an und sind keine Zugangsdaten gespeichert (oder
  wurden sie mit „Creds löschen → AP-Mode“ entfernt), startet der offene
  **Captive-AP** „RFNetHM XXXX“ (192.168.4.1), unabhängig vom
  Ethernet-Link. Nach erfolgreicher WLAN-Verbindung geht er nach 30 s aus.
- Der C6 braucht eine esp_hosted-Firmware passend zur Host-Seite (getestet:
  2.13.1). Wie sie über SDIO aktualisiert wird, steht in der
  [NANO-Doku](docs/esp32p4_nano.md#esp32-c6-firmware-aktualisieren).

### Bauen und flashen

PlatformIO, Env `esp32-p4-nano`:

```sh
cd firmware
PLATFORMIO_BUILD_DIR=$HOME/pio-build/rfnethm-build pio run -e esp32-p4-nano
PLATFORMIO_BUILD_DIR=$HOME/pio-build/rfnethm-build pio run -e esp32-p4-nano -t upload
```

Der Upload-Port steht als `upload_port` im Env und muss an den eigenen
Rechner angepasst werden. Der Build zählt in
`build_number.esp32-p4-nano.txt`; eigene Defaults in
`sdkconfig.p4nano.defaults`.

### Stand

Getestet: Ethernet, WebUI, HmIP-RFUSB (Erkennung, Init, Frames), Betrieb mit
der CCU über HB-RF-ETH, WLAN-Reserve ein/aus zur Laufzeit mit C6-Firmware
2.13.1. Nicht getestet: Umschalten auf WLAN bei Ethernet-Ausfall,
RPI-RF-MOD am Header.

Mehr: [docs/esp32p4_nano.md](docs/esp32p4_nano.md).

---

## Was RFNETHM nicht ist

- **Kein** Ersatz für den HmIP-RFUSB am unveränderten RaspberryMatic-USB-Treiber:
  Dieser Weg ist per ECDSA gesperrt (bewusste Entscheidung von Alexander
  Reinert, wird respektiert). Variante B des Projekts (CP2102N mit
  OTP-Kennung `1B1F:C020`) ist eine eigene Bauform ohne ESP32.
- **Kein** eigenes Wire-Format. HB-RF-ETH auf UDP 3008 und HMUARTLGW auf
  TCP 2330 sind die Standardsprachen.
- **Keine** Auswertung von BidCoS/HmIP in der Firmware. RFNETHM ist reiner
  Transport; die HomeMatic-Logik bleibt auf dem Server.

## Ist das was für mich?

- **Ja**, wenn Du HmIP-Funk in einer Linux-Hausautomation (OpenCCU,
  RaspberryMatic, piVCCU, FHEM, Homegear) nutzt und den Funkstandort vom
  Server trennen willst.
- **Ja**, wenn Du einen Pi loswerden willst, der nur den Stick oder das
  RPI-RF-MOD trägt.
- **Nein**, wenn Du eine CCU ohne Server willst; dafür ist RaspberryMatic /
  OpenCCU da, RFNETHM ist nur der Funkadapter.
- **Nein**, wenn Du nur klassischen HomeMatic-Funk (BidCoS, AskSinPP) ohne
  HmIP brauchst; dafür passt ein CUL/COC besser.

## Mehr lesen

| Dokument | Inhalt |
| --- | --- |
| [docs/intro.md](docs/intro.md) | Einführung, ursprüngliches S3-Ziel |
| [docs/breadboard_wiring.md](docs/breadboard_wiring.md) | Verdrahtung des S3-Devkits |
| [docs/startup_and_board_led.md](docs/startup_and_board_led.md) | Startablauf und Board-LED (S3) |
| [docs/ethernet_addition.md](docs/ethernet_addition.md) | geplante W5500-Erweiterung für das S3 |
| [docs/esp32p4_port.md](docs/esp32p4_port.md) | P4-DEV-KIT: Header, Zwei-Pin-Anpassung, RGB-LED |
| [docs/esp32p4_nano.md](docs/esp32p4_nano.md) | P4-NANO: Anschlüsse, WLAN-Reserve, C6-Firmware |
| [docs/carrier_sense_override.md](docs/carrier_sense_override.md) | Carrier-Sense-Diagnose-Build |
| [docs/usb_init_diagnostics.md](docs/usb_init_diagnostics.md) | Diagnose der USB-Initialisierung |
| [docs/diagrams/](docs/diagrams/) | Architektur- und Ablaufdiagramme |

## Lizenz

GPL-2.0-or-later (wie PIIF / CULFW32). Der Listener-Code ist eine eigene
Neuimplementierung nach der HB-RF-ETH-Spezifikation, keine Kopie aus dem
CC-BY-NC-SA-4.0-lizenzierten Original-Repo.

---

<p align="center">
  <img src="logos/busmatic.png" alt="busmatic" width="160">
</p>

<p align="center"><sub>RFNETHM ist ein Lab-Projekt aus dem Tostmann-RF-Lab.</sub></p>
