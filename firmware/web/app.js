// RFNETHM dashboard — periodic /api/status fetch + tile updates.

const $ = (id) => document.getElementById(id);

function fmtUptime(sec) {
  sec = sec | 0;
  const d = Math.floor(sec / 86400);
  const h = Math.floor((sec % 86400) / 3600);
  const m = Math.floor((sec % 3600) / 60);
  const s = sec % 60;
  if (d > 0) return `${d}d ${h}h ${m}m`;
  if (h > 0) return `${h}h ${m}m ${s}s`;
  if (m > 0) return `${m}m ${s}s`;
  return `${s}s`;
}

function fmtBytes(n) {
  if (n < 1024) return n + " B";
  if (n < 1024 * 1024) return (n / 1024).toFixed(1) + " KB";
  return (n / (1024 * 1024)).toFixed(2) + " MB";
}

function setResetClass(reason) {
  const el = $("brand-reset");
  el.classList.remove("brand-reset-ok", "brand-reset-warn", "brand-reset-crash");
  if (reason === "PANIC" || reason === "INT_WDT" || reason === "TASK_WDT" || reason === "WDT") {
    el.classList.add("brand-reset-crash");
  } else if (reason === "BROWNOUT") {
    el.classList.add("brand-reset-warn");
  } else {
    el.classList.add("brand-reset-ok");
  }
}

function setStateBadge(connected) {
  const el = $("badge-state");
  el.classList.remove("status-online", "status-offline", "status-unknown");
  if (connected === true)  { el.classList.add("status-online");  el.textContent = "online"; }
  else if (connected === false) { el.classList.add("status-offline"); el.textContent = "offline"; }
  else { el.classList.add("status-unknown"); el.textContent = "…"; }
}

function setUsbPill(s) {
  const el = $("usb-state-pill");
  el.classList.remove("ready", "boot", "idle", "err");
  if (!s.connected) { el.classList.add("idle"); el.textContent = "kein Stick"; return; }
  if (s.crc_err > 0) { el.classList.add("err"); el.textContent = "CRC-Fehler"; return; }
  if (s.boot)        { el.classList.add("ready"); el.textContent = "ready"; return; }
  el.classList.add("boot"); el.textContent = "boot probe";
}

function setUartPill(s) {
  const el = $("uart-state-pill");
  el.classList.remove("ready", "boot", "idle", "err");
  if (!s.present) { el.classList.add("idle"); el.textContent = "kein Modul"; return; }
  if (s.crc_err > 0) { el.classList.add("err"); el.textContent = "CRC-Fehler"; return; }
  if (s.boot)        { el.classList.add("ready"); el.textContent = "ready"; return; }
  el.classList.add("boot"); el.textContent = "boot probe";
}

// Markiert die aktuell aktive Source mit "active"-CSS-Klasse + Pill.
function setActiveSource(active) {
  const usbCard  = $("card-usb");
  const uartCard = $("card-uart");
  const usbPill  = $("usb-active-pill");
  const uartPill = $("uart-active-pill");
  usbCard.classList.toggle("rf-active",  active === "usb");
  uartCard.classList.toggle("rf-active", active === "uart");
  usbPill.textContent  = (active === "usb")  ? "ACTIVE" : "";
  usbPill.classList.toggle("on", active === "usb");
  uartPill.textContent = (active === "uart") ? "ACTIVE" : "";
  uartPill.classList.toggle("on", active === "uart");
}

function setNetMode(ap) {
  const el = $("st-net-mode");
  el.classList.remove("sta", "ap");
  el.title = "Aktueller WiFi-Modus";
  if (ap) { el.classList.add("ap");  el.textContent = "AP"; }
  else    { el.classList.add("sta"); el.textContent = "STA"; }
}
// P4-NANO: Pill zeigt die aktiven Verbindungen statt STA/AP.
function setNetLinks(net) {
  const el = $("st-net-mode");
  const eth = !!net.eth_ip, wifi = !!(net.wifi_backup && net.wifi_backup.up);
  const ap = !!(net.wifi_backup && net.wifi_backup.ap);
  const txt = [eth && "ETH", wifi && "WIFI", ap && "AP"].filter(Boolean).join(" + ");
  el.classList.remove("sta", "ap");
  el.classList.add(txt ? "sta" : "ap");
  el.textContent = txt || "offline";
  el.title = "Aktive Verbindungen";
}

// ───── Eingaben (Lock, LED, Wifi-Schalter) ─────
// Gemeinsame Regeln: Ein Klick schickt einen POST; solange er läuft, und
// für Statusantworten, die vor dem Klick angefragt wurden, wird die Anzeige
// dieser Eingabe nicht überschrieben.  Danach zeigt der nächste Status den
// tatsächlichen Zustand des Boards (auch nach einem Fehler).  Fehler werden
// angezeigt, nicht nur in der Konsole geloggt.
var __inputs = {};   // key → { gen, busy }
function inputSnapshot() {
  const snap = {};
  for (const k in __inputs) snap[k] = __inputs[k].gen;
  return snap;
}
function inputCurrent(key, snap) {
  const st = __inputs[key];
  return !st || (!st.busy && snap[key] === st.gen);
}
async function postInput(key, url, body, what) {
  const st = __inputs[key] || (__inputs[key] = { gen: 0, busy: false });
  st.gen++;
  st.busy = true;
  try {
    const r = await fetch(url, {
      method:  "POST",
      headers: { "Content-Type": "application/json" },
      body:    JSON.stringify(body)
    });
    if (!r.ok) {
      const t = (await r.text().catch(() => "")).trim();
      throw new Error("HTTP " + r.status + (t ? " – " + t.slice(0, 120) : ""));
    }
    return await r.json().catch(() => ({}));
  } catch (e) {
    alert(what + " fehlgeschlagen: " + e.message);
    return null;
  } finally {
    st.busy = false;
    st.gen++;
    tick();
  }
}

