// ============================================================
//    ESP8266 WiFi Repeater — With 0.96" OLED Display
// ============================================================
// Board  : NodeMCU 1.0 / ESP8266 (Arduino IDE)
// Core   : ESP8266 Arduino Core >= 3.0.0
//
// MANDATORY Arduino IDE Settings:
//   Tools -> lwIP Variant   -> "v2 Higher Bandwidth"
//   Tools -> CPU Frequency  -> "160 MHz"
//
// OLED Library: U8g2 by olikraus (Install via Library Manager)
// OLED Wiring (I2C):
//   OLED VCC  -> 3.3V
//   OLED GND  -> GND
//   OLED SDA  -> D2 (GPIO 4)
//   OLED SCL  -> D1 (GPIO 5)
//
// SECURITY: Set your local router/hotspot credentials below.
// Do not commit real passwords to a public repository.
// ============================================================

#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <lwip/napt.h>
#include <lwip/dns.h>
#include <Ticker.h>
#include <U8g2lib.h>
#include <Wire.h>

// ============================================================
//                   CONFIGURE THESE LOCALLY
// ============================================================
#define STA_SSID        "YOUR_ROUTER_SSID"
#define STA_PASSWORD    "YOUR_ROUTER_PASSWORD"
#define AP_SSID         "ESP8266_Extender"
#define AP_PASSWORD     "YOUR_HOTSPOT_PASSWORD"  // minimum 8 characters

// DNS upstream server (Google DNS)
#define DNS_UPSTREAM_1  "8.8.8.8"
#define DNS_UPSTREAM_2  "8.8.4.4"

// SoftAP fixed IP settings
IPAddress AP_IP      (192, 168, 4,   1);
IPAddress AP_GATEWAY (192, 168, 4,   1);
IPAddress AP_SUBNET  (255, 255, 255, 0);

// NAT table sizes
#define NAPT_MAX        512
#define NAPT_PORT_MAX   10

// Heap safety threshold
#define HEAP_WARN_LEVEL 8000

// Intervals
#define STATUS_INTERVAL_MS   6000
#define RECONNECT_DELAY_MS  12000
#define OLED_UPDATE_MS       1000
#define SPEED_SAMPLE_MS      1000

U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

WiFiUDP dnsUdp;
#define DNS_PORT        53
#define DNS_BUF_SIZE    512

uint8_t dnsBuf[DNS_BUF_SIZE];
bool repeaterActive = false;
uint8_t staChannel = 6;
Ticker statusTicker;
Ticker oledTicker;

// NOTE: These counters measure packets handled by this DNS proxy only.
// They do not represent total NAT-forwarded Wi-Fi throughput.
volatile uint32_t bytesReceived = 0;
volatile uint32_t bytesSent = 0;

float speedIn = 0.0f;
float speedOut = 0.0f;
bool oledReady = false;
uint32_t lastSampleTime = 0;
uint32_t lastBytesIn = 0;
uint32_t lastBytesOut = 0;

void showBootScreen();
void updateOLED();
void printStatus();
void startRepeater();
void reconnectSTA();
void startAP(uint8_t channel);
void syncAPChannel();
void enableNAT();
void startDNSForwarder();
void forwardDNS();
bool connectSTA();

void setup() {
  Serial.begin(115200);
  delay(1000);

  Wire.begin(4, 5);  // SDA=GPIO4 (D2), SCL=GPIO5 (D1)
  u8g2.begin();
  oledReady = true;
  showBootScreen();

  Serial.println();
  Serial.println("ESP8266 WiFi Repeater - OLED Edition");

  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);

  startRepeater();
  statusTicker.attach_ms(STATUS_INTERVAL_MS, printStatus);
  oledTicker.attach_ms(OLED_UPDATE_MS, updateOLED);
  lastSampleTime = millis();
}

