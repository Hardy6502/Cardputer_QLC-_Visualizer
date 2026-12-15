#include <M5Cardputer.h>
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <ArtnetWifi.h>
#include <ArduinoJson.h>
#include <vector>

#define SD_SPI_SCK_PIN  40
#define SD_SPI_MISO_PIN 39
#define SD_SPI_MOSI_PIN 14
#define SD_SPI_CS_PIN   12

struct WheelSegment {
  uint8_t minVal;
  uint8_t maxVal;
  uint8_t r, g, b;
  String name;
};

struct QlcFixture {
  String name;
  uint8_t universe;
  uint16_t startAddr;
  uint8_t channels;
  std::vector<String> chNames;
  bool isMovingHead;
  int8_t chPan, chPanFine;
  int8_t chTilt, chTiltFine;
  int8_t chDimmer;
  int8_t chRed, chGreen, chBlue, chWhite;
  int8_t chStrobe;
  uint8_t strobeMin;
  int8_t chColorWheel;
  std::vector<WheelSegment> colorWheel;
  int8_t chGobo;
  std::vector<WheelSegment> goboWheel;
  bool inVC;
};

enum AppState { STATE_NET_SELECT, STATE_NET_INFO, STATE_MENU, STATE_VISUALIZER };
enum VisSubMode { VIS_OVERVIEW, VIS_DETAIL, VIS_DMX_BARS, VIS_UNIVERSE_MAP };

AppState appState = STATE_NET_SELECT;
VisSubMode visMode = VIS_OVERVIEW;

int netMenuSelection = 0; // 0 = Konfiguriertes WLAN, 1 = DMX-Hotspot (AP)

std::vector<String> showFiles;
int selectedShowIdx = 0;

std::vector<QlcFixture> fixtures;
int selectedFixtureIdx = 0;
String currentProjectName = "";

// Netzwerk & Remote
String wifiSsid = "", wifiPass = "";
String apSsid = "Cardputer-DMX", apPass = "12345678";
bool isApMode = false;
bool netConnected = false;
uint8_t remoteUniverse = 3; // 0-basiert (3 = QLC+ Universe 4)
uint8_t remoteDmx[512] = {0};
bool blackoutActive = false;
bool smokeActive = false;

ArtnetWifi artnet;
WiFiUDP udpOut;
M5Canvas canvas(&M5Cardputer.Display);

uint8_t dmxBuffer[4][512] = {0};
unsigned long lastPacketTime = 0;
uint8_t displayBrightness = 180;
uint8_t activeMapUniverse = 0;

void onDmxFrame(uint16_t universe, uint16_t length, uint8_t sequence, uint8_t* data);

void showStatusScreen(const String& line1, const String& line2 = "", uint16_t color = TFT_WHITE) {
  canvas.fillSprite(TFT_BLACK);
  canvas.setTextColor(color);
  canvas.setTextSize(1);
  canvas.setCursor(10, 45);
  canvas.println(line1);
  if (line2.length() > 0) {
    canvas.setCursor(10, 65);
    canvas.setTextColor(TFT_LIGHTGREY);
    canvas.println(line2);
  }
  canvas.pushSprite(0, 0);
}

void sendArtNetRemote() {
  uint8_t packet[18 + 512] = {0};
  memcpy(packet, "Art-Net\0", 8);
  packet[8] = 0x00; packet[9] = 0x50;
  packet[10] = 0x00; packet[11] = 14;
  packet[12] = 0;
  packet[13] = 0;
  packet[14] = remoteUniverse & 0xFF;
  packet[15] = (remoteUniverse >> 8) & 0xFF;
  packet[16] = 0x02; packet[17] = 0x00;
  memcpy(&packet[18], remoteDmx, 512);

  IPAddress bcast = isApMode ? IPAddress(192, 168, 4, 255) : WiFi.broadcastIP();
  udpOut.beginPacket(bcast, 6454);
  udpOut.write(packet, sizeof(packet));
  udpOut.endPacket();
}

