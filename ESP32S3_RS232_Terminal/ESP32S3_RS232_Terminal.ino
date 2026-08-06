/*
 * ESP32-S3-ETH RS232 Web Terminal  (Waveshare ESP32-S3-ETH / W5500)
 * =================================================================
 * - Wired Ethernet (W5500 over SPI) with DHCP
 * - ALSO broadcasts a WiFi Access Point at the same time
 * - The AP's SSID + password are configurable from the web GUI
 *   and saved to flash (NVS) so they survive reboots
 * - Browser-based xterm.js terminal bridged to RS232 over WebSockets
 *
 * Access the terminal EITHER way:
 *   • Over Ethernet  → http://<DHCP-IP shown in the web top bar>
 *   • Over WiFi      → connect to the AP, then http://192.168.4.1
 *
 * ── Wiring — RS232-TTL Module ──────────────────────────────────────
 *   RS232-TTL RX  →  ESP32-S3 GPIO17 (TX)
 *   RS232-TTL TX  →  ESP32-S3 GPIO16 (RX)
 *   RS232-TTL VCC →  3.3V
 *   RS232-TTL GND →  GND
 *
 * ── W5500 Ethernet (already wired on-board) ────────────────────────
 *   CS=GPIO14  SCLK=GPIO12  MISO=GPIO13  MOSI=GPIO11  RST=GPIO9  INT=GPIO10
 *
 * ── SSD1306 OLED Display (GME12864-11-12-14) ───────────────────────
 *   OLED VCC  →  3.3V
 *   OLED GND  →  GND
 *   OLED SDA  →  GPIO1
 *   OLED SCL  →  GPIO2
 *   (GPIO4/5/6/7 are used by the on-board SD/TF card — do NOT use)
 *
 * Required Libraries (Arduino Library Manager):
 *   - arduinoWebSockets  by Markus Sattler   (search "WebSockets")
 *   - Adafruit SSD1306   by Adafruit
 *   - Adafruit GFX       by Adafruit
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
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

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
//  RS232 UART
// ─────────────────────────────────────────────────────────────────
#define RS232_BAUD  115200
#define RS232_RX    16    // ← RS232-TTL TX
#define RS232_TX    17    // → RS232-TTL RX

// ─────────────────────────────────────────────────────────────────
//  OLED  — SSD1306 128x64 I2C
// ─────────────────────────────────────────────────────────────────
#define OLED_WIDTH   128
#define OLED_HEIGHT   64
#define OLED_ADDR    0x3C
#define OLED_SDA      1     // GPIO4/5/6/7 reserved for on-board SD card
#define OLED_SCL      2
#define OLED_RESET   -1

// ─────────────────────────────────────────────────────────────────
//  DEFAULTS (used only until changed from the web GUI)
// ─────────────────────────────────────────────────────────────────
#define DEFAULT_AP_SSID  "ESP32-Terminal"
#define DEFAULT_AP_PASS  "terminal123"     // min 8 chars, or "" for open

// ─────────────────────────────────────────────────────────────────
//  OBJECTS / STATE
// ─────────────────────────────────────────────────────────────────
HardwareSerial    RS232(1);
WebServer         httpServer(80);
WebSocketsServer  wsServer(81);
Preferences       prefs;
Adafruit_SSD1306  oled(OLED_WIDTH, OLED_HEIGHT, &Wire, OLED_RESET);

static bool    ethConnected = false;
static String  currentIP    = "waiting for DHCP…";
static String  apSsid       = DEFAULT_AP_SSID;
static String  apPass       = DEFAULT_AP_PASS;

// ─────────────────────────────────────────────────────────────────
//  OLED helper functions
// ─────────────────────────────────────────────────────────────────
void oledSplash() {
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);
  oled.setCursor(16, 0);
  oled.println("ESP32-S3-ETH");
  oled.setCursor(12, 12);
  oled.println("RS232 Terminal");
  oled.drawLine(0, 23, 127, 23, SSD1306_WHITE);
  oled.setCursor(0, 28);
  oled.println("Ethernet:");
  oled.setCursor(0, 40);
  oled.println("Connecting...");
  oled.setCursor(0, 52);
  oled.setTextSize(1);
  oled.print("WiFi: ");
  oled.println(apSsid);
  oled.display();
}

void splitIP(const String& ip, String& line1, String& line2) {
  int first = ip.indexOf('.');
  int second = (first >= 0) ? ip.indexOf('.', first + 1) : -1;
  if (second >= 0) {
    line1 = ip.substring(0, second + 1);
    line2 = ip.substring(second + 1);
  } else {
    line1 = ip;
    line2 = "";
  }
}

void oledShowStatus(const String& ethIp, bool ethOk, const String& wifiSsid) {
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);
  oled.setCursor(12, 0);
  oled.println("ESP32-S3-ETH Term");
  oled.drawLine(0, 10, 127, 10, SSD1306_WHITE);
  
  // Ethernet status
  oled.setCursor(0, 13);
  oled.print("ETH: ");
  oled.println(ethOk ? "Connected" : "Disconnected");
  
  // Ethernet IP (big text if connected)
  if (ethOk && ethIp.length() > 0) {
    String line1, line2;
    splitIP(ethIp, line1, line2);
    oled.setTextSize(2);
    oled.setCursor(0, 24);
    oled.println(line1);
    if (line2.length() > 0) {
      oled.setCursor(0, 40);
      if (line2.length() > 10) oled.setTextSize(1);
      oled.println(line2);
    }
    // WiFi AP at bottom
    oled.setTextSize(1);
    oled.setCursor(0, 56);
    oled.print("AP: ");
    if (wifiSsid.length() > 11) {
      oled.print(wifiSsid.substring(0, 11));
      oled.print("..");
    } else {
      oled.print(wifiSsid);
    }
  } else {
    // No ETH, show WiFi prominently
    oled.setCursor(0, 25);
    oled.println("WiFi AP Active:");
    oled.setTextSize(2);
    oled.setCursor(0, 38);
    if (wifiSsid.length() > 10) {
      oled.setTextSize(1);
      oled.setCursor(0, 40);
    }
    oled.println(wifiSsid);
    oled.setTextSize(1);
    oled.setCursor(0, 56);
    oled.println("192.168.4.1");
  }
  oled.display();
}

// ─────────────────────────────────────────────────────────────────
//  Start / restart the WiFi Access Point with current credentials
// ─────────────────────────────────────────────────────────────────
void startAP() {
  WiFi.softAPdisconnect(true);
  delay(50);
  WiFi.mode(WIFI_AP);
  // WPA2 needs >=8 chars; otherwise open network
  if (apPass.length() >= 8) {
    WiFi.softAP(apSsid.c_str(), apPass.c_str());
  } else {
    WiFi.softAP(apSsid.c_str());   // open
  }
  Serial.printf("[WiFi] AP SSID: %s  (%s)\n",
                apSsid.c_str(),
                apPass.length() >= 8 ? "WPA2" : "OPEN");
  Serial.printf("[WiFi] AP IP  : %s\n", WiFi.softAPIP().toString().c_str());
  oledShowStatus(currentIP, ethConnected, apSsid);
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
      oledShowStatus(currentIP, ethConnected, apSsid);
      break;
    case ARDUINO_EVENT_ETH_LOST_IP:
      currentIP    = "lost IP";
      ethConnected = false;
      Serial.println("[ETH] Lost IP");
      oledShowStatus(currentIP, ethConnected, apSsid);
      break;
    case ARDUINO_EVENT_ETH_DISCONNECTED:
      currentIP    = "no link";
      ethConnected = false;
      Serial.println("[ETH] Disconnected");
      oledShowStatus(currentIP, ethConnected, apSsid);
      break;
    default: break;
  }
}

// ─────────────────────────────────────────────────────────────────
//  HTML page (xterm.js terminal + settings panel)
// ─────────────────────────────────────────────────────────────────
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>ESP32-S3 RS232 Terminal</title>
  <link rel="stylesheet"
        href="https://cdn.jsdelivr.net/npm/xterm@5.3.0/css/xterm.min.css"/>
  <style>
    *,*::before,*::after{box-sizing:border-box;margin:0;padding:0;}
    html,body{height:100%;background:#0d0d0d;display:flex;flex-direction:column;font-family:'Consolas',monospace;}
    #topbar{background:#1a1a2e;color:#a0a8c0;font-size:13px;padding:7px 14px;
            display:flex;align-items:center;gap:10px;border-bottom:1px solid #2a2a4a;flex-shrink:0;}
    #dot{width:10px;height:10px;border-radius:50%;background:#e74c3c;transition:background .4s;}
    #dot.on{background:#2ecc71;}
    .info{font-size:11px;color:#6272a4;}
    .info b{color:#89b4fa;font-weight:normal;}
    #spacer{margin-left:auto;}
    #baud-wrap{display:flex;align-items:center;gap:6px;}
    #baud-wrap label{font-size:11px;color:#6272a4;}
    #baud-select,#gear{background:#0d0d0d;color:#cdd6f4;border:1px solid #3a3a5a;
            border-radius:4px;padding:2px 6px;font-size:12px;cursor:pointer;}
    #gear{padding:2px 8px;}
    #terminal-wrap{flex:1;padding:4px 6px;overflow:hidden;}

    /* settings overlay */
    #overlay{position:fixed;inset:0;background:rgba(0,0,0,.6);display:none;
             align-items:center;justify-content:center;z-index:20;}
    #overlay.show{display:flex;}
    #panel{background:#1a1a2e;border:1px solid #3a3a5a;border-radius:10px;
           padding:22px 24px;width:320px;max-width:90vw;color:#cdd6f4;}
    #panel h2{font-size:16px;margin-bottom:4px;color:#89b4fa;}
    #panel p.sub{font-size:11px;color:#6272a4;margin-bottom:16px;}
    #panel label{display:block;font-size:12px;color:#a0a8c0;margin:10px 0 4px;}
    #panel input{width:100%;background:#0d0d0d;color:#cdd6f4;border:1px solid #3a3a5a;
                 border-radius:6px;padding:8px 10px;font-size:13px;}
    #panel .hint{font-size:10px;color:#6272a4;margin-top:3px;}
    #panel .row{display:flex;gap:10px;margin-top:18px;}
    #panel button{flex:1;border:none;border-radius:6px;padding:9px;font-size:13px;cursor:pointer;}
    #save{background:#2ecc71;color:#04150a;font-weight:bold;}
    #cancel{background:#33334d;color:#cdd6f4;}
    #msg{font-size:11px;margin-top:12px;min-height:14px;}
  </style>