void loop() {
  static unsigned long lastReconnect = 0;
  yield();

  forwardDNS();

  uint32_t now = millis();
  if (now - lastSampleTime >= SPEED_SAMPLE_MS) {
    uint32_t elapsed = now - lastSampleTime;
    uint32_t deltaIn = bytesReceived - lastBytesIn;
    uint32_t deltaOut = bytesSent - lastBytesOut;

    speedIn = (deltaIn / 1024.0f) / (elapsed / 1000.0f);
    speedOut = (deltaOut / 1024.0f) / (elapsed / 1000.0f);
    lastBytesIn = bytesReceived;
    lastBytesOut = bytesSent;
    lastSampleTime = now;
  }

  if (repeaterActive && ESP.getFreeHeap() < HEAP_WARN_LEVEL) {
    Serial.println("[WARN] Low heap! Restarting NAT...");
    ip_napt_enable_no(SOFTAP_IF, 0);
    delay(200);
    enableNAT();
  }

  if (WiFi.status() != WL_CONNECTED) {
    if (repeaterActive) {
      Serial.println("[STA] Disconnected! NAT paused.");
      repeaterActive = false;
      ip_napt_enable_no(SOFTAP_IF, 0);
    }
    if (millis() - lastReconnect >= RECONNECT_DELAY_MS) {
      lastReconnect = millis();
      reconnectSTA();
    }
  }
}

void showBootScreen() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(10, 20, "WiFi Repeater");
  u8g2.setFont(u8g2_font_5x7_tf);
  u8g2.drawStr(18, 34, "ESP8266 OLED Ed.");
  u8g2.drawStr(22, 48, "Connecting...");
  u8g2.drawCircle(64, 58, 4, U8G2_DRAW_UPPER_RIGHT | U8G2_DRAW_UPPER_LEFT);
  u8g2.drawCircle(64, 58, 7, U8G2_DRAW_UPPER_RIGHT | U8G2_DRAW_UPPER_LEFT);
  u8g2.drawPixel(64, 58);
  u8g2.sendBuffer();
}

void updateOLED() {
  if (!oledReady) return;

  uint8_t clients = WiFi.softAPgetStationNum();
  bool staOk = (WiFi.status() == WL_CONNECTED);
  int32_t rssi = staOk ? WiFi.RSSI() : 0;
  uint32_t heapK = ESP.getFreeHeap() / 1024;

  char inBuf[16], outBuf[16];
  if (speedIn < 1.0f) snprintf(inBuf, sizeof(inBuf), "%u B/s", (uint32_t)(speedIn * 1024));
  else if (speedIn < 1024.0f) snprintf(inBuf, sizeof(inBuf), "%.1f KB/s", speedIn);
  else snprintf(inBuf, sizeof(inBuf), "%.2f MB/s", speedIn / 1024.0f);

  if (speedOut < 1.0f) snprintf(outBuf, sizeof(outBuf), "%u B/s", (uint32_t)(speedOut * 1024));
  else if (speedOut < 1024.0f) snprintf(outBuf, sizeof(outBuf), "%.1f KB/s", speedOut);
  else snprintf(outBuf, sizeof(outBuf), "%.2f MB/s", speedOut / 1024.0f);

  char devBuf[10], rssiBuf[12], heapBuf[10], chBuf[8];
  snprintf(devBuf, sizeof(devBuf), "D:%u", clients);
  snprintf(rssiBuf, sizeof(rssiBuf), "%d dBm", (int)rssi);
  snprintf(heapBuf, sizeof(heapBuf), "%uK", (uint32_t)heapK);
  snprintf(chBuf, sizeof(chBuf), "Ch:%u", staChannel);

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawRBox(0, 0, 28, 12, 2);
  u8g2.setDrawColor(0);
  u8g2.drawStr(2, 10, devBuf);
  u8g2.setDrawColor(1);
  u8g2.setFont(u8g2_font_5x7_tf);
  u8g2.drawStr(32, 9, "ESP8266 Repeater");
  if (repeaterActive) u8g2.drawDisc(124, 6, 3);
  else u8g2.drawCircle(124, 6, 3);

  u8g2.drawHLine(0, 14, 128);
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 25, "IN :");
  u8g2.drawRFrame(30, 16, 60, 10, 2);
  uint8_t fillIn = (uint8_t)min((speedIn / 500.0f) * 60.0f, 60.0f);
  if (fillIn > 0) u8g2.drawRBox(30, 16, fillIn, 10, 2);
  u8g2.setFont(u8g2_font_5x7_tf);
  u8g2.drawStr(93, 25, inBuf);

  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 38, "OUT:");
  u8g2.drawRFrame(30, 29, 60, 10, 2);
  uint8_t fillOut = (uint8_t)min((speedOut / 500.0f) * 60.0f, 60.0f);
  if (fillOut > 0) u8g2.drawRBox(30, 29, fillOut, 10, 2);
  u8g2.setFont(u8g2_font_5x7_tf);
  u8g2.drawStr(93, 38, outBuf);

  u8g2.drawHLine(0, 42, 128);
  u8g2.drawStr(0, 51, staOk ? "STA: Connected" : "STA: Disconnected");
  u8g2.drawStr(95, 51, chBuf);

  if (staOk) {
    u8g2.drawStr(0, 62, rssiBuf);
    int bars = 0;
    if (rssi > -55) bars = 5;
    else if (rssi > -65) bars = 4;
    else if (rssi > -70) bars = 3;
    else if (rssi > -80) bars = 2;
    else if (rssi > -90) bars = 1;
    for (int i = 0; i < 5; i++) {
      uint8_t bx = 52 + i * 7;
      uint8_t bh = 3 + i * 2;
      uint8_t by = 62 - bh;
      if (i < bars) u8g2.drawBox(bx, by, 5, bh);
      else u8g2.drawFrame(bx, by, 5, bh);
    }
  } else {
    u8g2.drawStr(0, 62, "No upstream link");
  }

  char hLabel[14];
  snprintf(hLabel, sizeof(hLabel), "Heap:%s", heapBuf);
  u8g2.drawStr(90, 62, hLabel);
  u8g2.sendBuffer();
}