async function tick() {
  const inputSnap = inputSnapshot();   // Antworten älter als ein Klick verwerfen
  try {
    const r = await fetch("/api/status", { cache: "no-store" });
    if (!r.ok) throw new Error("status " + r.status);
    const j = await r.json();

    // Headbar
    $("brand-version").textContent = "v" + j.fw.version;
    $("brand-uptime").textContent  = fmtUptime(j.sys.uptime_s);
    $("brand-reset").textContent   = j.sys.reset_reason;
    setResetClass(j.sys.reset_reason);
    setStateBadge(!!j.net.up);

    // Heap-Trend + Stack-HWM + Coredump-Marker (Dauerlauf-Observability)
    if (j.sys.min_free_heap !== undefined) {
      const heapEl = $("brand-heap");
      heapEl.textContent = "heap " + fmtBytes(j.sys.free_heap) + " / min " + fmtBytes(j.sys.min_free_heap);
      heapEl.classList.toggle("brand-heap-low", j.sys.min_free_heap < 16 * 1024);
    }
    if (j.sys.stack_min_words !== undefined) {
      const stEl = $("brand-stack");
      stEl.textContent = "stk " + (j.sys.stack_min_name || "?") + ":" + j.sys.stack_min_words + "w";
      stEl.classList.toggle("brand-stack-low", j.sys.stack_min_words < 256);
    }
    if (j.sys.coredump !== undefined) {
      const cdEl = $("brand-coredump");
      cdEl.classList.toggle("brand-coredump-hidden", !j.sys.coredump);
    }

    // RF-Sources (USB + UART)
    setUsbPill(j.usb);
    $("usb-conn").textContent  = j.usb.connected ? "verbunden" : "—";
    $("usb-boot").textContent  = j.usb.boot ? "ja" : "nein";
    $("usb-tag").textContent   = j.usb.tag || "—";
    $("usb-carrier").textContent = j.usb.connected && typeof j.usb.carrier_sense_percent === "number"
      ? j.usb.carrier_sense_percent.toLocaleString("de-DE", { maximumFractionDigits: 1 }) + " %" : "—";
    $("usb-duty").textContent = j.usb.connected && typeof j.usb.duty_cycle_percent === "number"
      ? j.usb.duty_cycle_percent.toLocaleString("de-DE", { maximumFractionDigits: 1 }) + " %" : "—";
    $("usb-frames").textContent = j.usb.frames_ok;
    $("usb-crc").textContent    = j.usb.crc_err;
    $("usb-trunc").textContent  = j.usb.trunc;
    $("usb-skip").textContent   = j.usb.skip;

    if (j.uart) {
      setUartPill(j.uart);
      $("uart-conn").textContent  = j.uart.present ? "präsent" : "—";
      $("uart-boot").textContent  = j.uart.boot ? "ja" : "nein";
      $("uart-tag").textContent   = j.uart.tag || "—";
      $("uart-frames").textContent = j.uart.frames_ok;
      $("uart-crc").textContent    = j.uart.crc_err;
      $("uart-trunc").textContent  = j.uart.trunc;
      $("uart-skip").textContent   = j.uart.skip;
    }
    setActiveSource(j.src && j.src.active);

    // Net tile
    if (j.net.wifi_backup) setNetLinks(j.net); else setNetMode(!!j.net.ap);
    $("st-ip").textContent       = j.net.ip || "0.0.0.0";
    // P4-NANO: Ethernet + WLAN-Reserve; net.ssid ist dort eine Zustandszeile.
    const wb = j.net.wifi_backup;
    savedSsid = wb ? (wb.ssid || "") : (j.net.ap ? "" : (j.net.ssid || ""));
    $("st-ssid").textContent     = "SSID " + (j.net.ssid || "(none)");
    $("st-ssid").hidden = !!wb;
    $("st-ip").hidden   = !!wb;
    $("st-ips").hidden  = !wb;
    if (wb) renderNetIps(j.net);
    updateWifiBackup(wb, inputCurrent("wifi", inputSnap));
    $("st-host").textContent     = j.net.host || "—";
    if (j.net.ap) {
      $("st-net-state").textContent = "Captive AP";
    } else {
      $("st-net-state").textContent = j.net.up ? "connected" : "disconnected";
    }
    // mDNS-Name (Hostname + .local) als klickbarer Link.
    // Im AP-Mode bringt mDNS nichts → Link ausgrauen.
    const mdnsEl = $("st-mdns-link");
    if (j.net.host) {
      const fqdn = j.net.host + ".local";
      mdnsEl.textContent = fqdn;
      if (j.net.ap) {
        mdnsEl.removeAttribute("href");
        mdnsEl.classList.add("mdns-disabled");
        mdnsEl.title = "mDNS gilt nicht im AP-Mode";
      } else {
        mdnsEl.href = "http://" + fqdn + "/";
        mdnsEl.classList.remove("mdns-disabled");
        mdnsEl.title = "Open via mDNS — funktioniert auf Mac/Linux/iOS direkt, Windows braucht Bonjour-Service";
      }
    } else {
      mdnsEl.textContent = "—";
      mdnsEl.removeAttribute("href");
    }

    // HB-RF-ETH tile
    $("st-hb-port").textContent    = j.hb.port;
    $("st-hb-clients").textContent = j.hb.clients;
    $("st-hb-conn").textContent    = j.hb.connects;
    $("st-hb-disc").textContent    = j.hb.disconnects;
    $("st-hb-rx").textContent      = j.hb.rx;
    $("st-hb-tx").textContent      = j.hb.tx;
    $("st-hb-ka").textContent      = j.hb.ka_timeouts;
    $("st-hb-crc").textContent     = j.hb.bad_crc;
    if (j.led && inputCurrent("led", inputSnap)) renderLed(j.led);

    // Raw-TCP tile
    $("st-tcp-port").textContent    = j.tcp.port;
    $("st-tcp-clients").textContent = j.tcp.clients;
    $("st-tcp-acc").textContent     = j.tcp.accepts;
    $("st-tcp-rx").textContent      = fmtBytes(j.tcp.rx);
    $("st-tcp-tx").textContent      = fmtBytes(j.tcp.tx);

    // Bridge tile
    $("st-br-sinks").textContent = j.br.sinks;
    $("st-br-rx").textContent    = fmtBytes(j.br.rx_bytes) + " / " + j.br.rx_pumps + " pumps";
    $("st-br-tx").textContent    = fmtBytes(j.br.tx_bytes);
    $("st-br-drop").textContent  = j.br.tx_drop;

    // TX-Master state — sync radios + Bridge tile rows
    if (j.tx) {
      const masterEl = $("st-br-master");
      const sinceLabel = (j.tx.since_ms < 0)
          ? "—"
          : (j.tx.since_ms < 1000 ? j.tx.since_ms + " ms"
             : (j.tx.since_ms / 1000).toFixed(1) + " s");
      const ownerLabel = j.tx.owner || "—";
      masterEl.textContent = (j.tx.mode === "pinned" ? "PIN" : "auto") +
                             " · " + ownerLabel + " (last " + sinceLabel + ")";
      $("st-br-rejlock").textContent = j.tx.rej_total;
      // Reflect mode in the radios — only if user isn't currently dragging
      // a click (= we just sent a POST and are waiting for echo).
      if (inputCurrent("tx", inputSnap)) {
        const desired = (j.tx.mode === "pinned") ? j.tx.owner : "auto";
        const radios = document.querySelectorAll('input[name=tx-master]');
        radios.forEach(r => { r.checked = (r.value === desired); });
        // Card-Glow setzen + Out-of-Lock-Karten ausgrauen (nur im PIN-Mode).
        document.querySelectorAll('.stats-card').forEach(c => {
          c.classList.remove("tx-pinned");
          c.classList.remove("tx-locked-out");
        });
        const sel = document.querySelector('input[name=tx-master][value="' + desired + '"]');
        if (sel) {
          const card = sel.closest(".stats-card");
          if (card) card.classList.add("tx-pinned");
        }
        if (j.tx.mode === "pinned") {
          // Alle TX-Kacheln (mit eigenem Radio, value != "auto") grauen
          // außer der gepinnte Owner.
          document.querySelectorAll('input[name=tx-master]').forEach(r => {
            if (r.value === "auto") return;     // Bridge-Card nie ausgrauen
            if (r.value === desired) return;
            const card = r.closest(".stats-card");
            if (card) card.classList.add("tx-locked-out");
          });
        }
      }
    }

    // HMUARTLGW Legacy tile (Phase A-D Stats)
    if (j.hmu) {
      $("st-hmu-port").textContent    = j.hmu.port;
      $("st-hmu-clients").textContent = j.hmu.clients;
      $("st-hmu-conn").textContent    = j.hmu.connects + " / " + j.hmu.disconnects;
      $("st-hmu-tx").textContent      = j.hmu.tx + (j.hmu.reject ? "  (reject " + j.hmu.reject + ")" : "");
      $("st-hmu-ack").textContent     = j.hmu.ack;
      $("st-hmu-orph").textContent    = j.hmu.orph;
      $("st-hmu-foreign").textContent = (j.hmu.foreign === undefined ? "—" : j.hmu.foreign);
      $("st-hmu-rx").textContent      = j.hmu.rx;
      $("st-hmu-aes").textContent     = j.hmu.aes;
      // Health-Pill: nur echte orphaned ACKs (wir waren tx-master, aber
      // pending-Bucket war leer) sind das Smoking-Gun-Signal.  Foreign-
      // ACKs (= TX kam von einem anderen Sink, z.B. HB-RF-ETH) sind im
      // Multi-Sink-Betrieb normal und dürfen die Pille nicht rot färben.
      const pill = $("st-hmu-warn");
      pill.classList.remove("ready", "boot", "idle", "err");
      if (j.hmu.orph > 0) {
        pill.classList.add("err"); pill.textContent = "orph " + j.hmu.orph;
      } else if (j.hmu.clients > 0) {
        pill.classList.add("ready"); pill.textContent = "active";
      } else if (j.hmu.connects > 0) {
        pill.classList.add("idle"); pill.textContent = "idle";
      } else {
        pill.textContent = "";
      }
    }

    // System tile
    $("st-uptime").textContent = fmtUptime(j.sys.uptime_s);
    $("st-heap").textContent   = fmtBytes(j.sys.free_heap);
    $("st-reset").textContent  = j.sys.reset_reason;
    $("st-built").textContent  = j.fw.built;

    // Footer
    $("footer-build").textContent = `v${j.fw.version} · built ${j.fw.built}`;
  } catch (e) {
    setStateBadge(null);
    $("brand-uptime").textContent = "API offline";
  }
}

