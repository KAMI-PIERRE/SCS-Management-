/*
 * =========================================================================
 * SMART CLASSROOM SYSTEM — ESP32 CLIENT FIRMWARE
 * WiFi Manager (Captive Portal) — no hardcoded credentials
 *
 * HOW WiFi CONFIGURATION WORKS:
 * ─────────────────────────────
 * First boot (or after reset):
 *   1. ESP32 starts an Access Point:  "SmartClass-Setup"  pass: "setup1234"
 *   2. Connect your phone/laptop to that network
 *   3. A browser page opens automatically (captive portal) OR open 192.168.4.1
 *   4. Pick your Wi-Fi network, enter password, click Save
 *   5. ESP32 saves credentials to flash, reboots, connects automatically
 *
 * To reconfigure Wi-Fi later:
 *   Hold the RESET button (GPIO 0 / BOOT button) for 5 seconds on boot
 *   → credentials are erased → AP mode starts again
 *
 * WIRING  (unchanged)
 * ─────────────────────────────────────────────────
 *  Relay  (Active-LOW lamp)   VCC→VIN  GND→GND  IN→D15
 *  Servo  (door lock)         VCC→VIN  GND→GND  SIG→D13
 *  IR1    (outer / entry)     VCC→3.3  GND→GND  OUT→D32
 *  IR2    (inner / exit)      VCC→3.3  GND→GND  OUT→D33
 *  LCD 16×2 I2C               VCC→VIN  GND→GND  SDA→D21  SCL→D22
 *  MFRC522 RFID               3.3V     GND→GND  RST→D4   SS→D5
 *                             MISO→D19 MOSI→D23 SCK→D18
 *  Green LED  (+)→D25  (−)→GND  via 220 Ω
 *  Red   LED  (+)→D26  (−)→GND  via 220 Ω
 *  Buzzer     (+)→D27  (−)→GND
 *  Fingerprint TX→D16(RX2)  RX→D17(TX2)  VCC→3.3V  GND→GND
 * =========================================================================
 *
 * Required libraries (Arduino IDE → Library Manager):
 *   LiquidCrystal I2C          by Frank de Brabander
 *   MFRC522                    by GithubCommunity
 *   Adafruit Fingerprint Sensor by Adafruit
 *   ArduinoJson                by Benoit Blanchon  (v6.x)
 *   (WiFi, HTTPClient, WebServer, DNSServer, Preferences — ESP32 core)
 * =========================================================================
 */

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <SPI.h>
#include <MFRC522.h>
#include <Adafruit_Fingerprint.h>
#include <Preferences.h>

// ════════════════════════════════════════════════════════════════════════════
// ONLY THIS LINE NEEDS CHANGING — your deployed Render URL
// ════════════════════════════════════════════════════════════════════════════
const char* SERVER_BASE = "https://smart-classroom-3ugh.onrender.com";
// For local testing use:  "http://192.168.x.x:3000"
// ════════════════════════════════════════════════════════════════════════════

// ── AP / captive-portal settings ─────────────────────────────────────────────
const char* AP_SSID = "SmartClass-Setup";
const char* AP_PASS = "setup1234";          // min 8 chars; set "" for open AP
const byte  DNS_PORT = 53;

// ── Pin definitions ───────────────────────────────────────────────────────────
#define RELAY_PIN   15
#define SERVO_PIN   13
#define IR1_PIN     32
#define IR2_PIN     33
#define GREEN_LED   25
#define RED_LED     26
#define BUZZER_PIN  27
#define SS_PIN       5
#define RST_PIN      4
#define RESET_PIN    0   // BOOT button — hold on power-up to clear Wi-Fi creds

// ── Hardware objects ──────────────────────────────────────────────────────────
LiquidCrystal_I2C lcd(0x27, 16, 2);
MFRC522           rfid(SS_PIN, RST_PIN);
Adafruit_Fingerprint finger = Adafruit_Fingerprint(&Serial2);
Preferences       prefs;
WebServer         portalServer(80);
DNSServer         dnsServer;

// ── Runtime state ─────────────────────────────────────────────────────────────
int  roomOccupancy = 0;
bool lampOn        = false;
bool doorOpen      = false;
bool fpSensorReady = false;

unsigned long doorOpenedAt = 0;
const unsigned long DOOR_CLOSE_MS  = 4000;
const unsigned long ENROLL_POLL_MS = 2000;
const unsigned long STATE_PUSH_MS  = 10000;

