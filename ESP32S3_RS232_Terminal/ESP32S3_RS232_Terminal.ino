/*
 * ESP32-S3-ETH DUAL RS232 Web Terminal  (Waveshare ESP32-S3-ETH / W5500)
 * ======================================================================
 * - Wired Ethernet (W5500 over SPI) with DHCP
 * - ALSO broadcasts a WiFi Access Point at the same time
 * - The AP's SSID + device name are configurable from the web GUI and
 *   saved to flash (NVS) so they survive reboots
 * - TWO independent browser-based xterm.js terminals bridged to two
 *   physical RS232 UARTs over WebSockets ("Terminal 01" + "Terminal 02")
 * - Login wall (session cookie) protects every page
 * - User management page (add / delete users, stored in NVS)
 * - Settings page (device name, WiFi SSID, per-terminal UART config)
 *
 * Access the terminal EITHER way:
 *   • Over Ethernet  → http://<DHCP-IP shown in the web top bar>
 *   • Over WiFi      → connect to the AP, then http://192.168.4.1
 *
 * ── Default login ──────────────────────────────────────────────────
 *   username: pyro
 *   password: buckner
 *   (seeded on first boot; manage more users on the /users page)
 *
 * ══════════════════════════════════════════════════════════════════
 *  UART / RS232 PIN ASSIGNMENTS  (see reasoning below)
 * ══════════════════════════════════════════════════════════════════
 * The Waveshare ESP32-S3-ETH breaks its GPIOs out on a Raspberry-Pi-Pico
 * compatible header. Per the board schematic the two 20-pin headers are:
 *
 *   H1 (one long edge)          H2 (opposite long edge)
 *   ─────────────────           ─────────────────
 *    1  VBUS                      1  GP20
 *    2  VSYS                      2  GP19
 *    3  GND                       3  GND
 *    4  3V3_EN                    4  GP48
 *    5  3V3                       5  GP47
 *    6  GP21  (RGB LED)           6  GP46
 *    7  GP17  ← UART1 TX          7  GP45
 *    8  GND                       8  GP42
 *    9  GP16  ← UART1 RX          9  GP41
 *   10  GP18  (reserved)         10  GP40
 *   11  CHP_UP                   11  GP39
 *   12  GP15                     12  GND
 *   13  GND                      13  GP38
 *   14  GP3                      14  GP37
 *   15  GP2   ← UART2 TX         15  GP36
 *   16  GP1   ← UART2 RX         16  GP35
 *   17  GP0  (BOOT)             17  GND
 *   18  U0RXD (GP44)            18  GP34
 *   19  U0TXD (GP43)            19  GP33
 *   20  GND                     20  GND
 *
 * UART1 (Terminal 01) uses GPIO17(TX)/GPIO16(RX) — the original wiring,
 * on header H1 pins 7 & 9.
 *
 * UART2 (Terminal 02) uses GPIO2(TX)/GPIO1(RX). These are chosen because:
 *   • They live on the SAME physical connector (H1) as UART1, only a few
 *     pins away (H1 pins 15 & 16), so both RS232 modules wire to the same
 *     edge of the board — the hard wiring-convenience constraint.
 *   • GPIO1 & GPIO2 were previously the (now-removed) OLED I2C pins, so
 *     they are free.
 *   • They avoid every reserved pin: W5500 SPI (GPIO9-14), RGB LED
 *     (GPIO21), GPIO18, and the internally-used GPIO33-37.
 *
 * ── W5500 Ethernet (already wired on-board) ────────────────────────
 *   CS=GPIO14  SCLK=GPIO12  MISO=GPIO13  MOSI=GPIO11  RST=GPIO9  INT=GPIO10
 *
 * Required Libraries (Arduino Library Manager):
 *   - arduinoWebSockets  by Markus Sattler   (search "WebSockets")
 *   (WiFi, WebServer, ETH, SPI, Preferences are built into the ESP32 core)
 *
 * Board settings (Arduino IDE):
 *   Board:        "ESP32S3 Dev Module"
 *   Flash Size:   16MB (128Mb)
 *   PSRAM:        OPI PSRAM
 *   USB CDC On Boot: Enabled
 *   Core version: arduino-esp32 v3.x or later
 */

#include <ETH.h>
#include <SPI.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <Preferences.h>
#include <esp_system.h>       // esp_random()

// Forward declarations (Arduino auto-prototypes can miss cross-references)
String urlEncode(const String& s);
String htmlEscape(const String& s);

// ─────────────────────────────────────────────────────────────────
//  W5500 ETHERNET  (Waveshare ESP32-S3-ETH pin map)
// ─────────────────────────────────────────────────────────────────
#define ETH_PHY_TYPE      ETH_PHY_W5500
#define ETH_PHY_ADDR      1
#define ETH_PHY_CS        14
#define ETH_PHY_IRQ       10
#define ETH_PHY_RST       9
#define ETH_SPI_SCK       12
#define ETH_SPI_MISO      13
#define ETH_SPI_MOSI      11

// ─────────────────────────────────────────────────────────────────
//  RS232 UART DEFAULTS  (see big comment block at top of file)
// ─────────────────────────────────────────────────────────────────
#define T1_DEF_BAUD  115200
#define T1_DEF_RX    16     // ← RS232 #1 TTL-TX   (H1 pin 9)
#define T1_DEF_TX    17     // → RS232 #1 TTL-RX   (H1 pin 7)