// ============ WiFi-Modal ============
// ───── WLAN-Reserve (P4-NANO) ─────
// Nur aktiv, wenn /api/status net.wifi_backup liefert.  WLAN an = Jumper
// ODER Schalter; der Jumper lässt sich in der WebUI nicht überstimmen.
var wbInfo = null;   // var: tick() kann vor dieser Zeile laufen
// Ethernet- und Wifi-IP untereinander.  Nutzt die CCU eine davon
// (net.ccu_ip), wird sie groß dargestellt, die andere klein; ohne CCU sind
// beide gleich groß.
function renderNetIps(net) {
  const wb = net.wifi_backup;
  const lines = [{ ip: net.eth_ip, label: "Ethernet" }];
  if (wb.up && wb.ip && wb.ip !== "0.0.0.0") lines.push({ ip: wb.ip, label: "Wifi" });
  const ccu = net.ccu_ip || "";
  const ccuKnown = lines.some(l => l.ip && l.ip === ccu);
  const box = $("st-ips");
  box.textContent = "";
  lines.forEach(l => {
    const row = document.createElement("div");
    row.className = "net-ip" + (ccuKnown ? (l.ip === ccu ? " ccu" : " dim") : "");
    const ip = document.createElement("span");
    ip.className = "ip" + (l.ip ? "" : " none");
    ip.textContent = l.ip || "kein Link";
    const lbl = document.createElement("span");
    lbl.className = "lbl";
    lbl.textContent = l.label;
    const sub = document.createElement("div");
    sub.className = "sub";
    sub.append(lbl);
    if (ccuKnown && l.ip === ccu) {
      const tag = document.createElement("span");
      tag.className = "ccu-tag";
      tag.textContent = "CCU";
      tag.title = "Diese Adresse nutzt die CCU";
      sub.append(tag);
    }
    row.append(ip, sub);
    box.append(row);
  });
}