void triggerRemotePulse(uint8_t chIndex) {
  remoteDmx[chIndex] = 255;
  sendArtNetRemote();
  delay(40);
  remoteDmx[chIndex] = 0;
  sendArtNetRemote();
}

bool initSDAndScanShows() {
  SPI.begin(SD_SPI_SCK_PIN, SD_SPI_MISO_PIN, SD_SPI_MOSI_PIN, SD_SPI_CS_PIN);
  if (!SD.begin(SD_SPI_CS_PIN, SPI, 25000000)) {
    showStatusScreen("FEHLER: Keine SD-Karte!", "Bitte FAT32 SD einlegen.", TFT_RED);
    return false;
  }

  File wf = SD.open("/wifi.json");
  if (wf) {
    JsonDocument wdoc;
    if (!deserializeJson(wdoc, wf)) {
      wifiSsid = wdoc["ssid"] | "";
      wifiPass = wdoc["pass"] | "";
      apSsid   = wdoc["ap_ssid"] | "Cardputer-DMX";
      apPass   = wdoc["ap_pass"] | "12345678";
      remoteUniverse = wdoc["remote_universe"] | 3;
    }
    wf.close();
  }

  // Falls keine gültige Router-SSID eingetragen ist, Hotspot vorauswählen
  if (wifiSsid.length() == 0 || wifiSsid == "DEIN_WLAN_NAME") {
    netMenuSelection = 1;
  } else {
    netMenuSelection = 0;
  }

  showFiles.clear();
  File dir = SD.open("/qlc_shows");
  if (!dir || !dir.isDirectory()) {
    showStatusScreen("Ordner /qlc_shows fehlt!", "Bitte Export auf SD kopieren.", TFT_RED);
    return false;
  }

  File entry = dir.openNextFile();
  while (entry) {
    String fname = String(entry.name());
    if (!entry.isDirectory() && fname.endsWith(".json") && !fname.startsWith(".")) {
      int slashPos = fname.lastIndexOf('/');
      if (slashPos >= 0) fname = fname.substring(slashPos + 1);
      showFiles.push_back(fname);
    }
    entry.close();
    entry = dir.openNextFile();
  }
  dir.close();

  if (showFiles.empty()) {
    showStatusScreen("Keine Shows gefunden!", "Keine .json in /qlc_shows.", TFT_RED);
    return false;
  }

  selectedShowIdx = 0;
  return true;
}

void startSelectedNetwork(bool startHotspot) {
  WiFi.disconnect(true);
  delay(100);

  if (!startHotspot) {
    isApMode = false;
    netConnected = false;

    if (wifiSsid.length() == 0 || wifiSsid == "DEIN_WLAN_NAME") {
      showStatusScreen("Keine WLAN-SSID in wifi.json!", "Bitte Hotspot waehlen.", TFT_RED);
      delay(1800);
      appState = STATE_NET_SELECT;
      return;
    }

    showStatusScreen("Verbinde mit WLAN...", "SSID: " + wifiSsid, TFT_YELLOW);
    WiFi.mode(WIFI_STA);
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());

    for (int i = 0; i < 40; i++) { // Max. 10 Sekunden warten
      if (WiFi.status() == WL_CONNECTED) {
        netConnected = true;
        break;
      }
      delay(250);
    }

    if (!netConnected) {
      showStatusScreen("WLAN-Verbindung fehlgeschlagen!", "Pruefe Router oder nutze Hotspot.", TFT_RED);
      delay(2000);
      appState = STATE_NET_SELECT;
      return;
    }
  } else {
    isApMode = true;
    WiFi.mode(WIFI_AP);
    WiFi.softAP(apSsid.c_str(), apPass.c_str());
    netConnected = true;
  }

  artnet.begin();
  artnet.setArtDmxCallback(onDmxFrame);
  udpOut.begin(6455);

  // Zeige die Verbindungsdaten auf dem Display an, damit das Notebook eingerichtet werden kann
  appState = STATE_NET_INFO;
}