#define T2_DEF_BAUD  115200
#define T2_DEF_RX    1      // ← RS232 #2 TTL-TX   (H1 pin 16, freed OLED pin)
#define T2_DEF_TX    2      // → RS232 #2 TTL-RX   (H1 pin 15, freed OLED pin)

// ─────────────────────────────────────────────────────────────────
//  DEFAULTS (used only until changed from the web GUI)
// ─────────────────────────────────────────────────────────────────
#define DEFAULT_AP_SSID   "ESP32-Terminal"
#define DEFAULT_AP_PASS   "terminal123"     // min 8 chars, or "" for open
#define DEFAULT_DEV_NAME  "ESP32-S3-ETH"
#define DEFAULT_USER      "pyro"
#define DEFAULT_PASS      "buckner"

#define MAX_USERS     16
#define MAX_SESSIONS  8

// WebSocket ports: one per terminal so each keeps its own buffer/clients.
#define WS_PORT_T1   81
#define WS_PORT_T2   82

// ─────────────────────────────────────────────────────────────────
//  OBJECTS / STATE
// ─────────────────────────────────────────────────────────────────
HardwareSerial    RS232A(1);       // UART1 → Terminal 01
HardwareSerial    RS232B(2);       // UART2 → Terminal 02
WebServer         httpServer(80);
WebSocketsServer  wsServer1(WS_PORT_T1);
WebSocketsServer  wsServer2(WS_PORT_T2);
Preferences       prefs;           // namespace "term"
Preferences       userPrefs;       // namespace "users"

static bool    ethConnected = false;
static String  currentIP    = "waiting for DHCP…";
static String  apSsid       = DEFAULT_AP_SSID;
static String  apPass       = DEFAULT_AP_PASS;
static String  deviceName   = DEFAULT_DEV_NAME;

// Per-terminal UART configuration
struct UartCfg {
  uint32_t baud;
  int      txPin;
  int      rxPin;
  bool     enabled;
};
static UartCfg cfg1 = { T1_DEF_BAUD, T1_DEF_TX, T1_DEF_RX, true };
static UartCfg cfg2 = { T2_DEF_BAUD, T2_DEF_TX, T2_DEF_RX, true };

// In-RAM user table (mirrors NVS namespace "users")
static String userNames[MAX_USERS];
static String userPass [MAX_USERS];
static int    userCount = 0;

// In-RAM session tokens
static String sessions[MAX_SESSIONS];

// ─────────────────────────────────────────────────────────────────
//  USER STORE  (NVS namespace "users")
// ─────────────────────────────────────────────────────────────────
void usersLoad() {
  userCount = userPrefs.getInt("count", 0);
  if (userCount < 0) userCount = 0;
  if (userCount > MAX_USERS) userCount = MAX_USERS;
  for (int i = 0; i < userCount; i++) {
    userNames[i] = userPrefs.getString(("u" + String(i)).c_str(), "");
    userPass [i] = userPrefs.getString(("p" + String(i)).c_str(), "");
  }
}

void usersSave() {
  userPrefs.putInt("count", userCount);
  for (int i = 0; i < userCount; i++) {
    userPrefs.putString(("u" + String(i)).c_str(), userNames[i]);
    userPrefs.putString(("p" + String(i)).c_str(), userPass[i]);
  }
}

bool userExists(const String& name) {
  for (int i = 0; i < userCount; i++) if (userNames[i] == name) return true;
  return false;
}

bool userAdd(const String& name, const String& pass) {
  if (name.length() == 0 || pass.length() == 0) return false;
  if (userCount >= MAX_USERS) return false;
  if (userExists(name)) return false;
  userNames[userCount] = name;
  userPass [userCount] = pass;
  userCount++;
  usersSave();
  return true;
}

bool userDelete(const String& name) {
  int idx = -1;
  for (int i = 0; i < userCount; i++) if (userNames[i] == name) { idx = i; break; }
  if (idx < 0) return false;
  if (userCount <= 1) return false;          // never delete the last account
  for (int i = idx; i < userCount - 1; i++) {
    userNames[i] = userNames[i + 1];
    userPass [i] = userPass [i + 1];
  }
  userCount--;
  usersSave();
  return true;
}

bool userCheck(const String& name, const String& pass) {
  for (int i = 0; i < userCount; i++)
    if (userNames[i] == name && userPass[i] == pass) return true;
  return false;
}

// ─────────────────────────────────────────────────────────────────
//  SESSION STORE  (in RAM)
// ─────────────────────────────────────────────────────────────────
String makeToken() {
  char buf[33];
  for (int i = 0; i < 4; i++) sprintf(buf + i * 8, "%08x", (unsigned)esp_random());
  buf[32] = 0;
  return String(buf);
}

String sessionCreate() {
  String t = makeToken();
  // find a free slot, else overwrite slot 0 (oldest)
  for (int i = 0; i < MAX_SESSIONS; i++) {
    if (sessions[i].length() == 0) { sessions[i] = t; return t; }
  }
  sessions[0] = t;
  return t;
}

bool sessionValid(const String& t) {
  if (t.length() == 0) return false;
  for (int i = 0; i < MAX_SESSIONS; i++) if (sessions[i] == t) return true;
  return false;
}