function updateWifiBackup(wb, current = true) {
  const row = $("wb-row");
  if (!wb) { wbInfo = null; row.hidden = true; return; }
  row.hidden = false;
  if (!current) return;   // Schaltvorgang läuft / Antwort veraltet
  wbInfo = wb;
  const sw = $("wb-switch");
  sw.checked = !!wb.enabled;
  sw.disabled = !!wb.jumper;
  $("wb-switch-label").classList.toggle("locked", !!wb.jumper);
  $("wb-switch-label").title = wb.jumper
    ? "Jumper an GPIO46 gesteckt — Wifi bleibt an, bis er gezogen wird"
    : "Wifi über den ESP32-C6 ein-/ausschalten (gespeichert)";
  // "ein"/"aus"; Zwischenzustände (verbindet, keine Zugangsdaten …) dahinter.
  let st = wb.enabled ? "ein" : "aus";
  if (wb.enabled && wb.ap) st += " · Captive-AP „" + (wb.ap_ssid || "") + "“";
  else if (wb.enabled && !wb.up && wb.state) st += " · " + wb.state;
  if (wb.jumper) st += " (Jumper)";
  $("wb-state").textContent = st;
  $("btn-wifi-cfg").disabled = !wb.enabled;
  $("btn-wifi-cfg").title = wb.enabled ? "" : "Erst Wifi einschalten";
  // Modal: kein Reboot; ohne Zugangsdaten startet der Captive-AP sofort
  $("btn-wifi-connect").textContent = "Speichern + verbinden";
  $("btn-wifi-reset").textContent   = "Creds löschen → AP-Mode";
  // Wie beim S3, aber ohne Reboot: der AP startet sofort, Ethernet bleibt.
  const hint = $("wifi-ap-hint");
  hint.hidden = false;
  hint.textContent = "Erzwingt den Captive-AP: das Gerät öffnet sofort (ohne Reboot) den offenen AP ";
  const code = document.createElement("code");
  code.textContent = wb.ap_ssid || "RFNetHM XXXX";
  hint.append(code, " (letzte 4 Hex-Stellen der Base-MAC). Verbinden, Browser zeigt automatisch die Konfig-Seite. Ethernet bleibt aktiv.");
}
$("wb-switch").addEventListener("change", async (ev) => {
  const want = ev.target.checked;
  ev.target.disabled = true;
  $("wb-state").textContent = want ? "schalte ein…" : "schalte aus…";
  const res = await postInput("wifi", "/api/wifi/enable", { enabled: want }, "Wifi schalten");
  if (res && !want && res.jumper) alert("Schalter ist aus, aber der Jumper an GPIO46 hält Wifi an.");
});

// Gespeicherte SSID (aus /api/status).  Das Passwort liefert das Board nie
// aus; leer lassen bei gleicher SSID = gespeichertes Passwort behalten.
var savedSsid = "";
function updatePassHint() {
  const open = $("wifi-modal-open").checked;
  const same = savedSsid && $("wifi-modal-ssid").value.trim() === savedSsid;
  const pw = $("wifi-modal-pass");
  pw.disabled = open;
  if (open) pw.value = "";
  pw.placeholder = open ? "offenes Netz — kein Passwort"
                 : same ? "leer lassen = gespeichertes Passwort behalten"
                 : "Passwort";
}
$("wifi-modal-ssid").addEventListener("input", updatePassHint);
$("wifi-modal-open").addEventListener("change", updatePassHint);

function openWifiModal() {
  if (wbInfo && !wbInfo.enabled) return;
  $("wifi-modal-ssid").value = savedSsid;
  $("wifi-modal-pass").value = "";
  $("wifi-modal-open").checked = false;
  updatePassHint();
  $("wifi-modal").classList.add("open");
  $("wifi-modal-msg").textContent = "";
  $("wifi-modal-msg").className = "modal-msg";
}
function closeWifiModal() {
  $("wifi-modal").classList.remove("open");
}

$("btn-wifi-cfg").addEventListener("click", openWifiModal);
$("wifi-modal-close").addEventListener("click", closeWifiModal);
$("wifi-modal").addEventListener("click", (ev) => {
  if (ev.target.id === "wifi-modal") closeWifiModal();
});

async function scanWifi() {
  const btn = $("btn-wifi-scan");
  const sel = $("wifi-scan-select");
  const msg = $("wifi-modal-msg");
  btn.disabled = true;
  const oldLabel = btn.textContent;
  btn.textContent = "scanne…";
  msg.className = "modal-msg";
  msg.textContent = "Scan läuft (ca. 4–6 s)…";
  try {
    const r = await fetch("/api/wifi/scan", { cache: "no-store" });
    if (r.status === 409) throw new Error(await r.text());
    if (!r.ok) throw new Error("HTTP " + r.status);
    const list = await r.json();
    // De-dup auf SSID, stärkstes Signal gewinnt
    const uniq = {};
    list.forEach(n => {
      if (!n.ssid) return;
      if (!uniq[n.ssid] || uniq[n.ssid].rssi < n.rssi) uniq[n.ssid] = n;
    });
    const sorted = Object.values(uniq).sort((a,b) => b.rssi - a.rssi);
    sel.innerHTML = "";
    if (sorted.length === 0) {
      sel.innerHTML = "<option value=''>(nichts gefunden)</option>";
    } else {
      const opt0 = document.createElement("option");
      opt0.value = ""; opt0.textContent = "— wählen —";
      sel.appendChild(opt0);
      sorted.forEach(n => {
        const o = document.createElement("option");
        o.value = n.ssid;
        o.dataset.auth = n.auth || "";
        const lock = n.auth && n.auth !== "open" ? "🔒 " : "";
        o.textContent = `${lock}${n.ssid}  (${n.rssi} dBm, ch${n.ch})`;
        sel.appendChild(o);
      });
    }
    msg.className = "modal-msg ok";
    msg.textContent = `${sorted.length} SSIDs gefunden`;
  } catch (e) {
    msg.className = "modal-msg error";
    msg.textContent = "Scan fehlgeschlagen: " + e.message;
  } finally {
    btn.textContent = oldLabel;
    btn.disabled = false;
  }
}