</head>
<body>
  <div id="topbar">
    <span id="dot"></span>
    <span id="status-text" class="info">Connecting…</span>
    <span class="info">│ ETH: <b id="ethip">…</b></span>
    <span class="info">│ AP: <b id="apssid">…</b></span>
    <span id="spacer"></span>
    <div id="baud-wrap">
      <label>Baud:</label>
      <select id="baud-select">
        <option value="9600">9600</option>
        <option value="19200">19200</option>
        <option value="38400">38400</option>
        <option value="57600">57600</option>
        <option value="115200" selected>115200</option>
      </select>
    </div>
    <button id="gear" title="WiFi settings">⚙ WiFi</button>
  </div>
  <div id="terminal-wrap"></div>

  <!-- settings overlay -->
  <div id="overlay">
    <div id="panel">
      <h2>WiFi Access Point</h2>
      <p class="sub">Set the network name &amp; password this device broadcasts.</p>
      <label for="ssid">Network name (SSID)</label>
      <input id="ssid" type="text" maxlength="31" autocomplete="off" spellcheck="false">
      <label for="pass">Password</label>
      <input id="pass" type="text" maxlength="63" autocomplete="off" spellcheck="false"
             placeholder="leave blank to keep current">
      <div class="hint">Min 8 characters for a secured network. Clear it and type
        <b>OPEN</b> to make an open network.</div>
      <div id="msg"></div>
      <div class="row">
        <button id="cancel">Cancel</button>
        <button id="save">Save &amp; Apply</button>
      </div>
    </div>
  </div>

  <script src="https://cdn.jsdelivr.net/npm/xterm@5.3.0/lib/xterm.min.js"></script>
  <script src="https://cdn.jsdelivr.net/npm/xterm-addon-fit@0.8.0/lib/xterm-addon-fit.min.js"></script>
  <script>
  (function(){
    const term=new Terminal({cursorBlink:true,fontSize:14,
      fontFamily:"'Consolas','Courier New',monospace",
      theme:{background:'#0d0d0d',foreground:'#cdd6f4',cursor:'#89b4fa',
        black:'#45475a',red:'#f38ba8',green:'#a6e3a1',yellow:'#f9e2af',
        blue:'#89b4fa',magenta:'#cba6f7',cyan:'#89dceb',white:'#bac2de'}});
    const fit=new FitAddon.FitAddon();term.loadAddon(fit);
    term.open(document.getElementById('terminal-wrap'));fit.fit();
    window.addEventListener('resize',()=>fit.fit());

    const dot=document.getElementById('dot');
    const statusText=document.getElementById('status-text');
    function setStatus(ok,msg){dot.classList.toggle('on',ok);statusText.textContent=msg;}

    // ── WebSocket to RS232 ──
    let ws;
    function connect(){
      ws=new WebSocket('ws://'+location.hostname+':81/');
      ws.binaryType='arraybuffer';
      ws.onopen=()=>{setStatus(true,'Connected');
        term.write('\r\n\x1b[32m[Terminal connected — press Enter to start]\x1b[0m\r\n');};
      ws.onclose=()=>{setStatus(false,'Disconnected — retrying…');
        term.write('\r\n\x1b[31m[Connection lost — reconnecting…]\x1b[0m\r\n');
        setTimeout(connect,3000);};
      ws.onerror=()=>ws.close();
      ws.onmessage=(e)=>{term.write(e.data instanceof ArrayBuffer?new Uint8Array(e.data):e.data);};
    }
    connect();
    term.onData(d=>{if(ws&&ws.readyState===WebSocket.OPEN)ws.send(d);});

    // ── baud selector ──
    document.getElementById('baud-select').addEventListener('change',function(){
      if(ws&&ws.readyState===WebSocket.OPEN){
        ws.send('\x02BAUD:'+this.value+'\n');
        term.write('\r\n\x1b[33m[Baud rate change requested: '+this.value+']\x1b[0m\r\n');}
    });

    // ── status poll (ETH IP + AP SSID) ──
    async function poll(){
      try{
        const r=await fetch('/status');const j=await r.json();
        document.getElementById('ethip').textContent=j.ethip||'—';
        document.getElementById('apssid').textContent=j.apssid||'—';
        document.getElementById('ssid').placeholder=j.apssid||'';
      }catch(e){}
    }
    poll();setInterval(poll,4000);

    // ── settings overlay ──
    const overlay=document.getElementById('overlay');
    const msg=document.getElementById('msg');
    document.getElementById('gear').onclick=()=>{
      msg.textContent='';
      fetch('/status').then(r=>r.json()).then(j=>{
        document.getElementById('ssid').value=j.apssid||'';
        document.getElementById('pass').value='';
      });
      overlay.classList.add('show');
    };
    document.getElementById('cancel').onclick=()=>overlay.classList.remove('show');
    overlay.addEventListener('click',e=>{if(e.target===overlay)overlay.classList.remove('show');});

    document.getElementById('save').onclick=async ()=>{
      const ssid=document.getElementById('ssid').value.trim();
      const pass=document.getElementById('pass').value;
      if(!ssid){msg.style.color='#f38ba8';msg.textContent='SSID cannot be empty.';return;}
      if(pass!=='' && pass!=='OPEN' && pass.length<8){
        msg.style.color='#f38ba8';msg.textContent='Password must be 8+ chars (or OPEN).';return;}
      msg.style.color='#f9e2af';msg.textContent='Saving…';
      try{
        const body=new URLSearchParams();body.append('ssid',ssid);body.append('pass',pass);
        const r=await fetch('/save',{method:'POST',
          headers:{'Content-Type':'application/x-www-form-urlencoded'},body});
        if(r.ok){
          msg.style.color='#a6e3a1';
          msg.textContent='Saved! The WiFi network is restarting — reconnect if needed.';
          setTimeout(()=>overlay.classList.remove('show'),2500);
        }else{msg.style.color='#f38ba8';msg.textContent='Save failed.';}
      }catch(e){msg.style.color='#f38ba8';msg.textContent='Save failed (connection lost).';}
    };
  })();
  </script>