void sessionDestroy(const String& t) {
  for (int i = 0; i < MAX_SESSIONS; i++) if (sessions[i] == t) sessions[i] = "";
}

// Pull the SESSION cookie value out of the request's Cookie header
String getCookieToken() {
  if (!httpServer.hasHeader("Cookie")) return "";
  String c = httpServer.header("Cookie");
  int p = c.indexOf("SESSION=");
  if (p < 0) return "";
  p += 8;
  int e = c.indexOf(';', p);
  if (e < 0) e = c.length();
  String v = c.substring(p, e);
  v.trim();
  return v;
}

bool isAuthed() { return sessionValid(getCookieToken()); }

// Guard: returns true if authed; otherwise sends a redirect to /login.
bool requireAuth() {
  if (isAuthed()) return true;
  httpServer.sendHeader("Location", "/login");
  httpServer.send(302, "text/plain", "");
  return false;
}

// ─────────────────────────────────────────────────────────────────
//  CONFIG STORE  (NVS namespace "term")
// ─────────────────────────────────────────────────────────────────
void configLoad() {
  apSsid     = prefs.getString("ssid",    DEFAULT_AP_SSID);
  apPass     = prefs.getString("pass",    DEFAULT_AP_PASS);
  deviceName = prefs.getString("devname", DEFAULT_DEV_NAME);

  cfg1.baud    = prefs.getUInt ("t1_baud", T1_DEF_BAUD);
  cfg1.txPin   = prefs.getInt  ("t1_tx",   T1_DEF_TX);
  cfg1.rxPin   = prefs.getInt  ("t1_rx",   T1_DEF_RX);
  cfg1.enabled = prefs.getBool ("t1_en",   true);

  cfg2.baud    = prefs.getUInt ("t2_baud", T2_DEF_BAUD);
  cfg2.txPin   = prefs.getInt  ("t2_tx",   T2_DEF_TX);
  cfg2.rxPin   = prefs.getInt  ("t2_rx",   T2_DEF_RX);
  cfg2.enabled = prefs.getBool ("t2_en",   true);
}

void configSaveUart() {
  prefs.putUInt("t1_baud", cfg1.baud);
  prefs.putInt ("t1_tx",   cfg1.txPin);
  prefs.putInt ("t1_rx",   cfg1.rxPin);
  prefs.putBool("t1_en",   cfg1.enabled);
  prefs.putUInt("t2_baud", cfg2.baud);
  prefs.putInt ("t2_tx",   cfg2.txPin);
  prefs.putInt ("t2_rx",   cfg2.rxPin);
  prefs.putBool("t2_en",   cfg2.enabled);
}

// (Re)initialise both UARTs from the current config.
void applyUartConfig() {
  RS232A.end();
  RS232B.end();
  if (cfg1.enabled) {
    RS232A.begin(cfg1.baud, SERIAL_8N1, cfg1.rxPin, cfg1.txPin);
    Serial.printf("[UART1] baud=%u rx=%d tx=%d\n", cfg1.baud, cfg1.rxPin, cfg1.txPin);
  }
  if (cfg2.enabled) {
    RS232B.begin(cfg2.baud, SERIAL_8N1, cfg2.rxPin, cfg2.txPin);
    Serial.printf("[UART2] baud=%u rx=%d tx=%d\n", cfg2.baud, cfg2.rxPin, cfg2.txPin);
  }
}

// ─────────────────────────────────────────────────────────────────
//  Start / restart the WiFi Access Point with current credentials
// ─────────────────────────────────────────────────────────────────
void startAP() {
  WiFi.softAPdisconnect(true);
  delay(50);
  WiFi.mode(WIFI_AP);
  if (apPass.length() >= 8) WiFi.softAP(apSsid.c_str(), apPass.c_str());
  else                      WiFi.softAP(apSsid.c_str());   // open
  Serial.printf("[WiFi] AP SSID: %s  (%s)\n", apSsid.c_str(),
                apPass.length() >= 8 ? "WPA2" : "OPEN");
  Serial.printf("[WiFi] AP IP  : %s\n", WiFi.softAPIP().toString().c_str());
}

// ─────────────────────────────────────────────────────────────────
//  Ethernet events
// ─────────────────────────────────────────────────────────────────
void onEthEvent(arduino_event_id_t event) {
  switch (event) {
    case ARDUINO_EVENT_ETH_START:
      ETH.setHostname("esp32-rs232-terminal");
      Serial.println("[ETH] Started");
      break;
    case ARDUINO_EVENT_ETH_CONNECTED:
      Serial.println("[ETH] Link UP");
      break;
    case ARDUINO_EVENT_ETH_GOT_IP:
      currentIP    = ETH.localIP().toString();
      ethConnected = true;
      Serial.printf("[ETH] Got IP: %s\n", currentIP.c_str());
      break;
    case ARDUINO_EVENT_ETH_LOST_IP:
      currentIP    = "lost IP";
      ethConnected = false;
      Serial.println("[ETH] Lost IP");
      break;
    case ARDUINO_EVENT_ETH_DISCONNECTED:
      currentIP    = "no link";
      ethConnected = false;
      Serial.println("[ETH] Disconnected");
      break;
    default: break;
  }
}

