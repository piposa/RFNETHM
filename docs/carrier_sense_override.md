# Carrier-Sense override test firmware

Firmware 0.19.4 is an explicitly requested diagnostic build. The S3 PlatformIO
environment enables `RFNETHM_CARRIER_SENSE_OVERRIDE=0`. The native build uses
`-DRFNETHM_CARRIER_SENSE_OVERRIDE=0` at CMake configuration. Set the value to
`-1` and rebuild/flash to disable; no runtime setting or NVS flag is used.
The forced percentage remains enabled across ESP and CCU restarts.

Only the HB-RF-ETH path to the CCU is filtered. The raw TCP diagnostic stream
continues to expose the original USB data. The filter rewrites APP carrier
notifications (`0b value direction`) and successful replies to tracked APP
GetCarrierSense (`0a`) requests. DutyCycle (`03`) replies remain unchanged,
including when transaction counters are reused. Changed frames receive a new
serial CRC and correct escaping; the existing UDP wrapper calculates its CRC.

After complete APP acknowledgement frames, the firmware also emits a synthetic
0% carrier event to seed/refresh the CCU cache after OTA and CCU restarts. The
insertion occurs only at a complete frame boundary, never in a fragmented frame.
Unrelated, malformed and CRC-invalid frames retain their original wire bytes.

`/api/status` shows `hb.carrier_override`, `hb.carrier_events_rewritten` and
`hb.carrier_replies_rewritten`. This changes reported data only. It does not
change the radio firmware, RF measurements, transmit logic or regulatory limits.

## Validation

The standalone C test covers split input at every chunk size from 1 to 24 bytes,
escaped FD/FC bytes, CRC validation, query counter reuse by a duty request,
unrelated 300-byte payloads and resynchronization after a truncated frame:

```
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DRFNETHM_CARRIER_SENSE_OVERRIDE=0 -I firmware/src \
  tests/test_carrier_override.c firmware/src/carrier_override.c \
  firmware/src/hmu_frame.c -o /tmp/rfnethm-test-carrier-override
/tmp/rfnethm-test-carrier-override
```

Live OTA verification on 2026-11-29: for the same APP request with counter FE,
the original USB/raw TCP reply was `04 01 c8` (100%) and the actual UDP payload
received by the CCU was `04 01 00` (0%). Both serial CRCs and the UDP CRC were
valid. Filter counters confirmed one rewritten event and one rewritten reply.
HmIPServer.getParamset returned CarrierSense=0.0 and DutyCycle=3.0. Actual radio
switching success was not established by this transport test.