bool loadShowFile(const String& filename) {
  File file = SD.open("/qlc_shows/" + filename);
  if (!file) return false;

  JsonDocument doc;
  if (deserializeJson(doc, file)) {
    file.close();
    return false;
  }
  file.close();

  currentProjectName = doc["project"] | filename;
  fixtures.clear();

  for (JsonObject obj : doc["fixtures"].as<JsonArray>()) {
    QlcFixture fx;
    fx.name         = obj["name"] | "Fixture";
    fx.universe     = obj["universe"] | 0;
    fx.startAddr    = obj["startAddr"] | 0;
    fx.channels     = obj["channels"] | 1;
    fx.isMovingHead = obj["isMovingHead"] | false;
    fx.chPan        = obj["chPan"] | -1;
    fx.chPanFine    = obj["chPanFine"] | -1;
    fx.chTilt       = obj["chTilt"] | -1;
    fx.chTiltFine   = obj["chTiltFine"] | -1;
    fx.chDimmer     = obj["chDimmer"] | -1;
    fx.chRed        = obj["chRed"] | -1;
    fx.chGreen      = obj["chGreen"] | -1;
    fx.chBlue       = obj["chBlue"] | -1;
    fx.chWhite      = obj["chWhite"] | -1;
    fx.chStrobe     = obj["chStrobe"] | -1;
    fx.strobeMin    = obj["strobeMin"] | 16;
    fx.chColorWheel = obj["chColorWheel"] | -1;
    fx.chGobo       = obj["chGobo"] | -1;
    fx.inVC         = obj["inVC"] | false;

    for (JsonVariant cn : obj["chNames"].as<JsonArray>()) {
      fx.chNames.push_back(cn.as<String>());
    }
    for (JsonObject cw : obj["colorWheel"].as<JsonArray>()) {
      WheelSegment seg;
      seg.minVal = cw["min"] | 0;
      seg.maxVal = cw["max"] | 255;
      seg.r = cw["rgb"][0] | 255;
      seg.g = cw["rgb"][1] | 255;
      seg.b = cw["rgb"][2] | 255;
      seg.name = cw["name"] | "";
      fx.colorWheel.push_back(seg);
    }
    for (JsonObject gw : obj["goboWheel"].as<JsonArray>()) {
      WheelSegment seg;
      seg.minVal = gw["min"] | 0;
      seg.maxVal = gw["max"] | 255;
      seg.name = gw["name"] | "";
      fx.goboWheel.push_back(seg);
    }
    fixtures.push_back(fx);
  }

  memset(dmxBuffer, 0, sizeof(dmxBuffer));
  selectedFixtureIdx = 0;
  visMode = VIS_OVERVIEW;
  return true;
}

void onDmxFrame(uint16_t universe, uint16_t length, uint8_t sequence, uint8_t* data) {
  if (universe < 4) {
    uint16_t copyLen = min((uint16_t)512, length);
    memcpy(dmxBuffer[universe], data, copyLen);
    lastPacketTime = millis();
  }
}

uint8_t getCh(const QlcFixture& fx, int8_t relCh, uint8_t fallback = 0) {
  if (relCh < 0 || fx.universe >= 4) return fallback;
  uint16_t absCh = fx.startAddr + relCh;
  return (absCh < 512) ? dmxBuffer[fx.universe][absCh] : fallback;
}

uint16_t get16BitVal(const QlcFixture& fx, int8_t coarseCh, int8_t fineCh) {
  uint8_t c = getCh(fx, coarseCh, 127);
  uint8_t f = (fineCh >= 0) ? getCh(fx, fineCh, 0) : 0;
  return ((uint16_t)c << 8) | f;
}

String getActiveGoboName(const QlcFixture& fx) {
  if (fx.chGobo < 0 || fx.goboWheel.empty()) return "";
  uint8_t val = getCh(fx, fx.chGobo, 0);
  for (const auto& seg : fx.goboWheel) {
    if (val >= seg.minVal && val <= seg.maxVal) return seg.name;
  }
  return "";
}

