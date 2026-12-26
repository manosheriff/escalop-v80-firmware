/**
 * Escaloplab v80 Wi-Fi (ESP-01 on Serial0): Marlin's side of PROTOCOL.md (version 1)
 */
#include "../inc/MarlinConfig.h"

#if ENABLED(ESCALOPLAB_WIFI)

#if !HAS_MARLINUI_MENU || !HAS_MEDIA
  #error "ESCALOPLAB_WIFI needs the LCD menus and SD card support."
#endif

#include "escaloplab_wifi.h"
#include "../lcd/menu/menu_escaloplab_wifi.h"
#include "../MarlinCore.h"
#include "../module/temperature.h"
#include "../module/planner.h"
#include "../module/motion.h"
#include "../module/printcounter.h"
#include "../sd/cardreader.h"
#if ENABLED(HOST_ACTION_COMMANDS)
  #include "host_actions.h"
#endif
#if ENABLED(EMERGENCY_PARSER)
  #include "e_parser.h"
#endif
#ifdef __AVR__
  #include <util/crc16.h>
#endif

EscWifi escWifi;

bool             EscWifi::heard;
EscWifi::State   EscWifi::state;
uint8_t          EscWifi::state_seq;
char             EscWifi::ssid[ESC_WIFI_NAME_LEN + 1],
                 EscWifi::ap_name[ESC_WIFI_NAME_LEN + 1],
                 EscWifi::ip[16],
                 EscWifi::serial[9];
EscWifi::Scan    EscWifi::scan;
uint8_t          EscWifi::scan_count;
uint16_t         EscWifi::scan_got;
EscWifi::Net     EscWifi::nets[ESC_WIFI_MAX_NETS];
char             EscWifi::offer[12];
bool             EscWifi::offer_pending;
EscWifi::Stage   EscWifi::stage;
uint8_t          EscWifi::stage_pct, EscWifi::stage_seq, EscWifi::notice_seq, EscWifi::notice;
bool             EscWifi::settings_were_reset;
millis_t         EscWifi::boot_ms;

// One buffer for both raw transfers (M9110 packets, SD firmware blocks)
static uint8_t xfer_buf[512];
static char xfer_diag[120];                             // 1.9.16: the last transfer's damage report, sent once with M9100

//
// Text helpers
//