$("btn-wifi-scan").addEventListener("click", scanWifi);
$("wifi-scan-select").addEventListener("change", (ev) => {
  if (ev.target.value) {
    $("wifi-modal-ssid").value = ev.target.value;
    const opt = ev.target.selectedOptions[0];
    $("wifi-modal-open").checked = !!opt && opt.dataset.auth === "open";
    updatePassHint();
    if (!$("wifi-modal-open").checked) $("wifi-modal-pass").focus();
  }
});

async function connectWifi() {
  const ssid = $("wifi-modal-ssid").value.trim();
  const pass = $("wifi-modal-pass").value;
  const open = $("wifi-modal-open").checked;
  const msg  = $("wifi-modal-msg");
  msg.className = "modal-msg";
  if (!ssid) {
    msg.classList.add("error");
    msg.textContent = "SSID darf nicht leer sein";
    return;
  }
  const keep = !open && !pass && ssid === savedSsid;
  if (!open && !pass && !keep) {
    msg.classList.add("error");
    msg.textContent = "Passwort eingeben oder „Offenes Netz“ ankreuzen";
    return;
  }
  msg.textContent = "speichere…";
  try {
    // "open" zuerst: das Board sucht die Schlüssel per Textsuche.
    const body = { open };
    body.ssid = ssid;
    if (pass && !open) body.pass = pass;
    const r = await fetch("/api/wifi", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body)
    });
    if (!r.ok) {
      const t = (await r.text().catch(() => "")).trim();
      throw new Error("HTTP " + r.status + (t ? " – " + t.slice(0, 120) : ""));
    }
    const res = await r.json().catch(() => ({}));
    msg.className = "modal-msg ok";
    if (res.pass_kept) {
      msg.textContent = "unverändert — " + ssid + " mit gespeichertem Passwort";
      return;
    }
    if (wbInfo) {
      msg.textContent = "gespeichert — verbinde mit " + ssid + " (Status in der Netzwerk-Kachel)";
      tick();
      return;
    }
    msg.textContent = "gespeichert — Reboot in 1 s, danach Connect zu " + ssid;
    setTimeout(() => fetch("/api/reboot", { method: "POST" }).catch(() => {}), 1000);
  } catch (e) {
    msg.className = "modal-msg error";
    msg.textContent = "Fehler: " + e.message;
  }
}
$("btn-wifi-connect").addEventListener("click", connectWifi);

async function resetWifi() {
  if (!confirm(wbInfo
      ? "Gespeicherte WLAN-Daten löschen und den Captive-AP starten? Ethernet bleibt aktiv, kein Neustart."
      : "Gespeicherte WLAN-Daten löschen und im Captive-AP-Mode neustarten?")) return;
  const msg = $("wifi-modal-msg");
  msg.className = "modal-msg";
  msg.textContent = "lösche Creds…";
  try {
    const r = await fetch("/api/wifi/reset", { method: "POST" });
    if (!r.ok) throw new Error("HTTP " + r.status);
    msg.className = "modal-msg ok";
    msg.textContent = wbInfo
      ? (wbInfo.enabled ? "Creds gelöscht — Captive-AP startet" : "Creds gelöscht")
      : "Creds gelöscht — Reboot in den AP-Mode…";
    if (wbInfo) tick();
  } catch (e) {
    msg.className = "modal-msg error";
    msg.textContent = "Fehler: " + e.message;
  }
}
$("btn-wifi-reset").addEventListener("click", resetWifi);

// ============ Reboot ============
$("btn-reboot").addEventListener("click", async () => {
  if (!confirm("RFNETHM neu starten?")) return;
  try {
    await fetch("/api/reboot", { method: "POST" });
    $("badge-state").textContent = "rebooting…";
  } catch (e) { /* expected — connection drops */ }
});

// ============ OTA ============
$("ota-form").addEventListener("submit", async (ev) => {
  ev.preventDefault();
  const file = $("ota-file").files[0];
  const msg = $("ota-msg");
  msg.className = "config-msg";
  if (!file) { msg.classList.add("error"); msg.textContent = "keine Datei"; return; }
  msg.textContent = "uploade " + fmtBytes(file.size) + "…";
  try {
    const r = await fetch("/api/ota", {
      method: "POST",
      headers: { "Content-Type": "application/octet-stream" },
      body: file
    });
    if (r.ok) {
      const j = await r.json().catch(() => ({}));
      msg.classList.add("ok");
      msg.textContent = "OK — " + (j.bytes || file.size) + " B geschrieben, Reboot…";
    } else {
      msg.classList.add("error");
      msg.textContent = "OTA fehlgeschlagen (" + r.status + ")";
    }
  } catch (e) {
    msg.classList.add("error");
    msg.textContent = "OTA-Fehler: " + e.message;
  }
});

// ============ Tabs ============
const tabBtns = document.querySelectorAll(".tab");
const tabPanes = { stats: $("tab-stats"), console: $("tab-console"), settings: $("tab-settings") };
function activateTab(name) {
  tabBtns.forEach(b => b.classList.toggle("active", b.dataset.tab === name));
  Object.entries(tabPanes).forEach(([k, el]) => el.classList.toggle("active", k === name));
  if (name === "console") logTickSoon();
  if (name === "settings") loadSettings();
}
tabBtns.forEach(b => b.addEventListener("click", () => activateTab(b.dataset.tab)));