bool connectSTA() {
  Serial.print("[STA] Connecting to: ");
  Serial.println(STA_SSID);

  if (oledReady) {
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(0, 20, "Connecting to:");
    u8g2.drawStr(0, 34, STA_SSID);
    u8g2.sendBuffer();
  }

  WiFi.begin(STA_SSID, STA_PASSWORD);
  for (int i = 0; i < 40; i++) {
    if (WiFi.status() == WL_CONNECTED) break;
    delay(500);
    Serial.print(".");
    yield();
    if (oledReady && (i % 4 == 0)) {
      u8g2.clearBuffer();
      u8g2.setFont(u8g2_font_6x10_tf);
      u8g2.drawStr(0, 20, "Connecting to:");
      u8g2.drawStr(0, 34, STA_SSID);
      char dots[5] = "....";
      dots[i % 4 + 1] = '\0';
      u8g2.drawStr(0, 50, dots);
      u8g2.sendBuffer();
    }
  }
  Serial.println();
  return WiFi.status() == WL_CONNECTED;
}

void reconnectSTA() {
  Serial.println("[STA] Reconnecting...");
  WiFi.disconnect();
  delay(500);
  if (connectSTA()) {
    Serial.println("[STA] Reconnected!");
    syncAPChannel();
    enableNAT();
    startDNSForwarder();
  } else Serial.println("[STA] Reconnect failed. Retry later.");
}

void startAP(uint8_t channel) {
  WiFi.softAPdisconnect(true);
  delay(300);
  WiFi.softAPConfig(AP_IP, AP_GATEWAY, AP_SUBNET);
  WiFi.softAP(AP_SSID, AP_PASSWORD, channel);
  delay(500);
  staChannel = channel;
  Serial.println("[AP] Hotspot started");
  Serial.print("[AP] SSID    : "); Serial.println(AP_SSID);
  Serial.print("[AP] IP      : "); Serial.println(WiFi.softAPIP());
  Serial.print("[AP] Channel : "); Serial.println(channel);
}

void syncAPChannel() {
  uint8_t routerCh = WiFi.channel();
  Serial.print("[AP] Router channel: "); Serial.println(routerCh);
  if (routerCh != staChannel) {
    Serial.println("[AP] Restarting AP on correct channel...");
    startAP(routerCh);
  }
}