static int8_t hexval(const char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// Decode protocol hex ('-' = empty) into a display-safe string: printable ASCII is kept,
// every other UTF-8 character becomes one '?'. Truncated to 'len' characters.
// Returns false if 'hex' isn't valid hex (the command is then ignored).
static bool hex_to_display(const char *hex, char * const out, const uint8_t len) {
  if (!hex) return false;
  uint8_t n = 0;
  if (hex[0] == '-' && !hex[1]) { out[0] = '\0'; return true; }
  for (const char *h = hex; *h; h += 2) {
    const int8_t hi = hexval(h[0]), lo = h[1] ? hexval(h[1]) : -1;
    if (hi < 0 || lo < 0) return false;
  }
  for (const char *h = hex; *h && n < len; h += 2) {
    const uint8_t b = (hexval(h[0]) << 4) | hexval(h[1]);
    if (b >= 0x20 && b < 0x7F) out[n++] = char(b);
    else if (b < 0x80 || b >= 0xC0) out[n++] = '?';     // control byte, or the first byte of a UTF-8 character
    // 0x80..0xBF: UTF-8 continuation byte, already counted
  }
  out[n] = '\0';
  return true;
}

// Next space-separated token of 'p' (modified in place)
static char* token(char *&p) {
  while (*p == ' ') ++p;
  if (!*p) return nullptr;
  char * const s = p;
  while (*p && *p != ' ') ++p;
  if (*p) *p++ = '\0';
  return s;
}

static bool parse_int(const char *s, int32_t &v) {
  if (!s || !*s) return false;
  bool neg = false;
  if (*s == '-') { neg = true; ++s; if (!*s) return false; }
  int32_t r = 0;
  for (; *s; ++s) {
    if (*s < '0' || *s > '9' || r > 99999999L) return false;
    r = r * 10 + (*s - '0');
  }
  v = neg ? -r : r;
  return true;
}

// Copy 's' if it is only letters and digits and fits in 'size'
static bool copy_alnum(char * const dst, const char *s, const uint8_t size) {
  if (!s || !*s || strlen(s) >= size) return false;
  for (const char *c = s; *c; ++c)
    if (!((*c >= '0' && *c <= '9') || (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z'))) return false;
  strcpy(dst, s);
  return true;
}

static bool is_version(const char *s) {   // digits and dots only
  if (!s || !*s || strlen(s) > 11) return false;
  for (; *s; ++s) if (!((*s >= '0' && *s <= '9') || *s == '.')) return false;
  return true;
}

static bool is_ip(const char *s) {
  if (!s || !*s || strlen(s) > 15) return false;
  for (; *s; ++s) if (!((*s >= '0' && *s <= '9') || *s == '.')) return false;
  return true;
}

//
// Printer status, as reported to the ESP-01
//

bool EscWifi::is_printing() {
  return IS_SD_PRINTING() || IS_SD_PAUSED() || print_job_timer.isRunning() || print_job_timer.isPaused();
}

bool EscWifi::is_busy() {
  return thermalManager.degTargetHotend(0) > 0
      || thermalManager.degHotend(0) > 50
      #if HAS_HEATED_BED
        || thermalManager.degTargetBed() > 0
        || thermalManager.degBed() > 45
      #endif
      || planner.has_blocks_queued() || planner.movesplanned();
}

//
// Marlin -> ESP-01
//

// Lines for the ESP-01 always go to its port (Serial0): a command from the touch screen (Serial1) would otherwise
// send them back to the screen (TripleF3D 1.9.7)
#define TO_ESP() PORT_REDIRECT(SERIAL_PORTMASK(0))

void EscWifi::send(FSTR_P const line) {
  TO_ESP();
  SERIAL_ECHOPGM("//ESC:");
  SERIAL_ECHOLNF(line);
}

void EscWifi::send_info(const bool at_boot) {
  const bool sd = IS_SD_INSERTED() && card.isMounted();
  TO_ESP();
  SERIAL_ECHOLNPGM("//ESC:INFO proto=1 model=v80 fw=" ESCALOPLAB_FW_VERSION " variant=" ESCALOPLAB_VARIANT
    " sd=", int(sd), " printing=", int(is_printing()), " busy=", int(is_busy()), " boot=", int(at_boot));
}

void EscWifi::send_join(const uint8_t index, const char * const pass) {
  static const char hexdig[] PROGMEM = "0123456789ABCDEF";
  TO_ESP();
  SERIAL_ECHOPGM("//ESC:JOIN ", index, " ");
  if (!pass || !*pass) SERIAL_CHAR('-');
  else for (const char *c = pass; *c; ++c) {
    SERIAL_CHAR(char(pgm_read_byte(&hexdig[uint8_t(*c) >> 4])));
    SERIAL_CHAR(char(pgm_read_byte(&hexdig[uint8_t(*c) & 0xF])));
  }
  SERIAL_EOL();
}

void EscWifi::boot() {
  boot_ms = millis();
  send_info(true);
}

//
// Notices (M9108)
//
// TripleF3D 1.9.11: the touch screen's Firmware menu shows how the last update check went (M9120 FW)
static millis_t scan_list_ms;                       // when M9102 came (the touch screen's list, M9120 NETS)
enum TftFw : uint8_t { FW_IDLE, FW_CHECKING, FW_OK, FW_NONET, FW_FAIL, FW_DL, FW_NEW, FW_INSTALL, FW_DONE, FW_INSTFAIL };
static TftFw tft_fw = FW_IDLE;
//
static const char nt_nosd[]       PROGMEM = "NOSD",       tx_nosd[]       PROGMEM = "Insert the SD card to print over Wi-Fi",
                  nt_printing[]   PROGMEM = "PRINTING",   tx_printing[]   PROGMEM = "Printer is busy - can't receive a file while printing",
                  nt_uptodate[]   PROGMEM = "UPTODATE",   tx_uptodate[]   PROGMEM = "Firmware is up to date",
                  nt_nointernet[] PROGMEM = "NOINTERNET", tx_nointernet[] PROGMEM = "No internet - can't check for updates",
                  nt_dlfail[]     PROGMEM = "DLFAIL",     tx_dlfail[]     PROGMEM = "Firmware download failed. Try again later",
                  nt_sdfwbad[]    PROGMEM = "SDFWBAD",    tx_sdfwbad[]    PROGMEM = "This .hex file is not valid firmware",
                  nt_received[]   PROGMEM = "RECEIVED",   tx_received[]   PROGMEM = "Print file received";
static PGM_P const notice_codes[] PROGMEM = { nt_nosd, nt_printing, nt_uptodate, nt_nointernet, nt_dlfail, nt_sdfwbad, nt_received };
static PGM_P const notice_texts[] PROGMEM = { tx_nosd, tx_printing, tx_uptodate, tx_nointernet, tx_dlfail, tx_sdfwbad, tx_received };

PGM_P EscWifi::notice_text(const uint8_t code) {
  return code && code <= COUNT(notice_texts) ? (PGM_P)pgm_read_ptr(&notice_texts[code - 1]) : nullptr;
}

//
// ESP-01 -> Marlin: M9100 .. M9110
//
void EscWifi::gcode(const uint16_t codenum, char *arg) {
  static char empty[1];
  char *p = arg ? arg : empty;
  heard = true;

  switch (codenum) {

    case 9100:
      send_info(false);
      if (xfer_diag[0]) { TO_ESP(); SERIAL_ECHOLN(xfer_diag); xfer_diag[0] = '\0'; }  // 1.9.16: logged by the ESP-01
      break;

    case 9101: {                                        // M9101 <state> <a> <b>
      char * const st = token(p), * const a = token(p), * const b = token(p);
      if (!st) break;
      State s;
           if (!strcmp_P(st, PSTR("AP")))    s = W_AP;
      else if (!strcmp_P(st, PSTR("JOIN")))  s = W_JOIN;
      else if (!strcmp_P(st, PSTR("ON")))    s = W_ON;
      else if (!strcmp_P(st, PSTR("OFF")))   s = W_OFF;
      else if (!strcmp_P(st, PSTR("BADPW"))) s = W_BADPW;
      else break;
      char name[ESC_WIFI_NAME_LEN + 1];
      if (!hex_to_display(a, name, ESC_WIFI_NAME_LEN)) break;
      if (s == W_ON && !is_ip(b)) break;
      if (s == W_AP) strcpy(ap_name, name); else strcpy(ssid, name);
      if (s == W_ON) strcpy(ip, b); else if (s != W_JOIN) ip[0] = '\0';
      state = s;
      ++state_seq;
      EscWifiUI::on_state();
    } break;

    case 9102: {                                        // M9102 <count>
      int32_t n;
      if (!parse_int(token(p), n) || !WITHIN(n, 0, ESC_WIFI_MAX_NETS)) break;
      scan_count = n;
      scan_got = 0;
      scan_list_ms = millis();
      scan = n ? SCAN_LIST : SCAN_DONE;
      EscWifiUI::on_scan();
    } break;

    case 9103: {                                        // M9103 <index> <rssi> <lock> <ssidhex>
      if (scan != SCAN_LIST) break;
      int32_t idx, rssi, lock;
      if (!parse_int(token(p), idx) || !WITHIN(idx, 0, scan_count - 1)) break;
      if (!parse_int(token(p), rssi) || !parse_int(token(p), lock) || !WITHIN(lock, 0, 1)) break;
      Net &net = nets[idx];
      if (!hex_to_display(token(p), net.name, ESC_WIFI_NAME_LEN)) break;
      net.rssi = constrain(rssi, -127, 0);
      net.lock = lock;
      scan_got |= _BV(idx);
      if (scan_got == uint16_t(_BV(scan_count) - 1)) scan = SCAN_DONE;
      EscWifiUI::on_scan();
    } break;

    case 9104: {                                        // M9104 <version>
      const char * const v = token(p);
      if (!is_version(v)) break;
      strcpy(offer, v);
      offer_pending = true;
      tft_fw = FW_NEW;
      #if ENABLED(HOST_STATUS_NOTIFICATIONS)            // the touch screen can't show the LCD's offer page
        char msg[64];
        sprintf_P(msg, PSTR("Firmware %s available: Custom > Install update"), offer);
        hostui.notify(msg);
      #endif
    } break;

    case 9105: {                                        // M9105 <stage> <percent>
      const char * const st = token(p);
      int32_t pct;
      if (!st || !parse_int(token(p), pct)) break;
      Stage s;
           if (!strcmp_P(st, PSTR("DOWNLOAD"))) s = UP_DOWNLOAD;
      else if (!strcmp_P(st, PSTR("CHECK")))    s = UP_CHECK;
      else if (!strcmp_P(st, PSTR("INSTALL")))  s = UP_INSTALL;
      else break;
      stage = s;
      stage_pct = constrain(pct, 0, 100);
      tft_fw = s == UP_DOWNLOAD ? FW_DL : FW_INSTALL;
      ++stage_seq;
      if (s == UP_INSTALL) {                            // The ESP-01 resets the board within 2 s
        thermalManager.disable_all_heaters();
        quickstop_stepper();
        EscWifiUI::on_install();
      }
    } break;

    case 9106: {                                        // M9106 <OK|FAIL> <version>
      const char * const r = token(p), * const v = token(p);
      if (!r || !is_version(v)) break;
      const bool ok = !strcmp_P(r, PSTR("OK"));
      if (!ok && strcmp_P(r, PSTR("FAIL"))) break;
      tft_fw = ok ? FW_DONE : FW_INSTFAIL;
      EscWifiUI::on_result(ok, v);
    } break;

    case 9107: {                                        // M9107 <serial>
      const char * const s = token(p);
      if (s && s[0] == '-' && !s[1]) strcpy_P(serial, PSTR("-"));
      else copy_alnum(serial, s, sizeof(serial));
    } break;

    case 9108: {                                        // M9108 <code>
      const char * const c = token(p);
      if (!c) break;
      for (uint8_t i = 0; i < COUNT(notice_codes); ++i)
        if (!strcmp_P(c, (PGM_P)pgm_read_ptr(&notice_codes[i]))) {
          notice = i + 1;
          ++notice_seq;
          if (!strcmp_P(c, nt_uptodate))   tft_fw = FW_OK;
          if (!strcmp_P(c, nt_nointernet)) tft_fw = FW_NONET;
          if (!strcmp_P(c, nt_dlfail))     tft_fw = FW_FAIL;
          EscWifiUI::on_notice(notice);
          break;
        }
    } break;

    case 9110: M9110(p); break;

    default: break;                                     // M9109: not used, ignored
  }
}

//////////////////////////////////////////////////////////////////////////////////
// Raw transfers
//////////////////////////////////////////////////////////////////////////////////

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF): avr-libc's xmodem step is exactly this polynomial
static inline uint16_t crc_step(uint16_t crc, const uint8_t b) {
  #ifdef __AVR__
    return _crc_xmodem_update(crc, b);
  #else
    crc ^= uint16_t(b) << 8;
    for (uint8_t i = 0; i < 8; ++i) crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
    return crc;
  #endif
}

// One byte from Serial0, or -1 after 'timeout_ms'
static inline int16_t rx_byte(const uint16_t timeout_ms) {
  int c = MYSERIAL1.read();
  if (c >= 0) return c;
  const millis_t start = millis();
  for (;;) {
    if ((c = MYSERIAL1.read()) >= 0) return c;
    if (millis() - start >= timeout_ms) return -1;
  }
}

// Wait until the line has been quiet for 'quiet_ms' (gives up after 2 s of noise)
static void rx_wait_quiet(const uint16_t quiet_ms) {
  const millis_t start = millis();
  millis_t last = start;
  while (millis() - last < quiet_ms && millis() - start < 2000) {
    if (MYSERIAL1.read() >= 0) last = millis();
    hal.watchdog_refresh();
  }
}

static void rx_flush() { rx_wait_quiet(20); }

// A whole input line (without '\r' / '\n') or -1 after 'timeout_ms'. Keeps the watchdog fed.
static int16_t rx_line(char * const buf, const uint8_t size, const uint16_t timeout_ms) {
  uint8_t n = 0;
  const millis_t start = millis();
  for (;;) {
    const int c = MYSERIAL1.read();
    if (c < 0) {
      hal.watchdog_refresh();
      if (millis() - start >= timeout_ms) return -1;
      continue;
    }
    if (c == '\r') continue;
    if (c == '\n') { buf[n] = '\0'; return n; }
    if (n < size - 1) buf[n++] = char(c);
  }
}

static bool line_is(const char * const line, PGM_P word) {   // 'word' exactly, or 'word ...'
  const uint8_t n = strlen_P(word);
  return !strncmp_P(line, word, n) && (line[n] == '\0' || line[n] == ' ');
}

//
// M9110 <size> <name>: fast binary upload of a print file to the SD card (PROTOCOL.md section 9)
//
void EscWifi::M9120(char *arg) {
  static char empty[1];
  char *p = arg ? arg : empty;
  const char * const what = token(p);
  if (!what) return;
  char msg[64];
  auto say = [&](PGM_P fmt, const char * const a=nullptr) {
    sprintf_P(msg, fmt, a);
    SERIAL_ECHOLN(msg);
    TERN_(HOST_STATUS_NOTIFICATIONS, hostui.notify(msg));
  };

  // TripleF3D 1.9.7: the touch screen's Network menu (BTT TFT24 firmware, escaloplab/tft24) reads these "TF3D:"
  // lines; they go back to the port that asked, never to the ESP-01.
  //   M9120 INFO           -> TF3D:WIFI <NOMODULE|NONE|AP|JOIN|ON|OFF|BADPW> <ip|-> <offer|-> <ssid or hotspot name>
  //   M9120 SCAN           -> asks the ESP-01 for a scan (results with M9120 NETS)
  //   M9120 NETS           -> TF3D:NETS <done 0|1> <count>, then TF3D:NET <index> <rssi> <lock 0|1> <name>
  //   M9120 PWC / PW <hex> -> clear / append to the password (hex of its UTF-8 bytes, in pieces: G-code lines are short)
  //   M9120 JOIN <index>   -> join network <index> of the last scan with that password
  //   M9120 FW             -> TF3D:FW <installed> <IDLE|CHECKING|OK|NONET|FAIL|DL|NEW|INSTALL|DONE|INSTFAIL|NOMODULE> <percent> <offer|->
  static char tft_pass[ESC_WIFI_PASS_LEN + 1];
  if (!strcmp_P(what, PSTR("FW"))) {
    static const char fw_names[] PROGMEM = "IDLE\0CHECKING\0OK\0NONET\0FAIL\0DL\0NEW\0INSTALL\0DONE\0INSTFAIL";
    PGM_P st = PSTR("NOMODULE");
    if (heard) { st = fw_names; for (uint8_t i = 0; i < uint8_t(tft_fw); ++i) st += strlen_P(st) + 1; }
    SERIAL_ECHOPGM("TF3D:FW " ESCALOPLAB_FW_VERSION " ");
    serial_print_P(st);
    SERIAL_CHAR(' '); SERIAL_ECHO(int(stage_pct));
    SERIAL_CHAR(' '); SERIAL_ECHOLN(offer[0] ? offer : "-");
    return;
  }
  if (!strcmp_P(what, PSTR("INFO"))) {
    // 1.9.14: ask the ESP-01 for a fresh M9101 (at most every 5 s). Without it the state stays unknown after the
    // board restarts (e.g. a firmware update) and the touch screen said "Not connected" while Wi-Fi was on.
    static millis_t next_state_ask = 0;
    if (heard && (state == W_NONE || ELAPSED(millis(), next_state_ask))) {
      next_state_ask = millis() + 5000;
      send(F("STATE"));
    }
    static const char st_names[] PROGMEM = "NONE\0AP\0JOIN\0ON\0OFF\0BADPW";
    PGM_P st = PSTR("NOMODULE");
    if (heard) { st = st_names; for (uint8_t i = 0; i < uint8_t(state); ++i) st += strlen_P(st) + 1; }
    SERIAL_ECHOPGM("TF3D:WIFI ");
    serial_print_P(st);
    SERIAL_CHAR(' '); SERIAL_ECHO(ip[0] ? ip : "-");
    SERIAL_CHAR(' '); SERIAL_ECHO(offer[0] ? offer : "-");
    SERIAL_CHAR(' '); SERIAL_ECHOLN(state == W_AP ? ap_name : ssid);
    return;
  }
  //   (1.9.14: TF3D:NETS <done> <count> <stage: 0 idle, 1 asked the module, 2 receiving, 3 done>)
  if (!strcmp_P(what, PSTR("NETS"))) {
    if (scan == SCAN_LIST && scan_got && ELAPSED(millis(), scan_list_ms + 3000)) {
      uint8_t n = 0;                                  // keep the networks that arrived, in order
      for (uint8_t i = 0; i < scan_count; ++i) if (TEST(scan_got, i)) nets[n++] = nets[i];
      scan_count = n;
      scan = SCAN_DONE;
    }
    const bool done = scan == SCAN_DONE;
    SERIAL_ECHOLNPGM("TF3D:NETS ", int(done), " ", done ? int(scan_count) : 0, " ", int(scan));
    if (done) for (uint8_t i = 0; i < scan_count; ++i)
      SERIAL_ECHOLNPGM("TF3D:NET ", i, " ", nets[i].rssi, " ", int(nets[i].lock), " ", nets[i].name);
    return;
  }
  if (!strcmp_P(what, PSTR("PWC"))) { tft_pass[0] = '\0'; return; }
  if (!strcmp_P(what, PSTR("PW"))) {
    const char *h = token(p);
    size_t n = strlen(tft_pass);
    for (; h && h[0] && h[1] && n < ESC_WIFI_PASS_LEN; h += 2) {
      auto nib = [](const char c) -> int8_t { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                     : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
      const int8_t hi = nib(h[0]), lo = nib(h[1]);
      if (hi < 0 || lo < 0) break;
      tft_pass[n++] = char((hi << 4) | lo);
    }
    tft_pass[n] = '\0';
    return;
  }
  if (!strcmp_P(what, PSTR("SCAN"))) {
    if (!heard) { say(PSTR("No Wi-Fi module found")); return; }
    scan = SCAN_WAIT;
    scan_count = 0;
    send(F("SCAN"));
    return;
  }
  if (!strcmp_P(what, PSTR("JOIN"))) {
    int32_t idx;
    if (!heard) say(PSTR("No Wi-Fi module found"));
    else if (scan != SCAN_DONE || !parse_int(token(p), idx) || !WITHIN(idx, 0, scan_count - 1)) say(PSTR("Choose the network again"));
    else {
      send_join(idx, tft_pass);
      sprintf_P(msg, PSTR("Connecting to %s..."), nets[idx].name);
      SERIAL_ECHOLN(msg);
    }
    tft_pass[0] = '\0';
    return;
  }

  if (!strcmp_P(what, PSTR("STATUS"))) {
    if (!heard)                 say(PSTR("No Wi-Fi module found"));
    else switch (state) {
      case W_ON:   sprintf_P(msg, PSTR("Wi-Fi: %s  IP %s"), ssid, ip);
                   SERIAL_ECHOLN(msg); TERN_(HOST_STATUS_NOTIFICATIONS, hostui.notify(msg)); break;
      case W_AP:   say(PSTR("Wi-Fi setup: on your phone join %s"), ap_name); break;
      case W_JOIN: say(PSTR("Wi-Fi: connecting to %s"), ssid); break;
      default:     say(PSTR("Wi-Fi not connected")); break;
    }
    if (heard) send(F("STATE"));                         // fresh M9101 / M9107 for next time
  }
  else if (!heard)
    say(PSTR("No Wi-Fi module found"));
  else if (!strcmp_P(what, PSTR("HOTSPOT"))) {
    send(F("HOTSPOT"));
    say(PSTR("Wi-Fi setup: join the printer's hotspot on your phone"));
  }
  else if (!strcmp_P(what, PSTR("FORGET"))) {
    send(F("RESETWIFI"));
    state = W_OFF;
    ssid[0] = ip[0] = '\0';
    say(PSTR("Wi-Fi network forgotten"));
  }
  else if (!strcmp_P(what, PSTR("CHECK"))) {
    offer_pending = false;
    tft_fw = FW_CHECKING;
    send(F("CHECK"));
    say(PSTR("Checking for firmware updates..."));
  }
  else if (!strcmp_P(what, PSTR("UPDATE"))) {
    // 1.9.13: no "check first" here. The offer lives in RAM and is lost if the board restarts after the check, but
    // the ESP-01 keeps the downloaded firmware: it decides (M9105 INSTALL, or M9106 FAIL when it has nothing ready).
    if (is_printing()) say(PSTR("Finish the print first, then install the update"));
    else {
      offer_pending = false;
      tft_fw = FW_INSTALL;
      send(F("UPDATE"));
      if (offer[0]) say(PSTR("Updating to %s over Wi-Fi. Don't turn off the printer"), offer);
      else          say(PSTR("Installing the downloaded firmware. Don't turn off the printer"));
    }
  }
}

void EscWifi::M9110(char *p) {
  int32_t size;
  const bool size_ok = parse_int(token(p), size) && size >= 0;
  const char * const name = token(p);

  if (!IS_SD_INSERTED() || !card.isMounted()) { SERIAL_ECHOLNPGM("#X NOSD"); return; }
  if (is_printing() || card.isFileOpen())     { SERIAL_ECHOLNPGM("#X BUSY"); return; }

  // Name: [A-Z0-9_]{1,8}.GCO
  bool name_ok = size_ok && name;
  if (name_ok) {
    const char * const dot = strchr(name, '.');
    name_ok = dot && WITHIN(dot - name, 1, 8) && !strcmp_P(dot, PSTR(".GCO"));
    for (const char *c = name; name_ok && c < dot; ++c)
      name_ok = (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_';
  }
  if (!name_ok) { SERIAL_ECHOLNPGM("#X ERR"); return; }

  card.cdroot();                                        // the ESP-01 starts the print with 'M23 <name>'
  card.removeFile(name);
  card.openFileWrite(name);                             // also turns the emergency parser off
  if (!card.isFileOpen()) { card.removeFile(name); SERIAL_ECHOLNPGM("#X SDERR"); return; } // the entry may exist, empty
  TERN_(EMERGENCY_PARSER, emergency_parser.disable());  // binary data may contain "M112"

  EscWifiUI::transfer_progress(PSTR("Receiving over Wi-Fi"), name, 0, size);

  uint32_t total = 0;
  const millis_t t_start = millis();
  // 1.9.15 diagnostics: what went wrong with damaged packets (printed as an "Error:" line, which the ESP-01 logs)
  uint16_t n_bad = 0, n_short = 0, n_crc = 0, n_bad_row = 0;
  char first_bad[48] = "";
  millis_t next_lcd = t_start + 500, next_temp = t_start;
  #ifdef SERIAL_PORT_2
    millis_t next_busy = t_start;
  #endif
  PGM_P fail = nullptr;                                 // "#X <reason>" when set
  bool done = false;

  SERIAL_ECHOLNPGM("#A");                               // ready for the first packet

  while (!done && !fail) {

    // Wait up to 10 s for a packet to start, keeping the heaters managed meanwhile
    int16_t c;
    const millis_t wait_start = millis();
    for (;;) {
      if ((c = MYSERIAL1.read()) >= 0) break;
      hal.watchdog_refresh();
      const millis_t now = millis();
      if (now - wait_start >= 10000UL) break;
      if (ELAPSED(now, next_temp)) { thermalManager.task(); next_temp = millis() + 100; }
    }
    if (c < 0) { fail = PSTR("TIMEOUT"); break; }

    // Read the packet in a tight loop: nothing slow until it's all in
    bool ok = true;
    const int16_t c2 = rx_byte(200);
    uint16_t len = 0;
    if (c2 < 0) ok = false;
    else {
      len = uint16_t(c) | (uint16_t(c2) << 8);
      if (len == 0xFFFF) { fail = PSTR("ABORT"); break; }
      if (len > sizeof(xfer_buf)) ok = false;
    }
    uint16_t got = 0;
    for (uint16_t i = 0; ok && i < len; ++i) {
      const int16_t d = rx_byte(200);
      if (d < 0) ok = false; else { xfer_buf[i] = d; ++got; }
    }
    int16_t clo = -1, chi = -1;
    if (ok) { clo = rx_byte(200); chi = clo < 0 ? -1 : rx_byte(200); ok = chi >= 0; }
    const bool complete = ok;

    uint16_t crc = 0;
    if (ok) {                                           // CRC over the two length bytes and the data
      crc = crc_step(crc_step(0xFFFF, len & 0xFF), len >> 8);
      for (uint16_t i = 0; i < len; ++i) crc = crc_step(crc, xfer_buf[i]);
      ok = crc == (uint16_t(clo) | (uint16_t(chi) << 8));
    }

    if (!ok) {
      ++n_bad;
      if (++n_bad_row >= 12) fail = PSTR("BADLINK");   // 1.9.16: the link is broken; don't wait for ever
      if (complete) ++n_crc; else ++n_short;
      if (!first_bad[0])
        sprintf_P(first_bad, PSTR("len%u(%02X %02X) got%u crc%04X/%02X%02X d%02X%02X%02X%02X"),
                  len, c & 0xFF, c2 & 0xFF, got, crc, chi & 0xFF, clo & 0xFF,
                  xfer_buf[0], xfer_buf[1], xfer_buf[2], xfer_buf[3]);
    }

    if (fail) break;
    if (!ok) {                                          // let the line go quiet, then ask for it again
      rx_wait_quiet(20);
      SERIAL_ECHOLNPGM("#R");
      continue;
    }

    n_bad_row = 0;
    if (len == 0) { done = true; break; }               // end of file

    if (card.write(xfer_buf, len) != int16_t(len)) { fail = PSTR("SDERR"); break; }
    total += len;

    // Slow work only here, between packets (heater management at most every 100 ms: it is the slowest part)
    hal.watchdog_refresh();
    if (ELAPSED(millis(), next_temp)) { thermalManager.task(); next_temp = millis() + 100; }
    if (ELAPSED(millis(), next_lcd)) {
      EscWifiUI::transfer_progress(PSTR("Receiving over Wi-Fi"), name, total, size);
      next_lcd = millis() + 500;
    }
    #ifdef SERIAL_PORT_2
      // 1.9.25: tell the touch screen we're busy (it gave up on its own commands after 15 s of silence:
      // "pending gcode released ack time out"). Sent here, while the ESP-01 waits for "#A" and sends nothing.
      if (ELAPSED(millis(), next_busy)) {
        for (PGM_P m = PSTR("echo:busy: processing\n"); const char ch = pgm_read_byte(m); ++m) MYSERIAL2.write(ch);
        next_busy = millis() + 2000;
      }
    #endif
    SERIAL_ECHOLNPGM("#A");
  }

  card.closefile();                                     // re-enables the emergency parser
  if (fail) {
    card.removeFile(name);
    SERIAL_ECHOPGM("#X "); SERIAL_ECHOLNPGM_P(fail);
  }
  else
    SERIAL_ECHOLNPGM("#D ", total);

  rx_flush();
  TERN_(EMERGENCY_PARSER, emergency_parser.enable());

  const millis_t ms = _MAX(millis() - t_start, 1UL);
  SERIAL_ECHOLNPGM("echo:M9110 ", total, " bytes in ", ms, " ms = ", total / ms, " KB/s");
  if (n_bad) {                                          // diagnostics (fe framing, dor overrun, drop full)
    sprintf_P(xfer_diag, PSTR("Error:M9110 bad %u short %u crc %u fe %u dor %u drop %u first %s"), n_bad, n_short, n_crc,
              MYSERIAL1.framing_errors(), MYSERIAL1.buffer_overruns(), MYSERIAL1.dropped(), first_bad);
    SERIAL_ECHOLN(xfer_diag);
  }

  EscWifiUI::transfer_done();
}

//
// Firmware update from the SD card: stream a .hex to the ESP-01 (PROTOCOL.md section 10)
//
// From '//ESC:SDFW' until the final answer nothing else may be printed on Serial0:
// no idle(), no thermalManager.task() (heaters are off; the temperature ISR still guards them).
//
PGM_P EscWifi::send_sd_firmware(const char * const dosname, const char * const longname) {
  if (is_printing())                    return PSTR("Can't update while printing");
  if (is_busy())                        return PSTR("Turn heaters off first");
  if (!card.isMounted())                return PSTR("Insert the SD card");

  thermalManager.disable_all_heaters();

  card.cdroot();
  card.openFileRead(dosname);
  if (!card.isFileOpen())               return PSTR("Can't read the file");
  const uint32_t size = card.getFileSize();

  rx_flush();
  { TO_ESP(); SERIAL_ECHOLNPGM("//ESC:SDFW ", size); }

  PGM_P result = nullptr;
  char line[32];

  // 1. Wait for the ESP-01 to be ready
  const millis_t t_ready = millis();
  for (;;) {
    const uint16_t left = 10000UL - _MIN(millis() - t_ready, 10000UL);
    if (!left || rx_line(line, sizeof(line), left) < 0) { result = PSTR("No Wi-Fi module found"); break; }
    if (line_is(line, PSTR("#READY"))) break;
    if (line_is(line, PSTR("#NO")))    { result = PSTR("Wi-Fi module not ready"); break; }
  }

  // 2. Send the file in 1024-byte blocks, each answered by #OK or #BAD
  uint32_t sent = 0;
  millis_t next_lcd = 0;
  while (!result && sent < size) {
    if (ELAPSED(millis(), next_lcd)) {
      EscWifiUI::transfer_progress(PSTR("Sending firmware"), longname, sent, size);
      next_lcd = millis() + 500;
    }
    uint16_t block = _MIN(1024UL, size - sent);
    while (block) {
      const uint16_t n = _MIN(block, uint16_t(sizeof(xfer_buf)));
      if (card.read(xfer_buf, n) != int16_t(n)) { result = PSTR("Can't read the file"); break; }
      for (uint16_t i = 0; i < n; ++i) MYSERIAL1.write(xfer_buf[i]);
      sent += n; block -= n;
      hal.watchdog_refresh();
    }
    if (result) break;                                  // a short block: the ESP-01 times out on its side

    const millis_t t_ack = millis();
    for (;;) {
      const uint16_t left = 5000UL - _MIN(millis() - t_ack, 5000UL);
      if (!left || rx_line(line, sizeof(line), left) < 0) { result = PSTR("Transfer error, try again"); break; }
      if (line_is(line, PSTR("#OK")))  break;
      if (line_is(line, PSTR("#BAD"))) { result = PSTR("Transfer error, try again"); break; }
    }
  }
  card.closefile();

  // 3. The ESP-01's verdict
  if (!result) {
    EscWifiUI::transfer_progress(PSTR("Sending firmware"), longname, size, size);
    const millis_t t_valid = millis();
    for (;;) {
      const uint16_t left = 15000UL - _MIN(millis() - t_valid, 15000UL);
      if (!left || rx_line(line, sizeof(line), left) < 0) { result = PSTR("No answer from the Wi-Fi module"); break; }
      if (line_is(line, PSTR("#VALID")))   break;
      if (line_is(line, PSTR("#INVALID"))) { result = PSTR("This .hex file is not valid firmware"); break; }
    }
  }

  if (!result) {
    // The ESP-01 resets the board within 2 s and installs. Wait quietly; give up after 60 s.
    EscWifiUI::on_install();
    EscWifiUI::draw_installing();
    const millis_t t_install = millis();
    while (millis() - t_install < 60000UL) hal.watchdog_refresh();
    result = PSTR("The update didn't start. The old firmware is still installed");
  }

  rx_flush();
  return result;
}

#endif // ESCALOPLAB_WIFI