// ─────────────────────────────────────────────────────────────────
//  Small HTML helpers
// ─────────────────────────────────────────────────────────────────
String htmlEscape(const String& s) {
  String o; o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    switch (c) {
      case '&': o += "&amp;";  break;
      case '<': o += "&lt;";   break;
      case '>': o += "&gt;";   break;
      case '"': o += "&quot;"; break;
      case '\'':o += "&#39;";  break;
      default:  o += c;
    }
  }
  return o;
}

// Shared <head> + page chrome (dark theme) and a top navigation bar.
String pageHead(const String& title) {
  String h;
  h += "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"UTF-8\">";
  h += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">";
  h += "<title>" + htmlEscape(deviceName) + " · " + title + "</title><style>";
  h += "*,*::before,*::after{box-sizing:border-box;margin:0;padding:0;}";
  h += "body{background:#0d0d0d;color:#cdd6f4;font-family:'Consolas',monospace;min-height:100vh;}";
  h += "nav{background:#1a1a2e;border-bottom:1px solid #2a2a4a;padding:10px 16px;display:flex;align-items:center;gap:16px;flex-wrap:wrap;}";
  h += "nav .brand{color:#89b4fa;font-weight:bold;margin-right:8px;}";
  h += "nav a{color:#a0a8c0;text-decoration:none;font-size:14px;padding:4px 8px;border-radius:5px;}";
  h += "nav a:hover{background:#33334d;color:#cdd6f4;}";
  h += "nav a.active{background:#33334d;color:#89b4fa;}";
  h += "nav .sp{margin-left:auto;}";
  h += ".wrap{max-width:760px;margin:22px auto;padding:0 16px;}";
  h += "h2{color:#89b4fa;font-size:18px;margin-bottom:6px;}";
  h += "p.sub{color:#6272a4;font-size:12px;margin-bottom:18px;}";
  h += ".card{background:#1a1a2e;border:1px solid #2a2a4a;border-radius:10px;padding:18px 20px;margin-bottom:20px;}";
  h += ".card h3{color:#89b4fa;font-size:15px;margin-bottom:12px;}";
  h += "label{display:block;font-size:12px;color:#a0a8c0;margin:12px 0 4px;}";
  h += "input,select{width:100%;background:#0d0d0d;color:#cdd6f4;border:1px solid #3a3a5a;border-radius:6px;padding:8px 10px;font-size:13px;}";
  h += ".row{display:flex;gap:12px;flex-wrap:wrap;}.row>div{flex:1;min-width:120px;}";
  h += "button,.btn{background:#2ecc71;color:#04150a;border:none;border-radius:6px;padding:9px 14px;font-size:13px;font-weight:bold;cursor:pointer;margin-top:16px;}";
  h += "button.sec{background:#33334d;color:#cdd6f4;}button.danger{background:#f38ba8;color:#150406;}";
  h += "table{width:100%;border-collapse:collapse;margin-top:6px;}";
  h += "th,td{text-align:left;padding:8px 6px;border-bottom:1px solid #2a2a4a;font-size:13px;}";
  h += "th{color:#6272a4;font-weight:normal;}";
  h += ".msg{font-size:12px;margin-top:10px;color:#a6e3a1;}";
  h += ".chk{display:flex;align-items:center;gap:8px;margin-top:12px;}.chk input{width:auto;}";
  h += "</style></head><body>";
  return h;
}

String navBar(const String& active) {
  String n = "<nav><span class=\"brand\">" + htmlEscape(deviceName) + "</span>";
  n += "<a href=\"/terminal\" class=\"" + String(active == "terminal" ? "active" : "") + "\">Terminal</a>";
  n += "<a href=\"/settings\" class=\"" + String(active == "settings" ? "active" : "") + "\">Settings</a>";
  n += "<a href=\"/users\" class=\""    + String(active == "users"    ? "active" : "") + "\">Users</a>";
  n += "<a href=\"/logout\" class=\"sp\">Logout</a></nav>";
  return n;
}

// ─────────────────────────────────────────────────────────────────
//  LOGIN PAGE
// ─────────────────────────────────────────────────────────────────
void handleLoginGet() {
  if (isAuthed()) { httpServer.sendHeader("Location", "/terminal"); httpServer.send(302); return; }
  bool bad = httpServer.hasArg("e");
  String p = pageHead("Login");
  p += "<div class=\"wrap\" style=\"max-width:360px;\">";
  p += "<h2>" + htmlEscape(deviceName) + "</h2><p class=\"sub\">Dual RS232 Web Terminal — please sign in.</p>";
  p += "<div class=\"card\"><form method=\"POST\" action=\"/login\">";
  p += "<label>Username</label><input name=\"user\" autocomplete=\"username\" autofocus>";
  p += "<label>Password</label><input name=\"pass\" type=\"password\" autocomplete=\"current-password\">";
  if (bad) p += "<div class=\"msg\" style=\"color:#f38ba8;\">Invalid username or password.</div>";
  p += "<button type=\"submit\" style=\"width:100%;\">Sign in</button>";
  p += "</form></div></div></body></html>";
  httpServer.send(200, "text/html", p);
}