</body>
</html>
)rawliteral";

// ─────────────────────────────────────────────────────────────────
//  WebSocket handler
// ─────────────────────────────────────────────────────────────────
void onWsEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:
      Serial.printf("[WS] Client #%u connected\n", num);
      break;
    case WStype_DISCONNECTED:
      Serial.printf("[WS] Client #%u disconnected\n", num);
      break;
    case WStype_TEXT:
    case WStype_BIN:
      if (length > 6 && payload[0] == 0x02) {           // baud command
        String cmd = String((char*)payload + 1, length - 1);
        cmd.trim();
        if (cmd.startsWith("BAUD:")) {
          uint32_t nb = cmd.substring(5).toInt();
          if (nb > 0) { RS232.updateBaudRate(nb); Serial.printf("[RS232] Baud → %u\n", nb); }
        }
        break;
      }
      RS232.write(payload, length);
      break;
    default: break;
  }
}

// ─────────────────────────────────────────────────────────────────
//  HTTP handlers
// ─────────────────────────────────────────────────────────────────
void handleRoot()   { httpServer.send_P(200, "text/html", INDEX_HTML); }

void handleStatus() {
  String j = "{\"ethip\":\"" + currentIP + "\",\"apssid\":\"" + apSsid +
             "\",\"ethup\":" + (ethConnected ? "true" : "false") + "}";
  httpServer.send(200, "application/json", j);
}