// ============ Settings (/api/display, /api/speaker — nur P4-NANO) ============
// Bindet alle [data-key]-Felder einer Karte an eine Settings-Adresse.  Pro
// Karte läuft eine Anfrage zur Zeit; Neueres sammelt sich in next.
// data-needs="x": Feld nur bedienbar, wenn der Schalter x an ist.
const toTime = m => String(Math.floor(m / 60)).padStart(2, "0") + ":" + String(m % 60).padStart(2, "0");
function settingsCard(card, url, msg, onShow) {
  const inputs = card.querySelectorAll("[data-key]");
  let busy = false, next = null, editing = false;
  const read = el => el.type === "checkbox" ? el.checked
    : el.type === "time" ? (+el.value.slice(0, 2)) * 60 + (+el.value.slice(3, 5)) : +el.value;
  function show(d) {
    $("tab-btn-settings").hidden = false;
    card.hidden = false;
    inputs.forEach(el => {
      const v = d[el.dataset.key];
      if (el.type === "checkbox") el.checked = v;
      else if (el.type === "time") el.value = toTime(v);
      else el.value = v;
      if (el.type === "range") el.nextElementSibling.textContent = v + " %";
      el.disabled = !!el.dataset.needs && !d[el.dataset.needs];
    });
    onShow(d);
  }
  async function load() {
    if (busy || editing) return;
    busy = true;
    try {
      const r = await fetch(url, { cache: "no-store" });
      // S3/DEV-KIT kennen die Adresse nicht → Reiter bleibt verborgen.
      if (r.ok && (r.headers.get("Content-Type") || "").includes("json")) {
        const d = await r.json();
        if (!next && !editing) show(d);
      }
    } catch (e) { /* Board gerade nicht erreichbar, nächster Versuch folgt */ }
    finally { busy = false; if (next) send({}); }
  }
  async function send(change) {
    // Ein gesammelter Speicherwunsch darf nicht verloren gehen.
    const save = change.save !== false || !!(next && next.save !== false);
    if (Object.keys(change).length) next = Object.assign(next || {}, change, { save });
    if (busy || !next) return;
    busy = true;
    let last = null, failed = false;
    while (next) {
      const body = next;
      next = null;
      try {
        const r = await fetch(url, {
          method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body)
        });
        if (!r.ok) throw new Error("HTTP " + r.status + " " + (await r.text()).slice(0, 120));
        last = await r.json();
        failed = false;
        msg.textContent = body.save ? "Gespeichert" : "";
        msg.className = "config-msg";
      } catch (e) {
        failed = true;
        msg.textContent = "Nicht gespeichert: " + e.message;
        msg.className = "config-msg error";
      }
    }
    busy = false;
    if (failed) load();                       // wieder den echten Zustand zeigen
    else if (last && !editing) show(last);
  }
  inputs.forEach(el => {
    if (el.type === "range") el.addEventListener("input", () => {
      editing = true;
      el.nextElementSibling.textContent = el.value + " %";
      send({ [el.dataset.key]: +el.value, save: false });
    });
    // Uhrzeit erst beim Verlassen speichern: beim Tippen entstehen Zwischenwerte.
    if (el.type === "time") {
      el.addEventListener("focus", () => { editing = true; });
      el.addEventListener("blur", () => { editing = false; if (el.value) send({ [el.dataset.key]: read(el) }); else load(); });
      return;
    }
    el.addEventListener("change", () => { editing = false; send({ [el.dataset.key]: read(el) }); });
  });
  return load;
}
function hwPill(pill, found, okText, offText) {
  pill.className = "rf-state-pill " + (found ? "ready" : "idle");
  pill.textContent = found ? okText : offText;
}
const loadDisplay = settingsCard($("card-display"), "/api/display", $("disp-msg"), d => {
  hwPill($("disp-state"), d.status.startsWith("ssd1306"), "gefunden (" + d.status.split("@")[1] + ")",
         d.enabled ? "kein Display gefunden" : "abgeschaltet");
});
const loadSpeaker = settingsCard($("card-speaker"), "/api/speaker", $("spk-msg"), d => {
  hwPill($("spk-state"), d.status !== "none", "bereit", "kein Audio-Chip gefunden");
  $("spk-time").textContent = !d.quiet ? "In dieser Zeit bleibt das Gerät still. Die Uhrzeit kommt aus dem Internet (pool.ntp.org)."
    : !d.time ? "Uhrzeit noch nicht bekannt, bis dahin gilt die Nachtruhe nicht."
    : "Uhrzeit am Gerät: " + d.time + (d.quiet_active ? ", Nachtruhe aktiv." : ", Nachtruhe gerade nicht aktiv.");
});
$("spk-example").textContent =
  'system.Exec("wget -q -O /dev/null \'http://' + location.host + '/api/gong?sound=dingdong\'");';
$("spk-test").addEventListener("click", async () => {
  const msg = $("spk-msg"), btn = $("spk-test");
  btn.disabled = true;
  try {
    const r = await fetch("/api/speaker/test?sound=" + $("spk-sound").value, { method: "POST" });
    if (!r.ok) throw new Error("HTTP " + r.status);
    const res = (await r.json()).result;
    msg.textContent = res === "played" ? "Ton wird gespielt" : res === "busy" ? "Es warten schon mehrere Töne" : "Kein Audio-Chip gefunden";
    msg.className = "config-msg" + (res === "played" ? "" : " error");
  } catch (e) {
    msg.textContent = "Test fehlgeschlagen: " + e.message;
    msg.className = "config-msg error";
  } finally { btn.disabled = false; }
});
function loadSettings() { loadDisplay(); loadSpeaker(); }
setTimeout(loadSettings, 500);
setInterval(() => { if ($("tab-btn-settings").classList.contains("active")) loadSettings(); }, 5000);

// ============ Debug-Console (Polling /api/log?since=N) ============
let logSeq = 0;
let logTimer = null;
let logPaused = false;
const logPane    = $("console-pane");
const logState   = $("console-state");
const logInfo    = $("console-info");
const logScroll  = $("log-autoscroll");