uint16_t getFixtureColor(const QlcFixture& fx) {
  if (blackoutActive) return TFT_BLACK;

  if (fx.chStrobe >= 0) {
    uint8_t stVal = getCh(fx, fx.chStrobe, 0);
    if (stVal >= fx.strobeMin) {
      uint16_t periodMs = map(stVal, fx.strobeMin, 255, 450, 65);
      if ((millis() % periodMs) > (periodMs / 2)) {
        return TFT_BLACK;
      }
    }
  }

  uint8_t dim = (fx.chDimmer >= 0) ? getCh(fx, fx.chDimmer, 255) : 255;
  uint8_t r = 255, g = 255, b = 255, w = 0;

  if (fx.chRed >= 0 || fx.chGreen >= 0 || fx.chBlue >= 0 || fx.chWhite >= 0) {
    r = (fx.chRed >= 0)   ? getCh(fx, fx.chRed, 0)   : 0;
    g = (fx.chGreen >= 0) ? getCh(fx, fx.chGreen, 0) : 0;
    b = (fx.chBlue >= 0)  ? getCh(fx, fx.chBlue, 0)  : 0;
    w = (fx.chWhite >= 0) ? getCh(fx, fx.chWhite, 0) : 0;
  } else if (fx.chColorWheel >= 0 && !fx.colorWheel.empty()) {
    uint8_t cwVal = getCh(fx, fx.chColorWheel, 0);
    for (const auto& seg : fx.colorWheel) {
      if (cwVal >= seg.minVal && cwVal <= seg.maxVal) {
        r = seg.r; g = seg.g; b = seg.b;
        break;
      }
    }
  }

  r = min(255, (int)((r + w) * dim / 255));
  g = min(255, (int)((g + w) * dim / 255));
  b = min(255, (int)((b + w) * dim / 255));
return canvas.color565(r, g, b);
}
// Bildschirm 1: Netzwerk-Modus wählen (WLAN vs. DMX-Hotspot)
void drawNetSelect() {
canvas.fillSprite(TFT_BLACK);
canvas.fillRect(0, 0, 240, 18, TFT_NAVY);
canvas.setTextColor(TFT_WHITE);
canvas.setCursor(6, 5);
canvas.print("NETZWERK-MODUS WAEHLEN");
// Option 0: Konfiguriertes WLAN
int y0 = 25;
if (netMenuSelection == 0) {
canvas.fillRoundRect(4, y0, 232, 42, 4, TFT_DARKCYAN);
canvas.setTextColor(TFT_WHITE);
} else {
canvas.drawRoundRect(4, y0, 232, 42, 4, TFT_DARKGREY);
canvas.setTextColor(TFT_LIGHTGREY);
}
canvas.setCursor(10, y0 + 5);
canvas.print("[1] Mit WLAN verbinden (Client)");
canvas.setCursor(10, y0 + 18);
String dispSsid = (wifiSsid.length() > 0 && wifiSsid != "DEIN_WLAN_NAME") ? wifiSsid : "(nicht konfiguriert)";
canvas.printf("SSID: %s", dispSsid.substring(0, 26).c_str());
canvas.setCursor(10, y0 + 29);
canvas.printf("Pass: %s", (wifiPass.length() > 0) ? wifiPass.substring(0, 26).c_str() : "-");
// Option 1: DMX-Hotspot (AP)
int y1 = 73;
if (netMenuSelection == 1) {
canvas.fillRoundRect(4, y1, 232, 42, 4, TFT_DARKCYAN);
canvas.setTextColor(TFT_WHITE);
} else {
canvas.drawRoundRect(4, y1, 232, 42, 4, TFT_DARKGREY);
canvas.setTextColor(TFT_LIGHTGREY);
}
canvas.setCursor(10, y1 + 5);
canvas.print("[2] DMX-Hotspot starten (AP-Mode)");
canvas.setCursor(10, y1 + 18);
canvas.printf("SSID: %s", apSsid.substring(0, 26).c_str());
canvas.setCursor(10, y1 + 29);
canvas.printf("Pass: %s", apPass.substring(0, 26).c_str());
canvas.setTextColor(TFT_DARKGREY);
canvas.setCursor(6, 123);
canvas.print("[;/.] Wahl  [1/2] Direkt  [ENTER] OK");
canvas.pushSprite(0, 0);
}
// Bildschirm 2: Aktive Netzwerkdaten für Notebook-Einrichtung anzeigen
void drawNetInfo() {
canvas.fillSprite(TFT_BLACK);
canvas.fillRect(0, 0, 240, 18, isApMode ? TFT_DARKGREEN : TFT_NAVY);
canvas.setTextColor(TFT_WHITE);
canvas.setCursor(6, 5);
canvas.print(isApMode ? "DMX-HOTSPOT AKTIV (AP)" : "WLAN VERBUNDEN (CLIENT)");
canvas.setTextColor(TFT_YELLOW);
canvas.setCursor(8, 25);
canvas.print("Notebook jetzt verbinden:");
canvas.setTextColor(TFT_WHITE);
canvas.setCursor(8, 42);
canvas.printf("WLAN (SSID) : %s", isApMode ? apSsid.c_str() : wifiSsid.c_str());
canvas.setCursor(8, 56);
canvas.printf("Passwort    : %s", isApMode ? apPass.c_str() : wifiPass.c_str());
canvas.setTextColor(TFT_CYAN);
canvas.setCursor(8, 72);
canvas.printf("Cardputer IP: %s", isApMode ? WiFi.softAPIP().toString().c_str() : WiFi.localIP().toString().c_str());
canvas.setTextColor(TFT_LIGHTGREY);
canvas.setCursor(8, 88);
canvas.printf("QLC+ ArtNet : Universe 1 (UDP 6454)");
if (isApMode) {
canvas.setCursor(8, 100);
canvas.printf("Clients verb.: %d", WiFi.softAPgetStationNum());
}
canvas.setTextColor(TFT_GREEN);
canvas.setCursor(6, 123);
canvas.print("[ENTER] Weiter zur Show-Auswahl ->");
canvas.pushSprite(0, 0);
}
void drawTopBar(const String& title) {
uint16_t ledCol = TFT_RED;
if (lastPacketTime > 0) {
ledCol = ((millis() - lastPacketTime) < 1000) ? TFT_GREEN : TFT_YELLOW;
}
canvas.fillCircle(7, 8, 4, ledCol);
canvas.setTextSize(1);
canvas.setTextColor(TFT_LIGHTGREY);
canvas.setCursor(15, 4);
canvas.print(title);
int bat = M5.Power.getBatteryLevel();
if (blackoutActive) {
canvas.fillRect(160, 2, 42, 12, TFT_RED);
canvas.setTextColor(TFT_WHITE);
canvas.setCursor(163, 4);
canvas.print("BLKOUT");
} else if (isApMode) {
canvas.setTextColor(TFT_CYAN);
canvas.setCursor(172, 4);
canvas.print("AP");
}
canvas.setTextColor(bat < 20 ? TFT_RED : TFT_GREEN);
canvas.setCursor(208, 4);
canvas.printf("%3d%%", constrain(bat, 0, 100));
}
void drawMenu() {
canvas.fillSprite(TFT_BLACK);
canvas.fillRect(0, 0, 240, 18, TFT_NAVY);
canvas.setTextColor(TFT_WHITE);
canvas.setCursor(6, 5);
canvas.printf("SHOW WAEHLEN (%s)", isApMode ? WiFi.softAPIP().toString().c_str() : WiFi.localIP().toString().c_str());
int maxVisible = 5;
int startIdx = max(0, selectedShowIdx - maxVisible + 1);
for (int i = 0; i < maxVisible && (startIdx + i) < (int)showFiles.size(); i++) {
int idx = startIdx + i;
int y = 24 + i * 19;
bool isSel = (idx == selectedShowIdx);
if (isSel) {
canvas.fillRoundRect(4, y - 2, 232, 17, 3, TFT_DARKCYAN);
canvas.setTextColor(TFT_WHITE);
} else {
canvas.setTextColor(TFT_LIGHTGREY);
}
String label = showFiles[idx];
label.replace(".json", "");
canvas.setCursor(10, y + 2);
canvas.printf("%s %s", isSel ? ">" : " ", label.c_str());
}
canvas.setTextColor(TFT_DARKGREY);
canvas.setCursor(6, 123);
canvas.print("[;/.] Wahl [ENTER] Start [W] WLAN [R] SD");
canvas.pushSprite(0, 0);
}
void drawOverview() {
int count = fixtures.size();
if (count == 0) return;
int cols = min(count, 4);
int cellW = 240 / cols;
int cellH = 115;
for (int i = 0; i < count && i < 8; i++) {
const auto& fx = fixtures[i];
int col = i % cols;
int row = i / cols;
int x0 = col * cellW;
int y0 = 18 + row * (cellH / ((count > 4) ? 2 : 1));
int h  = (count > 4) ? (cellH / 2) : cellH;
int cx = x0 + cellW / 2;
int cy = y0 + h / 2 + 4;
int rad = min(cellW, h) / 2 - 10;
uint16_t beamCol = getFixtureColor(fx);
canvas.drawRect(x0 + 1, y0, cellW - 2, h - 2, fx.inVC ? TFT_DARKCYAN : TFT_DARKGREY);
canvas.setTextColor(TFT_WHITE);
canvas.setCursor(x0 + 4, y0 + 3);
canvas.print(fx.name);
if (fx.isMovingHead) {
uint16_t pan16  = get16BitVal(fx, fx.chPan, fx.chPanFine);
uint16_t tilt16 = get16BitVal(fx, fx.chTilt, fx.chTiltFine);
canvas.drawCircle(cx, cy, rad, TFT_DARKGREY);
float angle = map(pan16, 0, 65535, -270, 270) * DEG_TO_RAD;
float tiltDist = map(tilt16, 0, 65535, -rad, rad);
int tx = cx + sin(angle) * abs(tiltDist);
int ty = cy - cos(angle) * tiltDist;
canvas.drawLine(cx, cy, tx, ty, beamCol);
canvas.fillCircle(tx, ty, 6, beamCol);
canvas.drawCircle(tx, ty, 6, TFT_WHITE);
} else {
canvas.fillCircle(cx, cy, rad - 2, beamCol);
canvas.drawCircle(cx, cy, rad - 2, TFT_WHITE);
}
}
}
void drawDetail(int idx) {
const auto& fx = fixtures[idx];
uint16_t beamCol = getFixtureColor(fx);
uint16_t pan16   = get16BitVal(fx, fx.chPan, fx.chPanFine);
uint16_t tilt16  = get16BitVal(fx, fx.chTilt, fx.chTiltFine);
String goboName  = getActiveGoboName(fx);
if (fx.isMovingHead) {
int cx1 = 62, cy1 = 72, r1 = 44;
canvas.drawCircle(cx1, cy1, r1, TFT_DARKGREY);
float panRad = map(pan16, 0, 65535, -270, 270) * DEG_TO_RAD;
int px = cx1 + sin(panRad) * r1;
int py = cy1 - cos(panRad) * r1;
canvas.fillTriangle(cx1, cy1, px - 7, py, px + 7, py, beamCol);
canvas.drawLine(cx1, cy1, px, py, TFT_WHITE);
canvas.setCursor(28, 122);
canvas.printf("PAN:%3d", pan16 >> 8);
int cx2 = 178, cy2 = 96, r2 = 50;
canvas.drawArc(cx2, cy2, r2, r2 + 1, 180, 360, TFT_DARKGREY);
float tiltRad = map(tilt16, 0, 65535, -135, 135) * DEG_TO_RAD;
int tx = cx2 + sin(tiltRad) * r2;
int ty = cy2 - cos(tiltRad) * r2;
canvas.fillTriangle(cx2, cy2, tx - 8, ty, tx + 8, ty, beamCol);
canvas.drawLine(cx2, cy2, tx, ty, TFT_WHITE);
canvas.setCursor(145, 122);
canvas.printf("TILT:%3d", tilt16 >> 8);
if (goboName.length() > 0) {
canvas.setTextColor(TFT_YELLOW);
canvas.setCursor(92, 122);
canvas.print(goboName);
}
} else {
canvas.fillCircle(120, 72, 42, beamCol);
canvas.drawCircle(120, 72, 42, TFT_WHITE);
canvas.setCursor(85, 122);
canvas.printf("CH:%d..%d", fx.startAddr + 1, fx.startAddr + fx.channels);
}
}
void drawDmxBars(int idx) {
const auto& fx = fixtures[idx];
int maxCh = min((int)fx.channels, 16);
int barW = 230 / max(1, maxCh);
for (int c = 0; c < maxCh; c++) {
uint8_t val = getCh(fx, c, 0);
int barH = map(val, 0, 255, 0, 82);
int x = 5 + c * barW;
int y = 112 - barH;
canvas.drawRect(x, 30, barW - 2, 82, TFT_DARKGREY);
canvas.fillRect(x + 1, y, barW - 4, barH, TFT_CYAN);
canvas.setTextColor(TFT_WHITE);
canvas.setCursor(x + 1, 20);
canvas.printf("%d", c + 1);
canvas.setCursor(x + 1, 116);
canvas.printf("%02X", val);
}
}
void drawUniverseMap() {
canvas.setTextColor(TFT_WHITE);
canvas.setCursor(6, 20);
canvas.printf("UNIVERSUM %d (512 CH) - [1-4] Wechseln", activeMapUniverse + 1);
for (int ch = 0; ch < 512; ch++) {
uint8_t val = dmxBuffer[activeMapUniverse][ch];
int col = ch % 32;
int row = ch / 32;
int x = 8 + col * 7;
int y = 33 + row * 6;
uint16_t c = (val == 0) ? TFT_DARKGREY : canvas.color565(val, val / 2, 255 - val / 2);
canvas.fillRect(x, y, 5, 4, c);
}
}
void setup() {
auto cfg = M5.config();
M5Cardputer.begin(cfg, true);
M5Cardputer.Display.setRotation(1);
M5Cardputer.Display.setBrightness(displayBrightness);
canvas.createSprite(240, 135);
while (!initSDAndScanShows()) {
delay(2000);
}
appState = STATE_NET_SELECT;
}
void loop() {
M5Cardputer.update();
if (netConnected) {
artnet.read();
}
bool keyPressed = (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed());
if (keyPressed) {
if (M5Cardputer.Keyboard.isKeyPressed('=')) {
displayBrightness = min(255, displayBrightness + 25);
M5Cardputer.Display.setBrightness(displayBrightness);
} else if (M5Cardputer.Keyboard.isKeyPressed('-')) {
displayBrightness = max(20, displayBrightness - 25);
M5Cardputer.Display.setBrightness(displayBrightness);
}
}
if (appState == STATE_NET_SELECT) {
if (keyPressed) {
if (M5Cardputer.Keyboard.isKeyPressed(';') || M5Cardputer.Keyboard.isKeyPressed('.')) {
netMenuSelection = 1 - netMenuSelection;
} else if (M5Cardputer.Keyboard.isKeyPressed('1')) {
netMenuSelection = 0;
startSelectedNetwork(false);
} else if (M5Cardputer.Keyboard.isKeyPressed('2')) {
netMenuSelection = 1;
startSelectedNetwork(true);
} else if (M5Cardputer.Keyboard.isKeyPressed(KEY_ENTER)) {
startSelectedNetwork(netMenuSelection == 1);
}
}
if (appState == STATE_NET_SELECT) drawNetSelect();
}
else if (appState == STATE_NET_INFO) {
if (keyPressed) {
if (M5Cardputer.Keyboard.isKeyPressed(KEY_ENTER) || M5Cardputer.Keyboard.isKeyPressed(' ')) {
appState = STATE_MENU;
} else if (M5Cardputer.Keyboard.isKeyPressed('w')) {
appState = STATE_NET_SELECT;
}
}
drawNetInfo();
}
else if (appState == STATE_MENU) {
if (keyPressed) {
if (M5Cardputer.Keyboard.isKeyPressed(';')) {
selectedShowIdx = (selectedShowIdx - 1 + showFiles.size()) % showFiles.size();
} else if (M5Cardputer.Keyboard.isKeyPressed('.')) {
selectedShowIdx = (selectedShowIdx + 1) % showFiles.size();
} else if (M5Cardputer.Keyboard.isKeyPressed(KEY_ENTER)) {
if (loadShowFile(showFiles[selectedShowIdx])) appState = STATE_VISUALIZER;
} else if (M5Cardputer.Keyboard.isKeyPressed('w')) {
appState = STATE_NET_SELECT;
} else if (M5Cardputer.Keyboard.isKeyPressed('r')) {
initSDAndScanShows();
}
}
drawMenu();
}
else if (appState == STATE_VISUALIZER) {
if (keyPressed) {
if (M5Cardputer.Keyboard.isKeyPressed(',')) {
if (visMode == VIS_OVERVIEW) {
visMode = VIS_DETAIL;
selectedFixtureIdx = (int)fixtures.size() - 1;
} else {
selectedFixtureIdx--;
if (selectedFixtureIdx < 0) visMode = VIS_OVERVIEW;
}
} else if (M5Cardputer.Keyboard.isKeyPressed('/')) {
if (visMode == VIS_OVERVIEW) {
visMode = VIS_DETAIL;
selectedFixtureIdx = 0;
} else {
selectedFixtureIdx++;
if (selectedFixtureIdx >= (int)fixtures.size()) visMode = VIS_OVERVIEW;
}
}
else if (M5Cardputer.Keyboard.isKeyPressed('d')) {
visMode = (visMode == VIS_DMX_BARS) ? VIS_DETAIL : VIS_DMX_BARS;
} else if (M5Cardputer.Keyboard.isKeyPressed('u')) {
visMode = (visMode == VIS_UNIVERSE_MAP) ? VIS_OVERVIEW : VIS_UNIVERSE_MAP;
} else if (M5Cardputer.Keyboard.isKeyPressed('m')) {
appState = STATE_MENU;
return;
}
else if (visMode == VIS_UNIVERSE_MAP) {
if (M5Cardputer.Keyboard.isKeyPressed('1')) activeMapUniverse = 0;
if (M5Cardputer.Keyboard.isKeyPressed('2')) activeMapUniverse = 1;
if (M5Cardputer.Keyboard.isKeyPressed('3')) activeMapUniverse = 2;
if (M5Cardputer.Keyboard.isKeyPressed('4')) activeMapUniverse = 3;
}
if (M5Cardputer.Keyboard.isKeyPressed('b') || M5Cardputer.Keyboard.isKeyPressed(' ')) {
blackoutActive = !blackoutActive;
remoteDmx[0] = blackoutActive ? 255 : 0;
sendArtNetRemote();
} else if (M5Cardputer.Keyboard.isKeyPressed('n')) {
triggerRemotePulse(1);
} else if (M5Cardputer.Keyboard.isKeyPressed('p')) {
triggerRemotePulse(2);
} else if (M5Cardputer.Keyboard.isKeyPressed('f')) {
smokeActive = !smokeActive;
remoteDmx[3] = smokeActive ? 255 : 0;
sendArtNetRemote();
}
}
canvas.fillSprite(TFT_BLACK);
if (visMode == VIS_OVERVIEW) {
drawTopBar(currentProjectName.substring(0, 14));
drawOverview();
} else if (visMode == VIS_DETAIL && !fixtures.empty()) {
String hdr = String(selectedFixtureIdx + 1) + "/" + String(fixtures.size()) + " " + fixtures[selectedFixtureIdx].name;
drawTopBar(hdr.substring(0, 16));
drawDetail(selectedFixtureIdx);
} else if (visMode == VIS_DMX_BARS && !fixtures.empty()) {
drawTopBar("DMX: " + fixtures[selectedFixtureIdx].name.substring(0, 11));
drawDmxBars(selectedFixtureIdx);
} else if (visMode == VIS_UNIVERSE_MAP) {
drawTopBar("DMX SNIFFER");
drawUniverseMap();
}
canvas.pushSprite(0, 0);
}
delay(20);
}