void handleSave() {
  bool changed = false;
  if (httpServer.hasArg("ssid")) {
    String s = httpServer.arg("ssid");
    if (s.length() > 0) { apSsid = s; changed = true; }
  }
  if (httpServer.hasArg("pass")) {
    String p = httpServer.arg("pass");
    if (p == "OPEN") { apPass = ""; changed = true; }        // explicit open
    else if (p.length() > 0) { apPass = p; changed = true; } // blank = keep current
  }
  if (changed) {
    prefs.putString("ssid", apSsid);
    prefs.putString("pass", apPass);
    Serial.printf("[CFG] Saved SSID='%s'\n", apSsid.c_str());
  }
  httpServer.send(200, "application/json", "{\"ok\":true}");
  delay(150);
  startAP();   // re-broadcast with new credentials
}

// ─────────────────────────────────────────────────────────────────
//  setup()
// ─────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);

  // OLED init
  Wire.begin(OLED_SDA, OLED_SCL);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    Serial.println("[OLED] SSD1306 not found — check wiring!");
    // Continue without OLED
  } else {
    Serial.println("[OLED] SSD1306 OK");
    oledSplash();
  }

  // Load saved AP credentials
  prefs.begin("term", false);
  apSsid = prefs.getString("ssid", DEFAULT_AP_SSID);
  apPass = prefs.getString("pass", DEFAULT_AP_PASS);

  // RS232
  RS232.begin(RS232_BAUD, SERIAL_8N1, RS232_RX, RS232_TX);
  Serial.println("[RS232] UART started");

  // WiFi AP
  startAP();

  // Ethernet (W5500 over SPI)
  Network.onEvent(onEthEvent);
  SPI.begin(ETH_SPI_SCK, ETH_SPI_MISO, ETH_SPI_MOSI);
  ETH.begin(ETH_PHY_TYPE, ETH_PHY_ADDR, ETH_PHY_CS, ETH_PHY_IRQ, ETH_PHY_RST, SPI);
  Serial.println("[ETH] W5500 init, waiting for DHCP…");

  // HTTP routes
  httpServer.on("/",       HTTP_GET,  handleRoot);
  httpServer.on("/status", HTTP_GET,  handleStatus);
  httpServer.on("/save",   HTTP_POST, handleSave);
  httpServer.onNotFound([]() { httpServer.sendHeader("Location", "/"); httpServer.send(302); });
  httpServer.begin();
  Serial.println("[HTTP] Web server on port 80");

  // WebSocket
  wsServer.begin();
  wsServer.onEvent(onWsEvent);
  Serial.println("[WS] WebSocket server on port 81");

  Serial.println("\n=== ESP32-S3-ETH RS232 Terminal Ready ===");
}

// ─────────────────────────────────────────────────────────────────
//  loop()
// ─────────────────────────────────────────────────────────────────
void loop() {
  httpServer.handleClient();
  wsServer.loop();

  static uint8_t buf[512];
  size_t n = 0;
  while (RS232.available() && n < sizeof(buf)) buf[n++] = (uint8_t)RS232.read();
  if (n > 0) wsServer.broadcastBIN(buf, n);
}
