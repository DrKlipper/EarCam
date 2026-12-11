// txw-prog (ESP-IDF): JTAG2-Programmer für Taixin TXW81x auf dem ESP32-C3 SuperMini.
// Portiert aus github.com/DIGIALLL/txw81x-jtag2-esp32c3 (fw/txw-prog/txw-prog.ino, MIT).
// Das Befehlsprotokoll über USB ist unverändert, damit tools/txwprog.py aus dem Original läuft.
// Abweichung: Die Blockbefehle erwarten nicht fest die HID des TXW817 (0x14039322), sondern den
// Wert, den "!hid" zweimal gleich und ohne Paritätsfehler vom angeschlossenen Chip liest.
//
// Verdrahtung EarCam (TXW816-Otoskop):
//   CLK-Pad -> GPIO7 (HCK)   TMS-Pad -> GPIO5 (HDA)   GND -> GND
//   DP-Pad (UART-TX der Kamera, optional) -> GPIO20
//
// Befehle vom PC (Zeile, beginnt mit '!'):
//   !baud 921600   Baudrate des Kamera-Logs        !auto        Baudrate suchen
//   !rx <gpio>     Eingang für das Kamera-Log      !info        Pin, Baudrate, Zähler
//   !jinit, !hid, !dbg, !mrd, !wblkf, !rblkf, !call ...  JTAG2-Befehle, siehe jcmd()
// Alles andere wird verworfen (zur Kamera wird nichts gesendet).

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "esp_system.h"
#include "jtag2.h"

static bool logOn = true;
static uint32_t expectHid = 0x14039322;  // wird von "!hid" mit dem Wert des angeschlossenen Chips ersetzt

static int PIN_RX = 20;                  // Eingang für das Log der Kamera; TX wird nicht benutzt
static const int PIN_LED = 8;            // blaue LED, aktiv low
static const uart_port_t CAM_UART = UART_NUM_1;

static uint32_t baud = 921600;           // EarCam: die Original-Firmware des Otoskops loggt mit 921600 (Original: 115200)
static uint32_t rxBytes = 0;
static bool uartReady = false;
static std::string cmd;
static bool inCmd = false;

// ---- USB (USB-Serial-JTAG des C3) ----
// maxTries x 10 ms: Antworten dürfen 2 s warten, das Kamera-Log nur 20 ms (liest am PC niemand mit,
// soll es die Befehlsschleife nicht aufhalten). Kein usb_serial_jtag_is_connected() mehr: Diese
// Erkennung über SOF-Pakete hat einmal mitten im I2C-Scan eine Antwort verworfen.
static void usbWrite(const void* p, size_t n, int maxTries = 200) {
  const uint8_t* b = (const uint8_t*)p;
  size_t o = 0;
  for (int tries = 0; o < n && tries < maxTries;) {
    int w = usb_serial_jtag_write_bytes(b + o, n - o, pdMS_TO_TICKS(10));
    if (w > 0) o += w; else tries++;
  }
}

static void out(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char* fmt, ...) {
  char b[600];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  if (n <= 0) return;
  if (n >= (int)sizeof b) n = sizeof b - 1;
  usbWrite(b, n);
}

