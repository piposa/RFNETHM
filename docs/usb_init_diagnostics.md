# USB initialization diagnostics

`GET /api/usb/init-diagnostics` returns cached CP210x register snapshots taken
before initialization, after SET_FLOW, and after PURGE. Reads are performed only
at USB initialization; HTTP requests do not send USB commands. Disable capture
at build time with `-DRFNETHM_USB_INIT_DIAGNOSTICS=0`.

Each entry contains the baud rate, line control register, 16 flow-control bytes,
modem status and four ESP-IDF read-result codes (baud, line, flow, modem).
A nonzero result code means the corresponding field is not valid.
The existing initialization commands and their order are unchanged.

On 2026-11-29 the connected CP2102 returned the same settings at all three stages:
115200 baud, line control 0x0800 (8N1), modem status 0x03 and flow control
`01000000400000008000000040000000`. All reads succeeded. The before-init snapshot
was taken after an ESP OTA restart; it does not establish the stick's cold-start
register defaults.

A separate diagnostic read used the CCU TRXAdapter.getCarrierSense command
(APP subsystem 0x01, command 0x0a, transaction counter 0xfe). The stick replied
with payload `04 01 c8`. The raw TCP fanout and the actual UDP payload arriving
at the CCU tap interface were identical (10 bytes each), with valid serial and
UDP CRCs. The CCU parser interprets 0xc8 / 2 as 100 percent.
This proves identical forwarding of that particular response. It does not prove
that the RF measurement is correct or exclude initialization, power or local
interference as causes of different behavior from a direct USB attachment.

DTR/RTS diagnostic (0.19.3): a verified modem-status readback confirmed both
individual line changes. The real carrier reply stayed at 99% with DTR inactive
and 100% with RTS inactive; the restored baseline was 98.5%. Both lines were
restored active. This short test did not remove the high carrier report.