void handleLoginPost() {
  String u = httpServer.arg("user");
  String pw = httpServer.arg("pass");
  if (userCheck(u, pw)) {
    String t = sessionCreate();
    httpServer.sendHeader("Set-Cookie", "SESSION=" + t + "; Path=/; HttpOnly; SameSite=Lax; Max-Age=86400");
    httpServer.sendHeader("Location", "/terminal");
    httpServer.send(302, "text/plain", "");
  } else {
    httpServer.sendHeader("Location", "/login?e=1");
    httpServer.send(302, "text/plain", "");
  }
}

void handleLogout() {
  String t = getCookieToken();
  sessionDestroy(t);
  httpServer.sendHeader("Set-Cookie", "SESSION=; Path=/; Max-Age=0");
  httpServer.sendHeader("Location", "/login");
  httpServer.send(302, "text/plain", "");
}

// ─────────────────────────────────────────────────────────────────
//  TERMINAL PAGE  (two tabs, two xterm.js instances, two WebSockets)
// ─────────────────────────────────────────────────────────────────
const char TERMINAL_BODY[] PROGMEM = R"rawliteral(
<link rel="stylesheet" href="https://cdn.jsdelivr.net/npm/xterm@5.3.0/css/xterm.min.css"/>
<style>
  .twrap{max-width:1100px;margin:14px auto;padding:0 12px;}
  .tabs{display:flex;gap:6px;margin-bottom:8px;}
  .tabs button{margin:0;background:#1a1a2e;color:#a0a8c0;border:1px solid #2a2a4a;border-bottom:none;
    border-radius:7px 7px 0 0;padding:9px 16px;font-size:13px;font-weight:normal;cursor:pointer;}
  .tabs button.active{background:#0d0d0d;color:#89b4fa;border-color:#3a3a5a;}
  .tbar{display:flex;align-items:center;gap:10px;background:#1a1a2e;border:1px solid #2a2a4a;
    border-radius:0 8px 0 0;padding:6px 12px;font-size:12px;color:#6272a4;}
  .dot{width:10px;height:10px;border-radius:50%;background:#e74c3c;transition:background .4s;}
  .dot.on{background:#2ecc71;}
  .tbar .sp{margin-left:auto;}
  .tbar select{width:auto;background:#0d0d0d;color:#cdd6f4;border:1px solid #3a3a5a;border-radius:4px;
    padding:2px 6px;font-size:12px;}
  .tpane{display:none;}
  .tpane.active{display:block;}
  .term{height:62vh;background:#0d0d0d;border:1px solid #2a2a4a;border-top:none;padding:4px 6px;}
  .disabled{color:#f38ba8;padding:20px;font-size:13px;}
</style>
<div class="twrap">
  <div class="tabs">
    <button id="tab1" class="active" onclick="showTab(1)">RS232 Terminal 01</button>
    <button id="tab2" onclick="showTab(2)">RS232 Terminal 02</button>
  </div>

  <div id="pane1" class="tpane active">
    <div class="tbar">
      <span class="dot" id="dot1"></span><span id="st1">Connecting…</span>
      <span class="sp"></span>
      <label style="margin:0;">Baud:</label>
      <select id="baud1" onchange="setBaud(1)"></select>
    </div>
    <div class="term" id="term1"></div>
  </div>

  <div id="pane2" class="tpane">
    <div class="tbar">
      <span class="dot" id="dot2"></span><span id="st2">Connecting…</span>
      <span class="sp"></span>
      <label style="margin:0;">Baud:</label>
      <select id="baud2" onchange="setBaud(2)"></select>
    </div>
    <div class="term" id="term2"></div>
  </div>
</div>

<script src="https://cdn.jsdelivr.net/npm/xterm@5.3.0/lib/xterm.min.js"></script>
<script src="https://cdn.jsdelivr.net/npm/xterm-addon-fit@0.8.0/lib/xterm-addon-fit.min.js"></script>
<script>
(function(){
  var BAUDS=[9600,19200,38400,57600,115200];
  var theme={background:'#0d0d0d',foreground:'#cdd6f4',cursor:'#89b4fa',
    black:'#45475a',red:'#f38ba8',green:'#a6e3a1',yellow:'#f9e2af',
    blue:'#89b4fa',magenta:'#cba6f7',cyan:'#89dceb',white:'#bac2de'};

  // CFG is injected by the firmware: per-terminal enabled flag + baud + ws port
  var T={};
  function makeTerm(id){
    var c=CFG[id];
    var pane=document.getElementById('pane'+id);
    var sel=document.getElementById('baud'+id);
    BAUDS.forEach(function(b){var o=document.createElement('option');o.value=b;o.text=b;
      if(b==c.baud)o.selected=true;sel.appendChild(o);});
    if(!c.enabled){
      document.getElementById('term'+id).innerHTML=
        '<div class="disabled">Terminal '+ (id<10?'0':'') + id +
        ' is disabled. Enable it on the Settings page.</div>';
      document.getElementById('st'+id).textContent='Disabled';
      return;
    }
    var term=new Terminal({cursorBlink:true,fontSize:14,scrollback:5000,
      fontFamily:"'Consolas','Courier New',monospace",theme:theme});
    var fit=new FitAddon.FitAddon();term.loadAddon(fit);
    term.open(document.getElementById('term'+id));
    T[id]={term:term,fit:fit,ws:null,port:c.port};
    fitOne(id);
    term.onData(function(d){var s=T[id];if(s.ws&&s.ws.readyState===1)s.ws.send(d);});
    connect(id);
  }
  function fitOne(id){try{T[id].fit.fit();}catch(e){}}
  function setStatus(id,ok,msg){
    document.getElementById('dot'+id).classList.toggle('on',ok);
    document.getElementById('st'+id).textContent=msg;
  }
  function connect(id){
    var s=T[id];
    var ws=new WebSocket('ws://'+location.hostname+':'+s.port+'/');
    ws.binaryType='arraybuffer';s.ws=ws;
    ws.onopen=function(){setStatus(id,true,'Connected');
      s.term.write('\r\n\x1b[32m[Terminal '+(id<10?'0':'')+id+' connected]\x1b[0m\r\n');};
    ws.onclose=function(){setStatus(id,false,'Disconnected — retrying…');
      setTimeout(function(){connect(id);},3000);};
    ws.onerror=function(){ws.close();};
    ws.onmessage=function(e){s.term.write(e.data instanceof ArrayBuffer?new Uint8Array(e.data):e.data);};
  }
  window.setBaud=function(id){
    var s=T[id];if(!s||!s.ws||s.ws.readyState!==1)return;
    var v=document.getElementById('baud'+id).value;
    s.ws.send('\x02BAUD:'+v+'\n');
    s.term.write('\r\n\x1b[33m[Baud change requested: '+v+']\x1b[0m\r\n');
  };
  window.showTab=function(id){
    for(var i=1;i<=2;i++){
      document.getElementById('tab'+i).classList.toggle('active',i===id);
      document.getElementById('pane'+i).classList.toggle('active',i===id);
    }
    if(T[id])fitOne(id);   // inactive tab keeps its scrollback (DOM persists)
  };
  window.addEventListener('resize',function(){for(var i=1;i<=2;i++)if(T[i])fitOne(i);});

  makeTerm(1);makeTerm(2);
})();
</script>
)rawliteral";

void handleTerminal() {
  if (!requireAuth()) return;
  String p = pageHead("Terminal");
  p += navBar("terminal");
  // Inject per-terminal config for the JS
  p += "<script>var CFG={1:{enabled:";
  p += cfg1.enabled ? "true" : "false";
  p += ",baud:" + String(cfg1.baud) + ",port:" + String(WS_PORT_T1) + "},2:{enabled:";
  p += cfg2.enabled ? "true" : "false";
  p += ",baud:" + String(cfg2.baud) + ",port:" + String(WS_PORT_T2) + "}};</script>";
  p += FPSTR(TERMINAL_BODY);
  p += "</body></html>";
  httpServer.send(200, "text/html", p);
}

// ─────────────────────────────────────────────────────────────────
//  SETTINGS PAGE
// ─────────────────────────────────────────────────────────────────
String uartCard(int id, const UartCfg& c) {
  String s = "<div class=\"card\"><h3>RS232 Terminal 0" + String(id) + "</h3>";
  s += "<div class=\"row\">";
  s += "<div><label>Baud rate</label><select name=\"t" + String(id) + "_baud\">";
  const uint32_t bl[] = {9600, 19200, 38400, 57600, 115200};
  for (uint32_t b : bl) {
    s += "<option value=\"" + String(b) + "\"" + (c.baud == b ? " selected" : "") + ">" + String(b) + "</option>";
  }
  s += "</select></div>";
  s += "<div><label>TX pin (GPIO)</label><input name=\"t" + String(id) + "_tx\" type=\"number\" value=\"" + String(c.txPin) + "\"></div>";
  s += "<div><label>RX pin (GPIO)</label><input name=\"t" + String(id) + "_rx\" type=\"number\" value=\"" + String(c.rxPin) + "\"></div>";
  s += "</div>";
  s += "<div class=\"chk\"><input type=\"checkbox\" name=\"t" + String(id) + "_en\" id=\"t" + String(id) + "en\"" + (c.enabled ? " checked" : "") + ">";
  s += "<label for=\"t" + String(id) + "en\" style=\"margin:0;\">Enable Terminal 0" + String(id) + "</label></div>";
  s += "</div>";
  return s;
}

void handleSettingsGet() {
  if (!requireAuth()) return;
  bool saved = httpServer.hasArg("s");
  String p = pageHead("Settings");
  p += navBar("settings");
  p += "<div class=\"wrap\"><h2>Settings</h2><p class=\"sub\">Device identity, WiFi network name and per-terminal RS232 configuration.</p>";
  if (saved) p += "<div class=\"msg\">Settings saved. UARTs re-initialised; WiFi AP restarted.</div>";
  p += "<form method=\"POST\" action=\"/settings\">";
  p += "<div class=\"card\"><h3>Device</h3>";
  p += "<label>Device name</label><input name=\"devname\" maxlength=\"31\" value=\"" + htmlEscape(deviceName) + "\">";
  p += "<label>WiFi SSID (Access Point name)</label><input name=\"ssid\" maxlength=\"31\" value=\"" + htmlEscape(apSsid) + "\">";
  p += "<label>WiFi password (blank = keep current, type OPEN for open net)</label><input name=\"pass\" type=\"text\" maxlength=\"63\" placeholder=\"unchanged\">";
  p += "</div>";
  p += uartCard(1, cfg1);
  p += uartCard(2, cfg2);
  p += "<button type=\"submit\">Save &amp; Apply</button> ";
  p += "</form></div></body></html>";
  httpServer.send(200, "text/html", p);
}

static uint32_t clampBaud(long b) {
  if (b <= 0) return 115200;
  return (uint32_t)b;
}

void handleSettingsPost() {
  if (!requireAuth()) return;

  if (httpServer.hasArg("devname")) {
    String d = httpServer.arg("devname"); d.trim();
    if (d.length() > 0) { deviceName = d; prefs.putString("devname", deviceName); }
  }
  bool apChanged = false;
  if (httpServer.hasArg("ssid")) {
    String s = httpServer.arg("ssid"); s.trim();
    if (s.length() > 0 && s != apSsid) { apSsid = s; prefs.putString("ssid", apSsid); apChanged = true; }
  }
  if (httpServer.hasArg("pass")) {
    String pw = httpServer.arg("pass");
    if (pw == "OPEN")            { apPass = "";  prefs.putString("pass", apPass); apChanged = true; }
    else if (pw.length() > 0)    { apPass = pw;  prefs.putString("pass", apPass); apChanged = true; }
  }

  // Terminal 01
  if (httpServer.hasArg("t1_baud")) cfg1.baud  = clampBaud(httpServer.arg("t1_baud").toInt());
  if (httpServer.hasArg("t1_tx"))   cfg1.txPin = httpServer.arg("t1_tx").toInt();
  if (httpServer.hasArg("t1_rx"))   cfg1.rxPin = httpServer.arg("t1_rx").toInt();
  cfg1.enabled = httpServer.hasArg("t1_en");
  // Terminal 02
  if (httpServer.hasArg("t2_baud")) cfg2.baud  = clampBaud(httpServer.arg("t2_baud").toInt());
  if (httpServer.hasArg("t2_tx"))   cfg2.txPin = httpServer.arg("t2_tx").toInt();
  if (httpServer.hasArg("t2_rx"))   cfg2.rxPin = httpServer.arg("t2_rx").toInt();
  cfg2.enabled = httpServer.hasArg("t2_en");

  configSaveUart();
  applyUartConfig();

  httpServer.sendHeader("Location", "/settings?s=1");
  httpServer.send(302, "text/plain", "");

  if (apChanged) { delay(150); startAP(); }
}

// ─────────────────────────────────────────────────────────────────
//  USERS PAGE
// ─────────────────────────────────────────────────────────────────
void handleUsersGet() {
  if (!requireAuth()) return;
  String note = httpServer.hasArg("m") ? httpServer.arg("m") : "";
  String p = pageHead("Users");
  p += navBar("users");
  p += "<div class=\"wrap\"><h2>Users</h2><p class=\"sub\">Accounts allowed to sign in. Passwords are stored in device flash (NVS).</p>";
  if (note.length()) p += "<div class=\"msg\">" + htmlEscape(note) + "</div>";
  p += "<div class=\"card\"><h3>Existing users (" + String(userCount) + "/" + String(MAX_USERS) + ")</h3>";
  p += "<table><tr><th>Username</th><th style=\"text-align:right;\">Action</th></tr>";
  for (int i = 0; i < userCount; i++) {
    p += "<tr><td>" + htmlEscape(userNames[i]) + "</td><td style=\"text-align:right;\">";
    if (userCount > 1) {
      p += "<form method=\"POST\" action=\"/users/delete\" style=\"display:inline;\" "
           "onsubmit=\"return confirm('Delete user " + htmlEscape(userNames[i]) + "?');\">";
      p += "<input type=\"hidden\" name=\"user\" value=\"" + htmlEscape(userNames[i]) + "\">";
      p += "<button class=\"danger\" style=\"margin:0;padding:5px 10px;\">Delete</button></form>";
    } else {
      p += "<span class=\"sub\">last account</span>";
    }
    p += "</td></tr>";
  }
  p += "</table></div>";
  p += "<div class=\"card\"><h3>Add user</h3><form method=\"POST\" action=\"/users/add\">";
  p += "<div class=\"row\"><div><label>Username</label><input name=\"user\" autocomplete=\"off\"></div>";
  p += "<div><label>Password</label><input name=\"pass\" type=\"text\" autocomplete=\"off\"></div></div>";
  p += "<button type=\"submit\">Add user</button></form></div>";
  p += "</div></body></html>";
  httpServer.send(200, "text/html", p);
}

void handleUsersAdd() {
  if (!requireAuth()) return;
  String u = httpServer.arg("user"); u.trim();
  String pw = httpServer.arg("pass");
  String msg;
  if (u.length() == 0 || pw.length() == 0)      msg = "Username and password are required.";
  else if (userExists(u))                        msg = "That username already exists.";
  else if (userCount >= MAX_USERS)               msg = "User limit reached.";
  else if (userAdd(u, pw))                       msg = "User '" + u + "' added.";
  else                                           msg = "Could not add user.";
  httpServer.sendHeader("Location", "/users?m=" + urlEncode(msg));
  httpServer.send(302, "text/plain", "");
}

void handleUsersDelete() {
  if (!requireAuth()) return;
  String u = httpServer.arg("user");
  String msg = userDelete(u) ? ("User '" + u + "' deleted.") : "Could not delete user.";
  httpServer.sendHeader("Location", "/users?m=" + urlEncode(msg));
  httpServer.send(302, "text/plain", "");
}

// Minimal percent-encoding for redirect messages
String urlEncode(const String& s) {
  String o; char b[4];
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (isalnum((unsigned char)c)) o += c;
    else if (c == ' ') o += "%20";
    else { sprintf(b, "%%%02X", (unsigned char)c); o += b; }
  }
  return o;
}

// ─────────────────────────────────────────────────────────────────
//  WebSocket handlers (one per terminal)
// ─────────────────────────────────────────────────────────────────
void handleWs(HardwareSerial& uart, uint8_t* payload, size_t length) {
  if (length > 6 && payload[0] == 0x02) {              // baud command
    String cmd = String((char*)payload + 1, length - 1);
    cmd.trim();
    if (cmd.startsWith("BAUD:")) {
      uint32_t nb = cmd.substring(5).toInt();
      if (nb > 0) { uart.updateBaudRate(nb); Serial.printf("[RS232] Baud → %u\n", nb); }
    }
    return;
  }
  uart.write(payload, length);
}

void onWsEvent1(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:    Serial.printf("[WS1] #%u connected\n", num); break;
    case WStype_DISCONNECTED: Serial.printf("[WS1] #%u disconnected\n", num); break;
    case WStype_TEXT:
    case WStype_BIN:
      if (cfg1.enabled) handleWs(RS232A, payload, length);
      break;
    default: break;
  }
}

void onWsEvent2(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:    Serial.printf("[WS2] #%u connected\n", num); break;
    case WStype_DISCONNECTED: Serial.printf("[WS2] #%u disconnected\n", num); break;
    case WStype_TEXT:
    case WStype_BIN:
      if (cfg2.enabled) handleWs(RS232B, payload, length);
      break;
    default: break;
  }
}

// ─────────────────────────────────────────────────────────────────
//  setup()
// ─────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);

  // Persistent stores
  prefs.begin("term", false);
  userPrefs.begin("users", false);

  configLoad();

  // Seed the default account on first boot
  usersLoad();
  if (userCount == 0) {
    userAdd(DEFAULT_USER, DEFAULT_PASS);
    Serial.printf("[USERS] Seeded default account '%s'\n", DEFAULT_USER);
  }

  // Bring up both RS232 UARTs from saved config
  applyUartConfig();

  // WiFi AP
  startAP();

  // Ethernet (W5500 over SPI)
  Network.onEvent(onEthEvent);
  SPI.begin(ETH_SPI_SCK, ETH_SPI_MISO, ETH_SPI_MOSI);
  ETH.begin(ETH_PHY_TYPE, ETH_PHY_ADDR, ETH_PHY_CS, ETH_PHY_IRQ, ETH_PHY_RST, SPI);
  Serial.println("[ETH] W5500 init, waiting for DHCP…");

  // Collect the Cookie header so session auth can read it
  const char* headerKeys[] = { "Cookie" };
  httpServer.collectHeaders(headerKeys, 1);

  // HTTP routes
  httpServer.on("/",              HTTP_GET,  []() { httpServer.sendHeader("Location", "/terminal"); httpServer.send(302); });
  httpServer.on("/login",         HTTP_GET,  handleLoginGet);
  httpServer.on("/login",         HTTP_POST, handleLoginPost);
  httpServer.on("/logout",        HTTP_GET,  handleLogout);
  httpServer.on("/terminal",      HTTP_GET,  handleTerminal);
  httpServer.on("/settings",      HTTP_GET,  handleSettingsGet);
  httpServer.on("/settings",      HTTP_POST, handleSettingsPost);
  httpServer.on("/users",         HTTP_GET,  handleUsersGet);
  httpServer.on("/users/add",     HTTP_POST, handleUsersAdd);
  httpServer.on("/users/delete",  HTTP_POST, handleUsersDelete);
  httpServer.onNotFound([]() {
    httpServer.sendHeader("Location", isAuthed() ? "/terminal" : "/login");
    httpServer.send(302);
  });
  httpServer.begin();
  Serial.println("[HTTP] Web server on port 80");

  // WebSockets — one per terminal
  wsServer1.begin(); wsServer1.onEvent(onWsEvent1);
  wsServer2.begin(); wsServer2.onEvent(onWsEvent2);
  Serial.printf("[WS] Terminal01 on :%d, Terminal02 on :%d\n", WS_PORT_T1, WS_PORT_T2);

  Serial.println("\n=== ESP32-S3-ETH DUAL RS232 Terminal Ready ===");
}

// ─────────────────────────────────────────────────────────────────
//  loop()
// ─────────────────────────────────────────────────────────────────
void loop() {
  httpServer.handleClient();
  wsServer1.loop();
  wsServer2.loop();

  static uint8_t buf1[512];
  static uint8_t buf2[512];

  if (cfg1.enabled) {
    size_t n = 0;
    while (RS232A.available() && n < sizeof(buf1)) buf1[n++] = (uint8_t)RS232A.read();
    if (n > 0) wsServer1.broadcastBIN(buf1, n);
  }
  if (cfg2.enabled) {
    size_t n = 0;
    while (RS232B.available() && n < sizeof(buf2)) buf2[n++] = (uint8_t)RS232B.read();
    if (n > 0) wsServer2.broadcastBIN(buf2, n);
  }
}