void enableNAT() {
  ip_napt_init(NAPT_MAX, NAPT_PORT_MAX);
  err_t res = ip_napt_enable_no(SOFTAP_IF, 1);
  if (res == ERR_OK) {
    repeaterActive = true;
    Serial.println("[NAT] Enabled - repeater is ACTIVE");
    Serial.print("[AP] Hotspot: "); Serial.println(AP_SSID);
    Serial.print("[AP] Channel: "); Serial.println(staChannel);
    Serial.print("[SYS] Free heap: "); Serial.print(ESP.getFreeHeap()); Serial.println(" B");
  } else {
    Serial.println("[NAT] ERROR: Failed. Check lwIP v2 Higher Bandwidth setting.");
  }
}

void startDNSForwarder() {
  dnsUdp.stop();
  dnsUdp.begin(DNS_PORT);
  Serial.println("[DNS] Forwarder listening on port 53");
  Serial.print("[DNS] Upstream: "); Serial.println(DNS_UPSTREAM_1);
}

void forwardDNS() {
  int packetSize = dnsUdp.parsePacket();
  if (packetSize <= 0 || packetSize > DNS_BUF_SIZE) return;

  IPAddress clientIP = dnsUdp.remoteIP();
  uint16_t clientPort = dnsUdp.remotePort();
  int len = dnsUdp.read(dnsBuf, DNS_BUF_SIZE);
  if (len <= 0) return;

  bytesReceived += len;
  WiFiUDP upstreamUdp;
  upstreamUdp.begin(5353);
  upstreamUdp.beginPacket(DNS_UPSTREAM_1, DNS_PORT);
  upstreamUdp.write(dnsBuf, len);
  upstreamUdp.endPacket();

  unsigned long t = millis();
  while (millis() - t < 2000) {
    yield();
    int respSize = upstreamUdp.parsePacket();
    if (respSize > 0 && respSize <= DNS_BUF_SIZE) {
      int rLen = upstreamUdp.read(dnsBuf, DNS_BUF_SIZE);
      bytesSent += rLen;
      dnsUdp.beginPacket(clientIP, clientPort);
      dnsUdp.write(dnsBuf, rLen);
      dnsUdp.endPacket();
      break;
    }
  }
  upstreamUdp.stop();
}

void startRepeater() {
  WiFi.mode(WIFI_AP_STA);
  delay(200);
  startAP(staChannel);
  bool ok = connectSTA();
  if (ok) {
    Serial.println("[STA] Connected!");
    Serial.print("[STA] IP  : "); Serial.println(WiFi.localIP());
    Serial.print("[STA] GW  : "); Serial.println(WiFi.gatewayIP());
    Serial.print("[STA] DNS : "); Serial.println(WiFi.dnsIP());
    Serial.print("[STA] RSSI: "); Serial.print(WiFi.RSSI()); Serial.println(" dBm");
    syncAPChannel();
    enableNAT();
    startDNSForwarder();
  } else Serial.println("[STA] Could not connect. Will retry...");
}

void printStatus() {
  Serial.println("------------------------------------");
  Serial.print("Repeater: "); Serial.println(repeaterActive ? "ACTIVE" : "INACTIVE");
  Serial.print("STA: "); Serial.println(WiFi.status() == WL_CONNECTED ? "Connected" : "Disconnected");
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("RSSI: "); Serial.print(WiFi.RSSI()); Serial.println(" dBm");
    Serial.print("STA IP: "); Serial.println(WiFi.localIP());
  }
  Serial.print("AP IP: "); Serial.println(WiFi.softAPIP());
  Serial.print("Channel: "); Serial.println(staChannel);
  Serial.print("Clients: "); Serial.println(WiFi.softAPgetStationNum());
  Serial.print("Free Heap: "); Serial.print(ESP.getFreeHeap()); Serial.println(" B");
  Serial.print("DNS Proxy IN: "); Serial.print(speedIn, 2); Serial.println(" KB/s");
  Serial.print("DNS Proxy OUT: "); Serial.print(speedOut, 2); Serial.println(" KB/s");
  Serial.println("------------------------------------");
}