// ---- UART für das Log der Kamera ----
static void openUart(uint32_t b) {
  // EarCam: KEIN Pull-up (Original: INPUT_PULLUP). Über den Pull-up nach 3,3 V und die Schutzdioden im
  // Kamera-Chip hat der C3 die ausgeschaltete Kamera mitversorgt; sie startete erst nach Akku-Abklemmen wieder.
  pinMode(20, INPUT); pinMode(21, INPUT);
  if (!uartReady) {
    uart_config_t c = {};
    c.baud_rate = (int)b;
    c.data_bits = UART_DATA_8_BITS;
    c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1;
    c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    c.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(CAM_UART, 8192, 0, 0, nullptr, 0);
    uart_param_config(CAM_UART, &c);
    uartReady = true;
  } else {
    uart_set_baudrate(CAM_UART, b);
  }
  uart_set_pin(CAM_UART, UART_PIN_NO_CHANGE, PIN_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  gpio_pullup_dis((gpio_num_t)PIN_RX);     // uart_set_pin schaltet für RX selbst einen Pull-up ein
  gpio_pulldown_dis((gpio_num_t)PIN_RX);
  uart_flush_input(CAM_UART);
  baud = b;
}

// "Lesbarkeit" des Datenstroms: Anteil druckbarer ASCII-Zeichen + \r\n\t
static int scoreBaud(uint32_t b, uint32_t ms) {
  openUart(b);
  uint32_t t0 = millis(), n = 0, good = 0;
  uint8_t buf[256];
  while (millis() - t0 < ms) {
    int r = uart_read_bytes(CAM_UART, buf, sizeof buf, pdMS_TO_TICKS(20));
    for (int i = 0; i < r; i++) {
      int c = buf[i];
      n++;
      if ((c >= 0x20 && c < 0x7f) || c == '\r' || c == '\n' || c == '\t') good++;
    }
  }
  if (n < 16) return -1;
  return (int)(good * 100 / n);
}

static void autoBaud() {
  static const uint32_t cand[] = {115200, 921600, 1500000, 2000000, 460800, 230400, 57600};
  out("[txw-prog] auto: Kamera während der Suche ein paarmal ein- oder ausschalten\n");
  uint32_t best = 0; int bestScore = -1;
  for (uint32_t b : cand) {
    int s = scoreBaud(b, 3000);
    out("[txw-prog]   %7u: %s%d%%\n", (unsigned)b, s < 0 ? "keine Daten " : "", s < 0 ? 0 : s);
    if (s > bestScore) { bestScore = s; best = b; }
  }
  if (bestScore < 0) { out("[txw-prog] auf keiner Baudrate Daten\n"); openUart(921600); return; }
  openUart(best);
  out("[txw-prog] gewählt %u (%d%%)\n", (unsigned)best, bestScore);
}

// ---- Befehle ----
static uint32_t num(const std::string& s) { return (uint32_t)strtoul(s.c_str(), nullptr, 0); }

// Zerlegt c an Leerzeichen in höchstens maxn Wörter (wie im Original: leere Wörter fallen weg)
static int split(const std::string& c, std::string* a, int maxn) {
  int n = 0; size_t i = 0;
  while (n < maxn && i < c.size()) {
    while (i < c.size() && c[i] == ' ') i++;
    if (i >= c.size()) break;
    size_t j = c.find(' ', i);
    if (j == std::string::npos) j = c.size();
    a[n++] = c.substr(i, j - i);
    i = j;
  }
  return n;
}

static bool startsWith(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }

static void jcmd(const std::string& c) {
  using namespace jtag2;
  std::string a[4];
  int n = split(c, a, 4);
  const std::string& k = a[0];
  if (k == "!log")         { logOn = num(a[1]); out("[j] log=%d\n", logOn); }
  else if (k == "!jpins")  { PIN_HCK = num(a[1]); PIN_HDA = num(a[2]); if (n > 3) PIN_RST = num(a[3]);
                             out("[j] HCK=%d HDA=%d RST=%d\n", PIN_HCK, PIN_HDA, PIN_RST); }
  else if (k == "!jprobe") { int pins[3] = {PIN_HCK, PIN_HDA, PIN_RST};
                             for (int i = 0; i < 3; i++) { int g = pins[i];
                               pinMode(g, INPUT_PULLUP); delay(5); int u = digitalRead(g);
                               pinMode(g, INPUT_PULLDOWN); delay(5); int d = digitalRead(g);
                               pinMode(g, INPUT);
                               out("[j] GPIO%d: pullup->%d pulldown->%d => %s\n", g, u, d,
                                   (u == 1 && d == 0) ? "offen (niemand treibt)" : (u == d ? (u ? "auf 1 gehalten" : "auf 0 gehalten") : "?")); } }
  else if (k == "!jcatch") { uint32_t ms = n > 1 ? num(a[1]) : 15000; uint32_t t0 = millis(), tries = 0; bool ok = false;
                             begin();
                             while (millis() - t0 < ms) { lineReset(60); uint32_t v = hadRead(HID); tries++;
                               if (v != 0xffffffff && v != 0) {
                                 out("[j] CATCH t=%ums try=%u HID=0x%08x parityErr=%d\n", (unsigned)(millis() - t0), (unsigned)tries, (unsigned)v, lastParityErr);
                                 uint32_t h = hadRead(HSR); out("[j] HSR=0x%08x pe=%d\n", (unsigned)h, lastParityErr); ok = true; break; } }
                             if (!ok) out("[j] catch: keine Antwort in %u ms (%u Versuche)\n", (unsigned)ms, (unsigned)tries); }
  else if (k == "!jbrute") { uint32_t ms = n > 1 ? num(a[1]) : 40000; uint32_t t0 = millis(), rounds = 0; bool ok = false;
                             const int G[4] = {4, 5, 6, 7};
                             while (!ok && millis() - t0 < ms) { rounds++;
                               for (int i = 0; i < 4 && !ok; i++) for (int j = 0; j < 4 && !ok; j++) { if (i == j) continue;
                                 for (int q = 0; q < 4; q++) pinMode(G[q], INPUT);
                                 PIN_HCK = G[i]; PIN_HDA = G[j]; PIN_RST = 3;   // RST auf einen freien Pin
                                 pinMode(PIN_HCK, OUTPUT); digitalWrite(PIN_HCK, HIGH); dirOut();
                                 lineReset(60); uint32_t v = hadRead(HID); int pe = lastParityErr;
                                 if (v != 0xffffffff && v != 0) { uint32_t v2 = hadRead(HID);
                                   out("[j] HIT t=%ums HCK=GPIO%d HDA=GPIO%d HID=0x%08x pe=%d, Wiederholung 0x%08x pe=%d\n",
                                       (unsigned)(millis() - t0), PIN_HCK, PIN_HDA, (unsigned)v, pe, (unsigned)v2, lastParityErr);
                                   if (v2 == v) ok = true; } } }
                             for (int q = 0; q < 4; q++) pinMode(G[q], INPUT);
                             if (!ok) out("[j] brute: keine Antwort in %u ms (%u Runden)\n", (unsigned)ms, (unsigned)rounds); }
  else if (k == "!dbg")    { bool ok = enterDebug(); out("[j] debug=%d HSR=0x%08x\n", ok, (unsigned)hadRead(HSR)); }
  else if (k == "!csr")    { out("[j] CSR=0x%08x\n", (unsigned)hadRead(CSR)); }
  else if (k == "!regr")   { uint8_t r = num(a[1]); uint32_t v = regRead(r); out("[j] r%u=0x%08x\n", r, (unsigned)v); }
  else if (k == "!regw")   { uint8_t r = num(a[1]); uint32_t v = num(a[2]); regWrite(r, v); out("[j] r%u<=0x%08x\n", r, (unsigned)v); }
  else if (k == "!mrd")    { uint32_t ad = num(a[1]); uint32_t cnt = n > 2 ? num(a[2]) : 4;
                             for (uint32_t i = 0; i < cnt; i++) { uint32_t v = cpuRead32(ad + 4 * i);
                               if (i % 4 == 0) out("%s%08x:", i ? "\n" : "", (unsigned)(ad + 4 * i));
                               out(" %08x", (unsigned)v); }
                             out("\n[j] retries=%u\n", (unsigned)readRetries); readRetries = 0; }
  else if (k == "!x")      { uint16_t ins = num(a[1]); execPlain(ins); out("[j] exec 0x%04x HSR=0x%08x\n", ins, (unsigned)lastHsr); }
  else if (k == "!mwr")    { uint32_t ad = num(a[1]), v = num(a[2]); regWrite(1, ad); regWrite(2, v); execPlain(0xb140); execPlain(0xb140);
                             out("[j] [0x%08x]<=0x%08x\n", (unsigned)ad, (unsigned)v); }
  else if (k == "!hcrrun") { hcrRun = num(a[1]); out("[j] hcrRun=0x%x\n", (unsigned)hcrRun); }
  else if (k == "!csrrun") { csrRunOr = num(a[1]); out("[j] csrRunOr=0x%x\n", csrRunOr); }
  else if (k == "!go")     { uint32_t pc = num(a[1]); uint32_t to = n > 2 ? num(a[2]) : 1000; int t = runTo(pc, to);
                             out("[j] go 0x%08x -> %d ms, HSR=0x%08x PC=0x%08x\n", (unsigned)pc, t, (unsigned)hadRead(HSR), (unsigned)hadRead(PC)); }
  else if (k == "!wblk")   { // !wblk addr hexwords (ohne Leerzeichen, je 8 Zeichen)
                             uint32_t ad = num(a[1]); const std::string& h = a[2]; uint32_t nw = h.length() / 8; static uint32_t w[128];
                             if (nw > 128) nw = 128;
                             for (uint32_t i = 0; i < nw; i++) w[i] = strtoul(h.substr(i * 8, 8).c_str(), nullptr, 16);
                             blkWrite(ad, w, nw); static uint32_t r[128]; blkRead(ad, r, nw); uint32_t bad = 0;
                             for (uint32_t i = 0; i < nw; i++) if (r[i] != w[i]) bad++;
                             out("[j] wblk 0x%08x n=%u bad=%u\n", (unsigned)ad, (unsigned)nw, (unsigned)bad); }
  else if (k == "!rblk")   { uint32_t ad = num(a[1]); uint32_t nw = num(a[2]); if (nw > 256) nw = 256; static uint32_t r[256];
                             blkRead(ad, r, nw);
                             static char ob[2200]; int L = snprintf(ob, sizeof ob, "[j] rblk 0x%08x ", (unsigned)ad);
                             for (uint32_t i = 0; i < nw; i++) L += snprintf(ob + L, sizeof ob - L, "%08x", (unsigned)r[i]);
                             ob[L++] = '\n'; usbWrite(ob, L); }
  else if (k == "!call")   { // !call fn a0 a1 a2 [timeout]
                             std::string b[7]; int m = split(c, b, 7);
                             int ms = 0; uint32_t r0 = callFn(num(b[1]), num(b[2]), num(b[3]), num(b[4]), 0x20040000, 0x20003000, m > 5 ? num(b[5]) : 2000, &ms);
                             out("[j] call 0x%08x -> r0=0x%08x %d ms PC=0x%08x\n", (unsigned)num(b[1]), (unsigned)r0, ms, (unsigned)hadRead(PC)); }
  else if (k == "!wblkf")  { // !wblkf addr <hex der Worte XOR 0x9E3779B9*(i+1)> s<Summe>
                             uint32_t ad = num(a[1]); const std::string& h = a[2]; uint32_t nw = h.length() / 8; static uint32_t w[128], rb[128];
                             if (nw > 128) nw = 128;
                             uint32_t sum = 0;
                             for (uint32_t i = 0; i < nw; i++) { w[i] = strtoul(h.substr(i * 8, 8).c_str(), nullptr, 16) ^ (0x9E3779B9u * (i + 1)); sum += w[i]; }
                             uint32_t want = a[3].length() > 1 ? strtoul(a[3].c_str() + 1, nullptr, 16) : 0;
                             if (sum != want || h.length() % 8) { out("[j] wblkf ERR sum\n"); }
                             else {
                               blkWriteFast(ad, w, nw); blkReadFast(ad, rb, nw); uint32_t bad = 0;
                               for (uint32_t i = 0; i < nw; i++) if (rb[i] != w[i]) bad++;
                               uint32_t hid = hadRead(HID);
                               if (hid != expectHid) { lineReset(); bad = 9999; }
                               out("[j] wblkf 0x%08x n=%u bad=%u\n", (unsigned)ad, (unsigned)nw, (unsigned)bad);
                             } }
  else if (k == "!rblkf")  { uint32_t ad = num(a[1]); uint32_t nw = num(a[2]); if (nw > 256) nw = 256; static uint32_t r[256];
                             blkReadFast(ad, r, nw);
                             static char ob[2200]; int L;
                             uint32_t hid = hadRead(HID);
                             if (hid != expectHid) {          // Leitung aus dem Takt: Daten unbrauchbar
                               lineReset(); L = snprintf(ob, sizeof ob, "[j] rblkf ERR hid=0x%08x", (unsigned)hid);
                             } else {
                               // Worte mit Maske XOR-verknüpft (lange gleiche Zeichenfolgen gingen über USB verloren), + Summe
                               L = snprintf(ob, sizeof ob, "[j] rblkf 0x%08x ", (unsigned)ad); uint32_t sum = 0;
                               for (uint32_t i = 0; i < nw; i++) { sum += r[i];
                                 L += snprintf(ob + L, sizeof ob - L, "%08x", (unsigned)(r[i] ^ (0x9E3779B9u * (i + 1)))); }
                               L += snprintf(ob + L, sizeof ob - L, " s%08x", (unsigned)sum);
                             }
                             ob[L++] = '\n';
                             usbWrite(ob, L); }
  else if (k == "!jnop")   { nopLoops = num(a[1]); out("[j] nop=%u\n", (unsigned)nopLoops); }
  else if (k == "!jinit")  { begin(); lineReset(); out("[j] init: HCK=GPIO%d HDA=GPIO%d RST=GPIO%d, Leitung zurückgesetzt\n", PIN_HCK, PIN_HDA, PIN_RST); }
  else if (k == "!jrel")   { release(); out("[j] Leitungen losgelassen\n"); }
  else if (k == "!jreset") { lineReset(n > 1 ? num(a[1]) : 80); out("[j] line reset\n"); }
  else if (k == "!jspeed") { halfUs = num(a[1]); out("[j] halfUs=%u\n", (unsigned)halfUs); }
  else if (k == "!jidle")  { idleClk = num(a[1]); out("[j] idle=%u\n", idleClk); }
  else if (k == "!jpad")   { padTo32 = num(a[1]); out("[j] pad32=%d\n", padTo32); }
  else if (k == "!hid")    { uint32_t v = hadRead(HID); int pe = lastParityErr; uint32_t v2 = hadRead(HID);
                             if (!pe && !lastParityErr && v == v2 && v != 0 && v != 0xffffffff) expectHid = v;
                             out("[j] HID=0x%08x parityErr=%d\n", (unsigned)v, pe); }
  else if (k == "!hr")     { uint8_t rs = num(a[1]); uint8_t b = n > 2 ? num(a[2]) : 32;
                             uint32_t v = hadRead(rs, b); out("[j] HAD[0x%02x]=0x%08x parityErr=%d\n", rs, (unsigned)v, lastParityErr); }
  else if (k == "!hw")     { uint8_t rs = num(a[1]); uint32_t v = num(a[2]); hadWrite(rs, v); out("[j] HAD[0x%02x]<=0x%08x\n", rs, (unsigned)v); }
  else if (k == "!rd")     { uint32_t ad = num(a[1]); uint32_t cnt = n > 2 ? num(a[2]) : 4;
                             for (uint32_t i = 0; i < cnt; i++) { uint32_t v = memRead32(ad + 4 * i);
                               if (i % 4 == 0) out("%s%08x:", i ? "\n" : "", (unsigned)(ad + 4 * i));
                               out(" %08x%s", (unsigned)v, lastParityErr ? "!" : ""); }
                             out("\n"); }
  else if (k == "!rst")    { if (a[1] == "z") pinMode(PIN_RST, INPUT); else { pinMode(PIN_RST, OUTPUT); digitalWrite(PIN_RST, num(a[1])); }
                             out("[j] RST=%s\n", a[1].c_str()); }
  else out("[j] Befehle: !jinit !jrel !jreset [n] !jspeed us !jidle n !jpad 0|1 !hid !hr rs [bits] !hw rs val !rd addr [n] !rst 0|1|z !log 0|1\n");
}

static void handleCmd(std::string c) {
  while (!c.empty() && (c.back() == ' ' || c.back() == '\t')) c.pop_back();
  if (startsWith(c, "!baud")) {
    uint32_t b = atoi(c.c_str() + 5);
    if (b >= 1200) { openUart(b); out("[txw-prog] baud=%u\n", (unsigned)b); }
    else out("[txw-prog] Fehler: !baud <Baudrate>\n");
  } else if (startsWith(c, "!rx")) {
    int p = atoi(c.c_str() + 3);
    // jeder GPIO außer USB (18/19)
    if (p >= 0 && p <= 21 && p != 18 && p != 19) { PIN_RX = p; openUart(baud); out("[txw-prog] rx=GPIO%d\n", p); }
    else out("[txw-prog] Fehler: !rx <GPIO 0..21, außer 18/19>\n");
  } else if (startsWith(c, "!j") || startsWith(c, "!h") || startsWith(c, "!rd") || startsWith(c, "!rst") || startsWith(c, "!dbg") ||
             startsWith(c, "!csr") || startsWith(c, "!reg") || startsWith(c, "!mrd") || startsWith(c, "!x") || startsWith(c, "!mwr") ||
             startsWith(c, "!go") || startsWith(c, "!csrrun") || startsWith(c, "!hcr") || startsWith(c, "!wblk") || startsWith(c, "!rblk") ||
             startsWith(c, "!call") || startsWith(c, "!log")) {
    jcmd(c);
  } else if (c == "!auto") {
    autoBaud();
  } else if (c == "!up") {
    out("[j] up=%u ms reset=%d\n", (unsigned)millis(), (int)esp_reset_reason());
  } else if (c == "!info") {
    out("[txw-prog] pin=GPIO%d baud=%u rx=%u\n", PIN_RX, (unsigned)baud, (unsigned)rxBytes);
  } else {
    out("[txw-prog] Befehle: !rx <gpio>, !baud N, !auto, !info\n");
  }
}

extern "C" void app_main(void) {
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, HIGH);
  usb_serial_jtag_driver_config_t uc = {};
  uc.tx_buffer_size = 4096;
  uc.rx_buffer_size = 4096;
  usb_serial_jtag_driver_install(&uc);
  openUart(baud);
  delay(300);
  out("[txw-prog] Brücke UART GPIO%d -> USB, baud=%u. Befehle: !baud N, !auto, !info\n", PIN_RX, (unsigned)baud);

  uint8_t buf[256], ub[256];
  for (;;) {
    // UART (Log der Kamera) -> USB
    size_t avail = 0;
    uart_get_buffered_data_len(CAM_UART, &avail);
    if (avail > 0) {
      int n = uart_read_bytes(CAM_UART, buf, avail > sizeof buf ? sizeof buf : avail, 0);
      if (n > 0) {
        if (logOn) usbWrite(buf, n, 2);
        rxBytes += n;
        digitalWrite(PIN_LED, (rxBytes >> 6) & 1);
      }
    }
    // USB -> Befehle (wartet höchstens 1 ms, damit die Schleife die CPU nicht blockiert)
    int r = usb_serial_jtag_read_bytes(ub, sizeof ub, pdMS_TO_TICKS(1));
    for (int i = 0; i < r; i++) {
      char ch = (char)ub[i];
      if (!inCmd && ch == '!') { inCmd = true; cmd = "!"; continue; }
      if (inCmd) {
        if (ch == '\n' || ch == '\r') { handleCmd(cmd); inCmd = false; cmd.clear(); }
        else if (cmd.length() < 2200) cmd += ch;
      }
      // ohne '!' davor: verwerfen, zur Kamera wird nichts gesendet
    }
  }
}