bool          beeping   = false;
unsigned long beepEndMs = 0;

int  irSeq  = 0;
unsigned long irSeqAt = 0;
bool ir1Prev = HIGH, ir2Prev = HIGH;

unsigned long lastEnrollPoll = 0, lastStatePush = 0;

String enrollJobId = "", enrollJobName = "", enrollJobMethod = "";
bool   enrollActive = false;

// ════════════════════════════════════════════════════════════════════════════
// CAPTIVE PORTAL HTML
// ════════════════════════════════════════════════════════════════════════════

const char PORTAL_HTML[] PROGMEM = R"rawhtml(
<!DOCTYPE html><html><head>
<meta charset='UTF-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Smart Classroom WiFi Setup</title>
<style>
  body{font-family:sans-serif;background:#0b1120;color:#f8fafc;display:flex;
       align-items:center;justify-content:center;min-height:100vh;margin:0}
  .box{background:#1e293b;padding:32px;border-radius:16px;width:320px;
       box-shadow:0 8px 32px rgba(0,0,0,.5)}
  h2{margin:0 0 8px;color:#38bdf8;font-size:1.3em}
  p{color:#94a3b8;font-size:.9em;margin:0 0 20px}
  label{display:block;color:#94a3b8;font-size:.8em;margin-bottom:4px;text-transform:uppercase}
  input,select{width:100%;padding:10px;border-radius:8px;border:1px solid #334155;
    background:#0b1120;color:#f8fafc;font-size:.95em;box-sizing:border-box;margin-bottom:14px}
  button{width:100%;padding:12px;border:none;border-radius:8px;background:#0284c7;
    color:#fff;font-weight:700;font-size:1em;cursor:pointer}
  button:hover{background:#0369a1}
  .ok{color:#22c55e;font-weight:600;text-align:center;margin-top:12px;display:none}
</style></head><body>
<div class='box'>
  <h2>&#128275; Smart Classroom</h2>
  <p>Connect to your Wi-Fi network</p>
  <form method='POST' action='/save'>
    <label>Network (SSID)</label>
    <input name='ssid' id='ssid' placeholder='Wi-Fi network name' required>
    <label>Password</label>
    <input name='pass' type='password' placeholder='Wi-Fi password'>
    <button type='submit'>Save &amp; Connect</button>
  </form>
  <div class='ok' id='ok'>Saved! Device is restarting...</div>
</div>
</body></html>
)rawhtml";

const char SAVED_HTML[] PROGMEM = R"rawhtml(
<!DOCTYPE html><html><head>
<meta charset='UTF-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Saved</title>
<style>body{font-family:sans-serif;background:#0b1120;color:#f8fafc;display:flex;
  align-items:center;justify-content:center;min-height:100vh;margin:0}
.box{background:#1e293b;padding:32px;border-radius:16px;width:300px;text-align:center}
h2{color:#22c55e}p{color:#94a3b8}</style></head><body>
<div class='box'>
  <h2>&#10003; Credentials Saved!</h2>
  <p>The device will now restart and connect to your network.<br><br>
  You can close this page.</p>
</div></body></html>
)rawhtml";

// ════════════════════════════════════════════════════════════════════════════
// Wi-Fi CREDENTIAL MANAGEMENT  (stored in NVS flash via Preferences)
// ════════════════════════════════════════════════════════════════════════════

void saveWifiCreds(const String& ssid, const String& pass) {
  prefs.begin("wifi", false);
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  prefs.end();
}

bool loadWifiCreds(String& ssid, String& pass) {
  prefs.begin("wifi", true);
  ssid = prefs.getString("ssid", "");
  pass = prefs.getString("pass", "");
  prefs.end();
  return ssid.length() > 0;
}

void clearWifiCreds() {
  prefs.begin("wifi", false);
  prefs.clear();
  prefs.end();
}

// ════════════════════════════════════════════════════════════════════════════
// CAPTIVE PORTAL  — runs until credentials are saved, then reboots
// ════════════════════════════════════════════════════════════════════════════

void startCaptivePortal() {
  lcdLine(0, "WiFi Setup AP");
  lcdLine(1, AP_SSID);
  Serial.println("\n=== CAPTIVE PORTAL MODE ===");
  Serial.println("Connect to AP: " + String(AP_SSID));
  Serial.println("Then open:     http://192.168.4.1");

  // Start AP
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  delay(300);

  // DNS: redirect every domain to 192.168.4.1
  dnsServer.start(DNS_PORT, "*", WiFi.softAPIP());

  // Web server routes
  portalServer.on("/", HTTP_GET, []() {
    portalServer.send_P(200, "text/html", PORTAL_HTML);
  });

  // Captive portal detection endpoints (iOS, Android, Windows all use different ones)
  auto sendPortal = []() { portalServer.send_P(200, "text/html", PORTAL_HTML); };
  portalServer.on("/generate_204",          HTTP_GET, sendPortal); // Android
  portalServer.on("/fwlink",                HTTP_GET, sendPortal); // Windows
  portalServer.on("/hotspot-detect.html",   HTTP_GET, sendPortal); // iOS
  portalServer.on("/connecttest.txt",       HTTP_GET, sendPortal); // Windows
  portalServer.on("/ncsi.txt",              HTTP_GET, sendPortal); // Windows
  portalServer.onNotFound(sendPortal);

  portalServer.on("/save", HTTP_POST, []() {
    String ssid = portalServer.arg("ssid");
    String pass = portalServer.arg("pass");
    ssid.trim();

    if (ssid.length() == 0) {
      portalServer.send(400, "text/html", "<h2>SSID cannot be empty</h2>");
      return;
    }

    portalServer.send_P(200, "text/html", SAVED_HTML);
    saveWifiCreds(ssid, pass);

    Serial.println("Credentials saved — SSID: " + ssid);
    lcdLine(0, "Creds Saved!");
    lcdLine(1, "Restarting...  ");
    delay(2000);
    ESP.restart();
  });

  portalServer.begin();
  Serial.println("Portal server started at " + WiFi.softAPIP().toString());

  // Show AP IP on LCD
  lcdLine(0, "Connect to:");
  lcdLine(1, String(AP_SSID));
  delay(2000);
  lcdLine(0, "Open browser:  ");
  lcdLine(1, WiFi.softAPIP().toString());

  // Block here — keep portal alive until user saves credentials
  while (true) {
    dnsServer.processNextRequest();
    portalServer.handleClient();
    updateBuzzer();
    delay(10);
  }
}

// ════════════════════════════════════════════════════════════════════════════
// HARDWARE HELPERS
// ════════════════════════════════════════════════════════════════════════════

void setRelay(bool on) {
  lampOn = on;
  digitalWrite(RELAY_PIN, on ? LOW : HIGH); // Active-LOW
}

void setServo(bool open) {
  doorOpen = open;
  if (open) {
    doorOpenedAt = millis();
    ledcWrite(SERVO_PIN, (int)((1450.0 / 20000.0) * 65535)); // ~90°
  } else {
    ledcWrite(SERVO_PIN, (int)((500.0  / 20000.0) * 65535)); // 0°
  }
}

void startBeep(unsigned int ms) {
  digitalWrite(BUZZER_PIN, HIGH);
  beeping   = true;
  beepEndMs = millis() + ms;
}

void updateBuzzer() {
  if (beeping && (long)(millis() - beepEndMs) >= 0) {
    digitalWrite(BUZZER_PIN, LOW);
    beeping = false;
  }
}

void lcdLine(int row, String text) {
  lcd.setCursor(0, row);
  String p = text;
  while (p.length() < 16) p += ' ';
  lcd.print(p.substring(0, 16));
}

void showIdle() {
  lcdLine(0, "In Room: " + String(roomOccupancy));
  lcdLine(1, "Lamp:" + String(lampOn?"ON ":"OFF") + " Door:" + String(doorOpen?"OPN":"CLS"));
}

void grantFeedback(String name) {
  digitalWrite(RED_LED, LOW); digitalWrite(GREEN_LED, HIGH);
  setServo(true); startBeep(150);
  lcdLine(0, "Welcome!");
  lcdLine(1, name.substring(0, 16));
}

void denyFeedback(String reason) {
  lcdLine(0, "Access Denied!");
  lcdLine(1, reason.substring(0, 16));
  for (int i = 0; i < 3; i++) {
    digitalWrite(RED_LED, LOW);  digitalWrite(BUZZER_PIN, HIGH); delay(80);
    digitalWrite(BUZZER_PIN, LOW); digitalWrite(RED_LED, HIGH);  delay(80);
  }
  showIdle();
}

// ════════════════════════════════════════════════════════════════════════════
// HTTP HELPERS
// ════════════════════════════════════════════════════════════════════════════

int httpPost(const String& path, const String& body, String& resp) {
  if (WiFi.status() != WL_CONNECTED) return -1;
  HTTPClient http;
  http.begin(String(SERVER_BASE) + path);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(body);
  if (code > 0) resp = http.getString();
  http.end();
  return code;
}

int httpGet(const String& path, String& resp) {
  if (WiFi.status() != WL_CONNECTED) return -1;
  HTTPClient http;
  http.begin(String(SERVER_BASE) + path);
  int code = http.GET();
  if (code > 0) resp = http.getString();
  http.end();
  return code;
}

// ════════════════════════════════════════════════════════════════════════════
// ACCESS CONTROL
// ════════════════════════════════════════════════════════════════════════════

void reportRfidAccess(const String& uid) {
  StaticJsonDocument<128> doc;
  doc["rfidUid"] = uid;
  String body, resp;
  serializeJson(doc, body);
  if (httpPost("/api/access", body, resp) != 200) { denyFeedback("Server Error"); return; }
  StaticJsonDocument<256> res;
  if (deserializeJson(res, resp) != DeserializationError::Ok) { denyFeedback("Parse Error"); return; }
  if (res["authorized"].as<bool>()) grantFeedback(res["student"]["name"] | "Student");
  else denyFeedback("Unknown RFID");
}

void reportFingerprintAccess(int fpId) {
  StaticJsonDocument<128> doc;
  doc["fingerprintId"] = String(fpId);
  doc["authorized"]    = true;
  String body, resp;
  serializeJson(doc, body);
  if (httpPost("/api/access", body, resp) != 200) { denyFeedback("Server Error"); return; }
  StaticJsonDocument<256> res;
  if (deserializeJson(res, resp) != DeserializationError::Ok) { denyFeedback("Parse Error"); return; }
  if (res["authorized"].as<bool>()) {
    grantFeedback(res["student"]["name"] | "Student");
  } else {
    lcdLine(0, "FP #" + String(fpId) + " OK");
    lcdLine(1, "Not Registered  ");
    setServo(true); digitalWrite(RED_LED, LOW); digitalWrite(GREEN_LED, HIGH); startBeep(150);
  }
}

void reportOccupancy(const String& action) {
  String resp;
  if (httpPost("/api/occupancy/" + action, "{}", resp) != 200) return;
  StaticJsonDocument<256> res;
  if (deserializeJson(res, resp) != DeserializationError::Ok) return;
  roomOccupancy = res["state"]["occupancy"] | roomOccupancy;
  setRelay(String(res["state"]["lights"] | "Off") == "On");
  showIdle();
}

void pushState() {
  StaticJsonDocument<128> doc;
  doc["occupancy"] = roomOccupancy;
  doc["door"]      = doorOpen ? "OPEN" : "CLOSED";
  doc["lamp"]      = lampOn   ? "ON"   : "OFF";
  String body, resp;
  serializeJson(doc, body);
  httpPost("/api/device/state", body, resp);
}

// ════════════════════════════════════════════════════════════════════════════
// FINGERPRINT ENROLLMENT
// ════════════════════════════════════════════════════════════════════════════

int getFingerprintID() {
  if (!fpSensorReady)                              return -1;
  if (finger.getImage()       != FINGERPRINT_OK)  return -1;
  if (finger.image2Tz()       != FINGERPRINT_OK)  return -1;
  if (finger.fingerFastSearch() == FINGERPRINT_OK) return finger.fingerID;
  if (finger.fingerFastSearch() == FINGERPRINT_NOTFOUND) return -2;
  return -1;
}

void sendEnrollStatus(const String& msg) {
  StaticJsonDocument<128> doc;
  doc["message"] = msg;
  String body, resp;
  serializeJson(doc, body);
  httpPost("/api/device/enrollment/" + enrollJobId + "/status", body, resp);
}

bool enrollFingerprintSlot(int id) {
  lcdLine(0, "Enroll FP #" + String(id));
  lcdLine(1, "Place finger... ");
  sendEnrollStatus("Place your finger for the first scan.");
  unsigned long t = millis();
  while (finger.getImage() != FINGERPRINT_OK) {
    updateBuzzer();
    if (millis()-t > 10000) { sendEnrollStatus("Timed out on first scan."); return false; }
    delay(50);
  }
  if (finger.image2Tz(1) != FINGERPRINT_OK) { sendEnrollStatus("First scan failed."); return false; }
  lcdLine(1, "Remove finger...");
  sendEnrollStatus("First scan OK. Remove your finger.");
  delay(1500);
  while (finger.getImage() != FINGERPRINT_NOFINGER) delay(50);
  lcdLine(1, "Place again...  ");
  sendEnrollStatus("Place the same finger again.");
  t = millis();
  while (finger.getImage() != FINGERPRINT_OK) {
    updateBuzzer();
    if (millis()-t > 10000) { sendEnrollStatus("Timed out on second scan."); return false; }
    delay(50);
  }
  if (finger.image2Tz(2)   != FINGERPRINT_OK) { sendEnrollStatus("Second scan failed."); return false; }
  if (finger.createModel()  != FINGERPRINT_OK) { sendEnrollStatus("Fingerprints did not match."); return false; }
  if (finger.storeModel(id) != FINGERPRINT_OK) { sendEnrollStatus("Could not store template."); return false; }
  lcdLine(0, "Enrolled OK!    ");
  lcdLine(1, "Slot #" + String(id));
  startBeep(200); delay(800);
  return true;
}

void pollEnrollmentJob() {
  if (enrollActive) return;
  String resp;
  if (httpGet("/api/device/enrollment/next", resp) != 200) return;
  StaticJsonDocument<256> res;
  if (deserializeJson(res, resp) != DeserializationError::Ok) return;
  if (res["job"].isNull()) return;

  enrollJobId     = res["job"]["id"].as<String>();
  enrollJobName   = res["job"]["name"].as<String>();
  enrollJobMethod = res["job"]["method"].as<String>();
  enrollActive    = true;
  lcdLine(0, "Enrolling:"); lcdLine(1, enrollJobName.substring(0,16));

  StaticJsonDocument<128> result;

  if (enrollJobMethod == "fingerprint") {
    int slot = -1;
    for (int i = 1; i <= 127; i++) { if (finger.loadModel(i) != FINGERPRINT_OK) { slot=i; break; } }
    if (slot == -1) {
      result["success"] = false; result["message"] = "Sensor memory full.";
    } else if (enrollFingerprintSlot(slot)) {
      result["success"] = true; result["fingerprintId"] = slot;
    } else {
      result["success"] = false; result["message"] = "Enrollment failed.";
    }

  } else if (enrollJobMethod == "rfid") {
    lcdLine(0, "Tap RFID card   "); lcdLine(1, enrollJobName.substring(0,16));
    sendEnrollStatus("Waiting for RFID card tap...");
    String uid = "";
    unsigned long t = millis();
    while (millis()-t < 15000) {
      updateBuzzer();
      if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
        for (byte i=0; i<rfid.uid.size; i++) {
          if (rfid.uid.uidByte[i] < 0x10) uid += "0";
          uid += String(rfid.uid.uidByte[i], HEX);
        }
        uid.toUpperCase(); rfid.PICC_HaltA(); rfid.PCD_StopCrypto1(); break;
      }
      delay(100);
    }
    if (uid.length()>0) { result["success"]=true; result["rfidUid"]=uid; }
    else                { result["success"]=false; result["message"]="No card detected."; }
  }

  String body, r;
  serializeJson(result, body);
  httpPost("/api/device/enrollment/" + enrollJobId + "/complete", body, r);

  if (result["success"].as<bool>()) {
    startBeep(200); lcdLine(0,"Enrolled OK!"); lcdLine(1,enrollJobName.substring(0,16)); delay(1000);
  }
  enrollJobId=""; enrollJobName=""; enrollJobMethod=""; enrollActive=false;
  showIdle();
}

// ════════════════════════════════════════════════════════════════════════════
// SETUP
// ════════════════════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);

  // ── Pins ─────────────────────────────────────────────────────────────────
  pinMode(RELAY_PIN,  OUTPUT); digitalWrite(RELAY_PIN,  HIGH);
  pinMode(GREEN_LED,  OUTPUT); digitalWrite(GREEN_LED,  LOW);
  pinMode(RED_LED,    OUTPUT); digitalWrite(RED_LED,    HIGH);
  pinMode(BUZZER_PIN, OUTPUT); digitalWrite(BUZZER_PIN, LOW);
  pinMode(IR1_PIN,    INPUT);
  pinMode(IR2_PIN,    INPUT);
  pinMode(RESET_PIN,  INPUT_PULLUP);

  // ── Servo ─────────────────────────────────────────────────────────────────
  ledcAttach(SERVO_PIN, 50, 16);
  setServo(false);

  // ── LCD ───────────────────────────────────────────────────────────────────
  lcd.init(); lcd.backlight();
  lcdLine(0, "Smart Classroom");
  lcdLine(1, "Booting...      ");

  // ── SPI + RFID ────────────────────────────────────────────────────────────
  SPI.begin();
  rfid.PCD_Init();

  // ── Fingerprint ───────────────────────────────────────────────────────────
  Serial2.begin(57600, SERIAL_8N1, 16, 17);
  finger.begin(57600);
  fpSensorReady = finger.verifyPassword();
  if (!fpSensorReady) Serial.println("Fingerprint sensor not found.");

  // ── Check for factory reset (hold BOOT button for 5 s on power-up) ───────
  if (digitalRead(RESET_PIN) == LOW) {
    lcdLine(0, "Hold to reset...");
    lcdLine(1, "5 seconds...    ");
    delay(5000);
    if (digitalRead(RESET_PIN) == LOW) {
      clearWifiCreds();
      lcdLine(0, "WiFi Creds      ");
      lcdLine(1, "CLEARED!        ");
      startBeep(500);
      delay(2000);
    }
  }

  // ── Load stored Wi-Fi credentials ─────────────────────────────────────────
  String ssid, pass;
  bool haveCreds = loadWifiCreds(ssid, pass);

  if (!haveCreds) {
    // No credentials stored → start captive portal (blocks until saved)
    startCaptivePortal();
    return; // never reached — ESP.restart() is called inside portal
  }

  // ── Connect to saved network ──────────────────────────────────────────────
  lcdLine(0, "Connecting WiFi ");
  lcdLine(1, ssid.substring(0, 16));
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());

  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 20000) {
    updateBuzzer(); delay(500); Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected: " + WiFi.localIP().toString());
    lcdLine(0, "WiFi OK!        ");
    lcdLine(1, WiFi.localIP().toString());
    startBeep(120); delay(1500);
  } else {
    // Connection failed → clear creds and start portal so user can re-enter
    Serial.println("\nWiFi FAILED — clearing creds and starting portal.");
    lcdLine(0, "WiFi Failed!    ");
    lcdLine(1, "Starting setup..");
    delay(2000);
    clearWifiCreds();
    startCaptivePortal(); // blocks until new credentials saved
  }

  showIdle();
}

// ════════════════════════════════════════════════════════════════════════════
// LOOP
// ════════════════════════════════════════════════════════════════════════════
void loop() {
  updateBuzzer();

  // 1. Auto-close door after 4 s
  if (doorOpen && millis() - doorOpenedAt >= DOOR_CLOSE_MS) {
    setServo(false);
    digitalWrite(GREEN_LED, LOW); digitalWrite(RED_LED, HIGH);
    showIdle();
  }

  // 2. Bidirectional IR counter
  bool ir1Now = digitalRead(IR1_PIN);
  bool ir2Now = digitalRead(IR2_PIN);

  if (ir1Prev == HIGH && ir1Now == LOW) {
    if      (irSeq == 0) { irSeq=1; irSeqAt=millis(); }
    else if (irSeq == 2) { irSeq=0; reportOccupancy("exit"); }
  }
  if (ir2Prev == HIGH && ir2Now == LOW) {
    if      (irSeq == 0) { irSeq=2; irSeqAt=millis(); }
    else if (irSeq == 1) { irSeq=0; reportOccupancy("entry"); }
  }
  if (irSeq != 0 && millis() - irSeqAt > 3000) irSeq = 0;
  ir1Prev = ir1Now; ir2Prev = ir2Now;

  // 3. RFID scan
  if (!enrollActive && rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
    String uid = "";
    for (byte i=0; i<rfid.uid.size; i++) {
      if (rfid.uid.uidByte[i] < 0x10) uid += "0";
      uid += String(rfid.uid.uidByte[i], HEX);
    }
    uid.toUpperCase();
    rfid.PICC_HaltA(); rfid.PCD_StopCrypto1();
    Serial.println("RFID: " + uid);
    reportRfidAccess(uid);
  }

  // 4. Fingerprint scan
  if (!enrollActive && fpSensorReady) {
    int fpId = getFingerprintID();
    if (fpId > 0) { Serial.println("FP: " + String(fpId)); reportFingerprintAccess(fpId); }
  }

  // 5. Enrollment job poll
  if (millis() - lastEnrollPoll >= ENROLL_POLL_MS) {
    lastEnrollPoll = millis();
    pollEnrollmentJob();
  }

  // 6. Periodic state push
  if (millis() - lastStatePush >= STATE_PUSH_MS) {
    lastStatePush = millis();
    pushState();
  }
}