function setLogState(cls, txt) {
  logState.classList.remove("ready", "live", "paused", "dead", "boot", "idle", "err");
  logState.classList.add(cls);
  logState.textContent = txt;
}

function escHTML(s) {
  return s.replace(/[&<>]/g, c => ({"&":"&amp;","<":"&lt;",">":"&gt;"}[c]));
}

function levelClass(msg) {
  if (msg.startsWith("E "))      return "ll-e";
  if (msg.startsWith("W "))      return "ll-w";
  if (msg.startsWith("D "))      return "ll-d";
  if (msg.startsWith("I "))      return "ll-i";
  // ESP_LOG-style "I (12345) tag: …"
  const m = msg.match(/^([IWED]) \((\d+)\) /);
  if (m) return "ll-" + m[1].toLowerCase();
  return "";
}

function appendLine(seq, ts, msg) {
  const span = document.createElement("span");
  const cls  = levelClass(msg);
  if (cls) span.className = cls;
  span.innerHTML = `<span class="ll-ts">${ts.toString().padStart(8," ")}</span>${escHTML(msg)}\n`;
  logPane.appendChild(span);
  // Trim to last ~600 lines visually
  while (logPane.childNodes.length > 600) {
    logPane.removeChild(logPane.firstChild);
  }
}

async function logTick() {
  if (logPaused) { logTimer = setTimeout(logTick, 1500); return; }
  try {
    const r = await fetch("/api/log?since=" + logSeq, { cache: "no-store" });
    if (!r.ok) throw new Error("HTTP " + r.status);
    const j = await r.json();

    if (logSeq === 0 && j.head > 0) {
      // First poll: clear placeholder, ask for the buffer-window-tail.
      logPane.textContent = "";
      logSeq = Math.max(0, j.oldest);
      // We'll get the actual lines on the next iteration; loop fast.
      setTimeout(logTick, 50);
      return;
    }

    if (j.lines && j.lines.length) {
      for (const e of j.lines) appendLine(e.seq, e.ts, e.msg);
      logSeq = j.head;
      if (logScroll.checked) logPane.scrollTop = logPane.scrollHeight;
    } else {
      logSeq = j.head;
    }
    setLogState("live", "live · seq " + j.head);
    logInfo.className = "config-msg";
    logInfo.textContent = `head=${j.head}  oldest=${j.oldest}`;
  } catch (e) {
    setLogState("dead", "API offline");
    logInfo.className = "config-msg error";
    logInfo.textContent = "Fehler: " + e.message;
  }
  logTimer = setTimeout(logTick, 1000);
}
function logTickSoon() {
  if (logTimer) return;
  logTimer = setTimeout(logTick, 50);
}

$("btn-log-clear").addEventListener("click", () => {
  logPane.textContent = "";
});

// ============ TX-Master radios ============
function postTxMaster(value) {
  return postInput("tx", "/api/bridge/master", { sink: value }, "TX-Master setzen");
}
document.querySelectorAll('input[name=tx-master]').forEach(r => {
  r.addEventListener("change", (ev) => {
    if (ev.target.checked) postTxMaster(ev.target.value);
  });
});

// ============ RPI-RF-MOD LED (HB-RF-ETH Typ 3) ============
// Drei Punkte in der HB-RF-ETH-Kachel spiegeln die RGB-LED des Funkmoduls.
// Klick auf einen Punkt toggelt die Farbe per POST /api/led (Hardware-Test).
// OpenCCU schreibt die LED laufend neu, deshalb hält die Firmware die
// Testfarbe 5 s (hold_ms) und wendet danach das letzte CCU-Kommando an.
let __led_state = { r: false, g: false, b: false };
const LED_SRC_NAMES = { boot: "Boot", local: "lokal", host: "CCU", api: "Test" };
function renderLed(led) {
  __led_state = { r: !!led.r, g: !!led.g, b: !!led.b };
  const dots = $("st-hb-led");
  dots.classList.toggle("led-disabled", !led.enabled);
  dots.querySelectorAll(".led-dot").forEach(d => d.classList.toggle("on", !!led[d.dataset.led]));
  $("st-hb-led-src").textContent = led.enabled
    ? (LED_SRC_NAMES[led.src] || led.src) + (led.hold ? " (Hold)" : "") + " · " + led.host_cmds + " CCU-Cmds"
    : "nicht beschaltet";
}
function postLed(next) {
  return postInput("led", "/api/led", Object.assign({ hold_ms: 5000 }, next), "LED schalten");
}
$("st-hb-led").addEventListener("click", (ev) => {
  const dot = ev.target.closest(".led-dot");
  if (!dot || $("st-hb-led").classList.contains("led-disabled")) return;
  const next = Object.assign({}, __led_state);
  next[dot.dataset.led] = !next[dot.dataset.led];
  __led_state = next;
  dot.classList.toggle("on", next[dot.dataset.led]);
  postLed(next);
});

// Initial + interval
tick();
setInterval(tick, 2000);
// Console-Tab-Polling startet nur wenn der Tab aktiviert ist (s.o.).

// ───── Online-Update-Check ─────────────────────────────────────────────
// Beim Page-Load 1× refresh=1 anstoßen (Device fetcht install.busware.de/
// rfnethm/manifest.json), danach alle 6 h cached neu prüfen.  Wenn
// update_available true ist, brand-update-Badge in der Navbar zeigen
// und mit der gefundenen Version beschriften.
async function checkForUpdate(forceRefresh) {
  try {
    const url = forceRefresh ? "/api/update/check?refresh=1" : "/api/update/check";
    const r = await fetch(url, { cache: "no-store" });
    if (!r.ok) return;
    const j = await r.json();
    const el = $("brand-update");
    if (!el) return;
    if (j.update_available && j.available) {
      el.textContent = "⬆ v" + j.available;
      el.title = `Neuere Firmware v${j.available} verfügbar (aktuell v${j.current}). Klick öffnet den Webflasher.`;
      el.classList.remove("brand-update-hidden");
    } else {
      el.classList.add("brand-update-hidden");
    }
  } catch (e) { /* network failure: badge bleibt hidden */ }
}
// Initial-Check kurz nach Boot warten (WiFi muss up sein), dann
// periodisch alle 6 h.
setTimeout(() => checkForUpdate(true), 2500);
setInterval(() => checkForUpdate(true), 6 * 60 * 60 * 1000);

