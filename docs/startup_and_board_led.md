# Startup recovery and board diagnostics (0.19.6)

The S3 board LED is the WS2812-compatible RGB LED on GPIO48 of the YD V1.4
board. It is separate from the RPI-RF-MOD LED outputs on GPIO4/5/6. It uses
the native IDF RMT driver at low brightness; no new downloaded component is
needed. `RFNETHM_BOARD_LED_GPIO` can override the GPIO; -1 disables the output.

## Network startup fix

The serial Improv window opens on every boot, including USB-power-supply boots.
Previously it blocked normal STA connection and retry handling throughout the
idle window. A late STA_START event could therefore be ignored. Closing the
window did not request a connection, and periodic recovery existed only after
AP fallback. USB scheduling can affect that ordering; this is a code defect,
not proof of the cause of a particular historical outage.

The window is now passive. A managed backend acquires network ownership only
for a real connect or scan RPC and returns it afterwards. A supervisor starts
on every normal network initialization, independent of event delivery order,
and resumes after ownership is released. It retries with a 5 s backoff, bounds
connection/DHCP waits to 20 s, and starts an AP fallback after a sustained
failure. Missing-credential provisioning and AP fallback remain supported.
Credentials and diagnostic evidence are never automatically erased on an NVS
initialization error.

## USB recovery

Network and web services initialize before USB. USB host installation runs in
its own task. The stick boot probe has bounded queue drains and three attempts;
a failed probe closes/reopens the device automatically instead of waiting for
a physical unplug. USB transfer errors wake that recovery path. Raw per-frame
hex dumps now require DEBUG logging to avoid synchronous serial logging inside
the high-priority USB receive callback. Stick power remains passive 5 V;
software initialization does not switch the power rail.

## LED states

| Display | Meaning |
|---|---|
| White, 2 Hz | Firmware initialization |
| Blue, 1 Hz | Waiting for network/IP |
| Yellow, 1 Hz | Waiting for the radio interface |
| Cyan, 1 Hz | Waiting for an active CCU session |
| Green, 100 ms every 2 s | Network, active radio interface and CCU session ready; supervisor making progress |
| Purple, pulsing | OTA request in progress |
| Red, counted flashes, then 2 s pause | Error code below |

Red codes: 1 USB initialization/probe failure; 2 network offline beyond 60 s;
3 previously active CCU session lost beyond 10 s; 4 at least three recent
HmIP radio TIMEOUT replies; 5 initialization or monitored task progress stalled.
The USB daemon and source supervisor are monitored; the LED task runs
independently on the other CPU core. Green confirms local transport state,
not reachability of every individual radio device. OTA and critical task
progress take priority over other display states.

## Persistent evidence

`GET /api/diagnostics` and the web dashboard expose LED state, error code,
current boot, reset reason, boot phase, last error/detail, network disconnect
reason, USB failure count, progress ages and storage status. The previous four
boot records are retained in the separate NVS namespace `rfn_diag`. A record's
uptime is the last saved checkpoint, not necessarily the instant of a crash.
Phase transitions are saved promptly; runtime updates are rate limited to
avoid flash writes on every LED tick or packet. A storage error is reported
explicitly. GPIO/RMT failure does not stop networking or radio forwarding.

Full serial boot output and any existing coredump remain useful: the journal
cannot identify an electrical failure that prevents application code from
executing at all. No diagnostic secrets, WiFi passwords or radio payloads are
persisted in the journal. Carrier-Sense overriding remains disabled.

## Verification

Standalone tests cover startup/provisioning ordering, DHCP timeout/retry,
AP recovery without a preceding disconnect event, LED priority/heartbeat,
restoration of saved records after complete RAM loss and bounded boot history.
The ESP32-S3 build and dashboard JavaScript are checked before OTA. Actual
WS2812 colour output and power-on behaviour require a test on the real board.
