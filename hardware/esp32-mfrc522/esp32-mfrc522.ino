/*
 * =========================================================================
 * SMART CLASSROOM SYSTEM — ESP32 CLIENT FIRMWARE
 * Connects to your Wi-Fi router and talks to the Node.js / Render server.
 *
 * CHANGE THE THREE LINES MARKED  <<<  BEFORE FLASHING
 *
 * WIRING  (unchanged from original hardware design)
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
 * Required libraries (install in Arduino IDE → Library Manager):
 *   LiquidCrystal I2C  by Frank de Brabander
 *   MFRC522            by GithubCommunity
 *   Adafruit Fingerprint Sensor  by Adafruit
 *   ArduinoJson        by Benoit Blanchon  (v6.x)
 *   (WiFi, HTTPClient, Preferences are part of ESP32 Arduino core)
 * =========================================================================
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <SPI.h>
#include <MFRC522.h>
#include <Adafruit_Fingerprint.h>
#include <Preferences.h>

// ════════════════════════════════════════════════════════════════════════════
// CONFIGURATION  ← change these three lines
// ════════════════════════════════════════════════════════════════════════════
const char* WIFI_SSID   = "YOUR_WIFI_SSID";       // <<<
const char* WIFI_PASS   = "YOUR_WIFI_PASSWORD";    // <<<
const char* SERVER_BASE = "https://smart-classroom.onrender.com"; // <<< your Render URL (no trailing slash)
// For local testing:  "http://192.168.x.x:3000"
// ════════════════════════════════════════════════════════════════════════════

// ── Pin definitions ──────────────────────────────────────────────────────────
#define RELAY_PIN   15
#define SERVO_PIN   13
#define IR1_PIN     32   // outer sensor — entry side
#define IR2_PIN     33   // inner sensor — exit side
#define GREEN_LED   25
#define RED_LED     26
#define BUZZER_PIN  27
#define SS_PIN       5
#define RST_PIN      4

// ── Hardware objects ─────────────────────────────────────────────────────────
LiquidCrystal_I2C lcd(0x27, 16, 2); // try 0x3F if the display is blank
MFRC522 rfid(SS_PIN, RST_PIN);
Adafruit_Fingerprint finger = Adafruit_Fingerprint(&Serial2);
Preferences prefs;

// ── Runtime state ────────────────────────────────────────────────────────────
int  roomOccupancy   = 0;
bool lampOn          = false;
bool doorOpen        = false;
bool fpSensorReady   = false;

// Door auto-close timer
unsigned long doorOpenedAt = 0;
const unsigned long DOOR_CLOSE_MS = 4000;  // 4 seconds (matches original)

// Non-blocking buzzer
bool          beeping    = false;
unsigned long beepEndMs  = 0;

// Bidirectional IR counter state machine
int  irSeq     = 0;          // 0=idle 1=IR1 first (entering) 2=IR2 first (exiting)
unsigned long irSeqAt = 0;
bool ir1Prev   = HIGH;
bool ir2Prev   = HIGH;

// Polling timers
unsigned long lastEnrollPoll  = 0;
unsigned long lastStatePush   = 0;
const unsigned long ENROLL_POLL_MS = 2000;  // poll for enrollment jobs every 2 s
const unsigned long STATE_PUSH_MS  = 10000; // push state snapshot every 10 s

// Active enrollment job
String enrollJobId     = "";
String enrollJobName   = "";
String enrollJobMethod = "";  // "fingerprint" or "rfid"
bool   enrollActive    = false;

// ── Helpers ──────────────────────────────────────────────────────────────────

void setRelay(bool on) {
  lampOn = on;
  digitalWrite(RELAY_PIN, on ? LOW : HIGH); // Active-LOW
}

void setServo(bool open) {
  doorOpen = open;
  if (open) {
    doorOpenedAt = millis();
    int duty = (int)((1450.0 / 20000.0) * 65535); // ~90°
    ledcWrite(SERVO_PIN, duty);
  } else {
    int duty = (int)((500.0 / 20000.0) * 65535);  // 0°
    ledcWrite(SERVO_PIN, duty);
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
  String padded = text;
  while (padded.length() < 16) padded += ' ';
  lcd.print(padded.substring(0, 16));
}

void showIdle() {
  lcdLine(0, "In Room: " + String(roomOccupancy));
  String doorStr  = doorOpen ? "OPN" : "CLS";
  String lampStr  = lampOn   ? "ON"  : "OFF";
  lcdLine(1, "Lamp:" + lampStr + " Door:" + doorStr);
}

void grantFeedback(String name) {
  digitalWrite(RED_LED,   LOW);
  digitalWrite(GREEN_LED, HIGH);
  setServo(true);
  startBeep(150);
  lcdLine(0, "Welcome!");
  lcdLine(1, name.substring(0, 16));
}

void denyFeedback(String reason) {
  lcdLine(0, "Access Denied!");
  lcdLine(1, reason.substring(0, 16));
  for (int i = 0; i < 3; i++) {
    digitalWrite(RED_LED,   LOW);
    digitalWrite(BUZZER_PIN, HIGH);
    delay(80);
    digitalWrite(BUZZER_PIN, LOW);
    digitalWrite(RED_LED,   HIGH);
    delay(80);
  }
  showIdle();
}

// ── HTTP helpers ─────────────────────────────────────────────────────────────

// POST JSON body, returns HTTP response code and fills responseBody
int httpPost(const String& path, const String& jsonBody, String& responseBody) {
  if (WiFi.status() != WL_CONNECTED) return -1;
  HTTPClient http;
  String url = String(SERVER_BASE) + path;
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(jsonBody);
  if (code > 0) responseBody = http.getString();
  http.end();
  return code;
}

// GET request, returns HTTP response code and fills responseBody
int httpGet(const String& path, String& responseBody) {
  if (WiFi.status() != WL_CONNECTED) return -1;
  HTTPClient http;
  String url = String(SERVER_BASE) + path;
  http.begin(url);
  int code = http.GET();
  if (code > 0) responseBody = http.getString();
  http.end();
  return code;
}

// ── Access control ───────────────────────────────────────────────────────────

void reportRfidAccess(const String& uid) {
  StaticJsonDocument<128> doc;
  doc["rfidUid"] = uid;
  String body;
  serializeJson(doc, body);

  String resp;
  int code = httpPost("/api/access", body, resp);
  if (code != 200) {
    denyFeedback("Server Error");
    return;
  }

  StaticJsonDocument<256> res;
  if (deserializeJson(res, resp) != DeserializationError::Ok) {
    denyFeedback("Parse Error");
    return;
  }

  if (res["authorized"].as<bool>()) {
    String name = res["student"]["name"] | "Student";
    grantFeedback(name);
  } else {
    denyFeedback("Unknown RFID");
  }
}

void reportFingerprintAccess(int fpId) {
  StaticJsonDocument<128> doc;
  doc["fingerprintId"] = String(fpId);
  doc["authorized"]    = true;
  String body;
  serializeJson(doc, body);

  String resp;
  int code = httpPost("/api/access", body, resp);
  if (code != 200) {
    denyFeedback("Server Error");
    return;
  }

  StaticJsonDocument<256> res;
  if (deserializeJson(res, resp) != DeserializationError::Ok) {
    denyFeedback("Parse Error");
    return;
  }

  if (res["authorized"].as<bool>()) {
    String name = res["student"]["name"] | "Student";
    grantFeedback(name);
  } else {
    // Sensor matched but server says not registered → unlinked ID
    lcdLine(0, "FP #" + String(fpId) + " Verified");
    lcdLine(1, "Not Registered  ");
    setServo(true);           // still open the door (sensor approved)
    digitalWrite(RED_LED,   LOW);
    digitalWrite(GREEN_LED, HIGH);
    startBeep(150);
  }
}

// ── Occupancy reporting ───────────────────────────────────────────────────────

void reportOccupancy(const String& action) {
  String resp;
  int code = httpPost("/api/occupancy/" + action, "{}", resp);
  if (code != 200) return;

  StaticJsonDocument<256> res;
  if (deserializeJson(res, resp) != DeserializationError::Ok) return;

  // Mirror server state locally
  int occ = res["state"]["occupancy"] | roomOccupancy;
  roomOccupancy = occ;
  bool lightsOn = String(res["state"]["lights"] | "Off") == "On";
  setRelay(lightsOn);
  showIdle();
}

// ── State push ────────────────────────────────────────────────────────────────

void pushState() {
  StaticJsonDocument<128> doc;
  doc["occupancy"] = roomOccupancy;
  doc["door"]      = doorOpen ? "OPEN" : "CLOSED";
  doc["lamp"]      = lampOn   ? "ON"   : "OFF";
  String body;
  serializeJson(doc, body);
  String resp;
  httpPost("/api/device/state", body, resp);
}

// ── Fingerprint scan helpers ──────────────────────────────────────────────────

// Returns matched template ID on success, -2 on "no match", -1 on sensor busy/error
int getFingerprintID() {
  if (!fpSensorReady) return -1;
  if (finger.getImage()       != FINGERPRINT_OK) return -1;
  if (finger.image2Tz()       != FINGERPRINT_OK) return -1;
  if (finger.fingerFastSearch() == FINGERPRINT_OK)   return finger.fingerID;
  if (finger.fingerFastSearch() == FINGERPRINT_NOTFOUND) return -2;
  return -1;
}

// Runs the two-scan enrollment sequence; stores template at slot `id`.
// Reports progress to the server via /api/device/enrollment/:jobId/status.
bool enrollFingerprintSlot(int id) {
  auto sendStatus = [&](const String& msg) {
    StaticJsonDocument<128> doc;
    doc["message"] = msg;
    String body;
    serializeJson(doc, body);
    String resp;
    httpPost("/api/device/enrollment/" + enrollJobId + "/status", body, resp);
  };

  lcdLine(0, "Enroll FP #" + String(id));
  lcdLine(1, "Place finger... ");
  sendStatus("Place your finger on the sensor for the first scan.");

  // --- First scan ---
  unsigned long t = millis();
  while (finger.getImage() != FINGERPRINT_OK) {
    updateBuzzer();
    if (millis() - t > 10000) { sendStatus("Timed out waiting for first scan."); return false; }
    delay(50);
  }
  if (finger.image2Tz(1) != FINGERPRINT_OK) { sendStatus("First scan failed — try again."); return false; }

  lcdLine(1, "Remove finger...");
  sendStatus("First scan OK. Remove your finger.");
  delay(1500);
  while (finger.getImage() != FINGERPRINT_NOFINGER) delay(50);

  lcdLine(1, "Place again...  ");
  sendStatus("Place the same finger again for the second scan.");

  // --- Second scan ---
  t = millis();
  while (finger.getImage() != FINGERPRINT_OK) {
    updateBuzzer();
    if (millis() - t > 10000) { sendStatus("Timed out waiting for second scan."); return false; }
    delay(50);
  }
  if (finger.image2Tz(2)       != FINGERPRINT_OK) { sendStatus("Second scan failed — press firmly."); return false; }
  if (finger.createModel()      != FINGERPRINT_OK) { sendStatus("Fingerprints did not match — try again."); return false; }
  if (finger.storeModel(id)     != FINGERPRINT_OK) { sendStatus("Could not store template in sensor."); return false; }

  lcdLine(0, "Enrolled OK!    ");
  lcdLine(1, "Slot #" + String(id) + "         ");
  startBeep(200);
  delay(800);
  return true;
}

// ── Enrollment job processing ─────────────────────────────────────────────────

void pollEnrollmentJob() {
  if (enrollActive) return; // already handling one

  String resp;
  int code = httpGet("/api/device/enrollment/next", resp);
  if (code != 200) return;

  StaticJsonDocument<256> res;
  if (deserializeJson(res, resp) != DeserializationError::Ok) return;
  if (res["job"].isNull()) return; // no job waiting

  enrollJobId     = res["job"]["id"].as<String>();
  enrollJobName   = res["job"]["name"].as<String>();
  enrollJobMethod = res["job"]["method"].as<String>();
  enrollActive    = true;

  lcdLine(0, "Enrolling:");
  lcdLine(1, enrollJobName.substring(0, 16));

  bool success = false;

  if (enrollJobMethod == "fingerprint") {
    // Pick the first free fingerprint slot (1-127)
    int slot = -1;
    for (int i = 1; i <= 127; i++) {
      if (finger.loadModel(i) != FINGERPRINT_OK) { slot = i; break; }
    }
    if (slot == -1) {
      // All 127 slots full — report failure
      StaticJsonDocument<128> doc;
      doc["success"] = false;
      doc["message"] = "Fingerprint sensor memory is full (127/127 slots used).";
      String body; serializeJson(doc, body);
      String r;    httpPost("/api/device/enrollment/" + enrollJobId + "/complete", body, r);
    } else {
      success = enrollFingerprintSlot(slot);
      StaticJsonDocument<128> doc;
      if (success) {
        doc["success"]       = true;
        doc["fingerprintId"] = slot;
      } else {
        doc["success"] = false;
        doc["message"] = "Fingerprint enrollment failed. Please try again.";
      }
      String body; serializeJson(doc, body);
      String r;    httpPost("/api/device/enrollment/" + enrollJobId + "/complete", body, r);
    }

  } else if (enrollJobMethod == "rfid") {
    // Wait for a card tap (up to 15 s)
    lcdLine(0, "Tap RFID card   ");
    lcdLine(1, enrollJobName.substring(0, 16));

    StaticJsonDocument<128> statusDoc;
    statusDoc["message"] = "Waiting for RFID card tap...";
    String sb; serializeJson(statusDoc, sb);
    String sr; httpPost("/api/device/enrollment/" + enrollJobId + "/status", sb, sr);

    String uid = "";
    unsigned long t = millis();
    while (millis() - t < 15000) {
      updateBuzzer();
      if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
        for (byte i = 0; i < rfid.uid.size; i++) {
          if (rfid.uid.uidByte[i] < 0x10) uid += "0";
          uid += String(rfid.uid.uidByte[i], HEX);
        }
        uid.toUpperCase();
        rfid.PICC_HaltA();
        rfid.PCD_StopCrypto1();
        break;
      }
      delay(100);
    }

    StaticJsonDocument<128> doc;
    if (uid.length() > 0) {
      doc["success"] = true;
      doc["rfidUid"] = uid;
      success = true;
    } else {
      doc["success"] = false;
      doc["message"] = "No RFID card detected within 15 seconds.";
    }
    String body; serializeJson(doc, body);
    String r;    httpPost("/api/device/enrollment/" + enrollJobId + "/complete", body, r);
  }

  if (success) {
    startBeep(200);
    lcdLine(0, "Enrolled OK!    ");
    lcdLine(1, enrollJobName.substring(0, 16));
    delay(1000);
  }

  enrollJobId     = "";
  enrollJobName   = "";
  enrollJobMethod = "";
  enrollActive    = false;
  showIdle();
}

// ════════════════════════════════════════════════════════════════════════════
// SETUP
// ════════════════════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);

  // ── Pins ────────────────────────────────────────────────────────────────
  pinMode(RELAY_PIN,  OUTPUT); digitalWrite(RELAY_PIN,  HIGH); // lamp OFF
  pinMode(GREEN_LED,  OUTPUT); digitalWrite(GREEN_LED,  LOW);
  pinMode(RED_LED,    OUTPUT); digitalWrite(RED_LED,    HIGH);
  pinMode(BUZZER_PIN, OUTPUT); digitalWrite(BUZZER_PIN, LOW);
  pinMode(IR1_PIN,    INPUT);
  pinMode(IR2_PIN,    INPUT);

  // ── Servo via ESP32 LEDC ─────────────────────────────────────────────────
  ledcAttach(SERVO_PIN, 50, 16); // 50 Hz, 16-bit
  setServo(false);               // door closed

  // ── LCD ──────────────────────────────────────────────────────────────────
  lcd.init();
  lcd.backlight();
  lcdLine(0, "Smart Classroom");
  lcdLine(1, "Booting...      ");

  // ── SPI + RFID ───────────────────────────────────────────────────────────
  SPI.begin();
  rfid.PCD_Init();

  // ── Fingerprint sensor on UART2 (RX=16, TX=17) ──────────────────────────
  Serial2.begin(57600, SERIAL_8N1, 16, 17);
  finger.begin(57600);
  fpSensorReady = finger.verifyPassword();
  if (!fpSensorReady) Serial.println("Fingerprint sensor not found — check wiring.");

  // ── Wi-Fi ────────────────────────────────────────────────────────────────
  lcdLine(0, "Connecting WiFi ");
  lcdLine(1, String(WIFI_SSID).substring(0, 16));
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 15000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected: " + WiFi.localIP().toString());
    lcdLine(0, "WiFi OK!        ");
    lcdLine(1, WiFi.localIP().toString());
    startBeep(120);
    delay(1500);
  } else {
    Serial.println("\nWiFi FAILED — check credentials.");
    lcdLine(0, "WiFi FAILED!    ");
    lcdLine(1, "Check creds...  ");
    delay(3000);
  }

  showIdle();
}

// ════════════════════════════════════════════════════════════════════════════
// LOOP
// ════════════════════════════════════════════════════════════════════════════
void loop() {
  updateBuzzer();

  // ── 1. Auto-close door after 4 s ─────────────────────────────────────────
  if (doorOpen && millis() - doorOpenedAt >= DOOR_CLOSE_MS) {
    setServo(false);
    digitalWrite(GREEN_LED, LOW);
    digitalWrite(RED_LED,   HIGH);
    showIdle();
  }

  // ── 2. Bidirectional IR people counter ───────────────────────────────────
  bool ir1Now = digitalRead(IR1_PIN);
  bool ir2Now = digitalRead(IR2_PIN);

  // IR1 falling edge
  if (ir1Prev == HIGH && ir1Now == LOW) {
    if (irSeq == 0) {
      irSeq   = 1;         // IR1 fired first → potentially entering
      irSeqAt = millis();
    } else if (irSeq == 2) {
      // IR2 was first, now IR1 → confirmed EXIT
      irSeq = 0;
      reportOccupancy("exit");
    }
  }

  // IR2 falling edge
  if (ir2Prev == HIGH && ir2Now == LOW) {
    if (irSeq == 0) {
      irSeq   = 2;         // IR2 fired first → potentially exiting
      irSeqAt = millis();
    } else if (irSeq == 1) {
      // IR1 was first, now IR2 → confirmed ENTRY
      irSeq = 0;
      reportOccupancy("entry");
    }
  }

  // Sequence timeout — reset if neither sensor completes within 3 s
  if (irSeq != 0 && millis() - irSeqAt > 3000) irSeq = 0;

  ir1Prev = ir1Now;
  ir2Prev = ir2Now;

  // ── 3. RFID card scan ────────────────────────────────────────────────────
  if (!enrollActive && rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
    String uid = "";
    for (byte i = 0; i < rfid.uid.size; i++) {
      if (rfid.uid.uidByte[i] < 0x10) uid += "0";
      uid += String(rfid.uid.uidByte[i], HEX);
    }
    uid.toUpperCase();
    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
    Serial.println("RFID: " + uid);
    reportRfidAccess(uid);
  }

  // ── 4. Fingerprint scan ───────────────────────────────────────────────────
  if (!enrollActive && fpSensorReady) {
    int fpId = getFingerprintID();
    if (fpId > 0) {
      Serial.println("Fingerprint: " + String(fpId));
      reportFingerprintAccess(fpId);
    }
    // fpId == -2 means no match (sensor recognised a finger but no template)
    // fpId == -1 means no finger or sensor busy — ignore
  }

  // ── 5. Poll for enrollment jobs (every 2 s) ───────────────────────────────
  if (millis() - lastEnrollPoll >= ENROLL_POLL_MS) {
    lastEnrollPoll = millis();
    pollEnrollmentJob();
  }

  // ── 6. Periodic state push to server (every 10 s) ────────────────────────
  if (millis() - lastStatePush >= STATE_PUSH_MS) {
    lastStatePush = millis();
    pushState();
  }
}