// ───── Theme-Toggle ─────────────────────────────────────────────────────
// Inline-Script im <head> setzt data-theme schon vor dem ersten Paint
// (FOUC-frei) und nutzt localStorage 'rfnethm-theme'.  Hier nur noch:
//   1) Toggle-Button verdrahten — schaltet light↔dark + persist
//   2) OS-Wechsel beobachten — wird nur dann angewendet wenn der User
//      keine explizite Wahl getroffen hat (= localStorage leer)
const THEME_KEY = "rfnethm-theme";
function applyTheme(t) {
  document.documentElement.setAttribute("data-theme", t === "dark" ? "dark" : "light");
}
const themeBtn = $("theme-toggle");
if (themeBtn) {
  themeBtn.addEventListener("click", () => {
    const cur = document.documentElement.getAttribute("data-theme") === "dark" ? "dark" : "light";
    const next = cur === "dark" ? "light" : "dark";
    applyTheme(next);
    try { localStorage.setItem(THEME_KEY, next); } catch (e) {}
  });
}
if (window.matchMedia) {
  const mq = window.matchMedia("(prefers-color-scheme: dark)");
  // moderner Listener — Safari < 14 hatte addListener, hier ignorieren.
  if (mq.addEventListener) {
    mq.addEventListener("change", (ev) => {
      let stored = null;
      try { stored = localStorage.getItem(THEME_KEY); } catch (e) {}
      if (stored !== "light" && stored !== "dark") {
        applyTheme(ev.matches ? "dark" : "light");
      }
    });
  }
}

// Persistent boot evidence is fetched separately, never piling up requests.
let diagnosticsBusy = false;
async function pollDiagnostics() {
  if (diagnosticsBusy) return;
  diagnosticsBusy = true;
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 3000);
  const ledNames = {boot:"Weiß: Start",wifi_wait:"Blau: WLAN fehlt",usb_wait:"Gelb: Funkinterface fehlt",ccu_wait:"Cyan: CCU fehlt",ready:"Grüner Herzschlag",ota:"Violett: Update",error:"Rot: Fehler"};
  const errors = {none:"Keiner gespeichert",usb_error:"USB",wifi_timeout:"WLAN",ccu_lost:"CCU-Verbindung",radio_timeouts:"Funk-Sendetimeouts",progress_stalled:"Task/Startphase steht"};
  try {
    const r = await fetch("/api/diagnostics", {cache:"no-store",signal:controller.signal});
    if (!r.ok) throw new Error("diagnostics " + r.status);
    const d = await r.json(), c = d.current;
    $("diag-led").textContent = (ledNames[d.led_state] || d.led_state) + (d.blink_code ? " · " + d.blink_code + "×" : "") + (d.board_led_ready ? "" : " · LED nicht verfügbar");
    $("diag-boot").textContent = "#" + c.boot + " / " + c.reset_reason_name;
    $("diag-phase").textContent = c.phase;
    $("diag-error").textContent = (errors[c.last_error] || c.last_error) + (c.detail ? " (" + c.detail + ")" : "");
    $("diag-wifi").textContent = d.wifi_disconnects + " · letzter Grund " + c.wifi_reason;
    $("diag-usb").textContent = d.usb_failures;
    $("diag-storage").textContent = d.storage_error ? "Fehler " + d.storage_error : "OK";
    if(d.runtime) {
      const t=d.runtime;
      $("diag-runtime").textContent=t.stalled_task ? "Steht: " + t.stalled_task : "Lebenszeichen vorhanden";
      $("diag-rssi").textContent=t.wifi_rssi + " dBm · " + t.wifi_state_reconciliations + " Statuskorrekturen";
      $("diag-queue").textContent="Maximum " + t.rx_queue_highwater + "/8 · verworfen " + t.rx_dropped_bytes + " B";
      $("diag-tx").textContent=(t.usb_tx_active ? "Aktiv seit " + t.usb_tx_active_ms + " ms" : "Letztes " + t.usb_tx_last_ms + " ms") + " · Fehler " + t.usb_tx_errors + " · " + t.usb_tx_owner;
      $("diag-memory").textContent=fmtBytes(t.heap_free) + " / " + fmtBytes(t.heap_min) + " / " + fmtBytes(t.heap_largest);
      const lines=t.tasks.filter(x=>x.watched).map(x=>x.name + ": " + x.age_ms + " ms seit Lebenszeichen");
      if(t.last_fault) lines.push("Letzter gespeicherter Laufzeitfehler: Boot #" + t.last_fault.boot + " bei " + t.last_fault.uptime_s + " s · " + (t.last_fault.stalled_task || "USB/Heap") + " · Heap " + fmtBytes(t.last_fault.heap_free));
      for(const x of t.runtime_samples) lines.push("Boot #" + x.boot + " · " + x.uptime_s + " s · Heap " + fmtBytes(x.heap_free) + " · " + (x.stalled_task || "kein Stillstand"));
      $("diag-runtime-history").textContent=lines.join("\n");
    }
    $("diag-history").textContent = d.previous_boots.map(b => "#" + b.boot + " · " + b.reset_reason_name + " · " + b.phase + " · " + (errors[b.last_error] || b.last_error) + " · letzter gespeicherter Stand " + b.uptime_checkpoint_s + " s").join("\n") || "Noch kein vorheriger Start gespeichert";
  } catch (e) { $("diag-led").textContent = "Diagnose nicht erreichbar"; }
  finally { clearTimeout(timer); diagnosticsBusy = false; }
}
$("btn-diag-refresh").addEventListener("click", pollDiagnostics);
setTimeout(pollDiagnostics, 1500);
setInterval(pollDiagnostics, 10000);
