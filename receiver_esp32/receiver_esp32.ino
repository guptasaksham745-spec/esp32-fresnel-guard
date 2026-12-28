#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <RTClib.h>
#include <BleKeyboard.h>

#define LCD_ADDR     0x27   // Change to 0x3F if your LCD doesn't show text
#define EEPROM_ADDR  0x57   // Built-in AT24C32 EEPROM on the HW-084 DS3231 RTC module
#define LED_PIN      2      // Built-in blue LED on most ESP32 DevKit boards
#define BUZZER_PIN   19     // External active buzzer (+)
#define CAL_BTN_PIN  18     // Tactile push button to GND for recalibration

const char* ssid = "FresnelTX";
const char* pass = "12345678";

// Sensitivity: RSSI drop (in dBm) needed to trigger a crossing
const float DROP_THRESHOLD = 7.0;

// Persistent circular log settings (60 crossings x 4 bytes = 240 bytes)
const uint16_t MAX_LOGS = 60;
const uint16_t ADDR_COUNT = 0;
const uint16_t ADDR_INDEX = 2;
const uint16_t ADDR_DATA  = 4;

LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);
RTC_DS3231 rtc;
BleKeyboard bleKeyboard("ESP32 FresnelGuard", "DIY", 100);
WiFiUDP udp;

float baselineRSSI = -50.0;
float smoothRSSI   = -50.0;
bool isCrossing    = false;
uint16_t crossingCount = 0;
uint16_t writeIndex    = 0;
String lastTimeStr     = "--:--:--";

unsigned long lastSampleMs  = 0;
unsigned long lastDisplayMs = 0;

// --- AT24C32 EEPROM Helper Functions ---
void eepromWriteByte(uint16_t memAddr, uint8_t data) {
  Wire.beginTransmission(EEPROM_ADDR);
  Wire.write((uint8_t)(memAddr >> 8));
  Wire.write((uint8_t)(memAddr & 0xFF));
  Wire.write(data);
  Wire.endTransmission();
  delay(5); // AT24C32 write cycle time (~5ms)
}

uint8_t eepromReadByte(uint16_t memAddr) {
  Wire.beginTransmission(EEPROM_ADDR);
  Wire.write((uint8_t)(memAddr >> 8));
  Wire.write((uint8_t)(memAddr & 0xFF));
  Wire.endTransmission();
  Wire.requestFrom((uint8_t)EEPROM_ADDR, (uint8_t)1);
  if (Wire.available()) return Wire.read();
  return 0xFF;
}

void eepromWriteU16(uint16_t memAddr, uint16_t val) {
  eepromWriteByte(memAddr, (uint8_t)(val >> 8));
  eepromWriteByte(memAddr + 1, (uint8_t)(val & 0xFF));
}

uint16_t eepromReadU16(uint16_t memAddr) {
  uint16_t hi = eepromReadByte(memAddr);
  uint16_t lo = eepromReadByte(memAddr + 1);
  return (hi << 8) | lo;
}

void eepromWriteU32(uint16_t memAddr, uint32_t val) {
  eepromWriteByte(memAddr,     (uint8_t)(val >> 24));
  eepromWriteByte(memAddr + 1, (uint8_t)(val >> 16));
  eepromWriteByte(memAddr + 2, (uint8_t)(val >> 8));
  eepromWriteByte(memAddr + 3, (uint8_t)(val & 0xFF));
}

uint32_t eepromReadU32(uint16_t memAddr) {
  uint32_t b0 = eepromReadByte(memAddr);
  uint32_t b1 = eepromReadByte(memAddr + 1);
  uint32_t b2 = eepromReadByte(memAddr + 2);
  uint32_t b3 = eepromReadByte(memAddr + 3);
  return (b0 << 24) | (b1 << 16) | (b2 << 8) | b3;
}

void loadLogState() {
  uint16_t savedCount = eepromReadU16(ADDR_COUNT);
  uint16_t savedIndex = eepromReadU16(ADDR_INDEX);

  // Fresh/uninitialized EEPROM reads 0xFFFF
  if (savedCount == 0xFFFF || savedCount > MAX_LOGS || savedIndex >= MAX_LOGS) {
    crossingCount = 0;
    writeIndex = 0;
    eepromWriteU16(ADDR_COUNT, 0);
    eepromWriteU16(ADDR_INDEX, 0);
  } else {
    crossingCount = savedCount;
    writeIndex = savedIndex;

    // Load the most recent timestamp onto the LCD
    if (crossingCount > 0) {
      uint16_t lastSlot = (writeIndex == 0) ? (MAX_LOGS - 1) : (writeIndex - 1);
      uint32_t unixT = eepromReadU32(ADDR_DATA + (lastSlot * 4));
      DateTime dt(unixT);
      char tBuf[10];
      snprintf(tBuf, sizeof(tBuf), "%02d:%02d:%02d", dt.hour(), dt.minute(), dt.second());
      lastTimeStr = String(tBuf);
    }
  }
}

void saveCrossingLog(DateTime now) {
  uint32_t unixT = now.unixtime();
  eepromWriteU32(ADDR_DATA + (writeIndex * 4), unixT);

  writeIndex = (writeIndex + 1) % MAX_LOGS;
  if (crossingCount < MAX_LOGS) crossingCount++;

  eepromWriteU16(ADDR_COUNT, crossingCount);
  eepromWriteU16(ADDR_INDEX, writeIndex);
}

void printLogsToSerial() {
  Serial.println("\n=== FRESNEL GUARD CROSSING LOG ===");
  if (crossingCount == 0) {
    Serial.println("No crossings recorded yet.");
    Serial.println("==================================\n");
    return;
  }

  // Print from oldest to newest
  uint16_t startSlot = (crossingCount < MAX_LOGS) ? 0 : writeIndex;
  for (uint16_t i = 0; i < crossingCount; i++) {
    uint16_t slot = (startSlot + i) % MAX_LOGS;
    uint32_t unixT = eepromReadU32(ADDR_DATA + (slot * 4));
    DateTime dt(unixT);
    char buf[32];
    snprintf(buf, sizeof(buf), "#%02d  %04d-%02d-%02d %02d:%02d:%02d",
             i + 1, dt.year(), dt.month(), dt.day(),
             dt.hour(), dt.minute(), dt.second());
    Serial.println(buf);
  }
  Serial.println("==================================\n");
}

void clearLogs() {
  crossingCount = 0;
  writeIndex = 0;
  lastTimeStr = "--:--:--";
  eepromWriteU16(ADDR_COUNT, 0);
  eepromWriteU16(ADDR_INDEX, 0);
  Serial.println("Log cleared from AT24C32 EEPROM.");
}

// --- Calibration & Boss Key ---
void calibrateBaseline() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Calibrating...");
  lcd.setCursor(0, 1);
  lcd.print("Keep path clear");

  long sum = 0;
  int samples = 40;
  for (int i = 0; i < samples; i++) {
    sum += WiFi.RSSI();
    delay(100); // 4 seconds total
  }
  baselineRSSI = (float)sum / samples;
  smoothRSSI = baselineRSSI;

  Serial.print("Baseline RSSI: ");
  Serial.println(baselineRSSI);
  lcd.clear();
}

void triggerBossKey() {
  if (!bleKeyboard.isConnected()) return;

  // Option A: Switch to Tab 1 in Chrome/Edge (keep lecture in Tab 1)
  // bleKeyboard.press(KEY_LEFT_CTRL);
  // bleKeyboard.press('1');
  // delay(80);
  // bleKeyboard.releaseAll();

  // Option B: Switch to previous window (Alt + Tab) — uncomment to use instead

  bleKeyboard.press(KEY_LEFT_ALT);
  bleKeyboard.press(KEY_TAB);
  delay(80);
  bleKeyboard.releaseAll();

}

// void triggerBossKey() {
//   if (!bleKeyboard.isConnected()) {
//     Serial.println("BLE NOT connected!");
//     return;
//   }
//   Serial.println("Sending Ctrl+1...");
//   bleKeyboard.print("A");
//   bleKeyboard.press(KEY_LEFT_CTRL);
//   delay(30);
//   bleKeyboard.press('1');
//   delay(120);
//   bleKeyboard.releaseAll();
// }




void checkSerialCommands() {
  if (!Serial.available()) return;
  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  cmd.toUpperCase();

  if (cmd == "LOG") {
    printLogsToSerial();
  } else if (cmd == "CLEAR") {
    clearLogs();
  }
}

void setup() {
  Serial.begin(115200);
  Wire.begin(21, 22);

  pinMode(LED_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(CAL_BTN_PIN, INPUT_PULLUP);
  digitalWrite(LED_PIN, LOW);
  digitalWrite(BUZZER_PIN, LOW);

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Starting BLE...");

  if (!rtc.begin()) {
    lcd.setCursor(0, 1);
    lcd.print("RTC Not Found!");
    while (1) delay(10);
  }
  if (rtc.lostPower()) {
    rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
  }

  loadLogState();
  bleKeyboard.begin();

  lcd.setCursor(0, 0);
  lcd.print("Connecting WiFi");
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, pass);
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    lcd.print(".");
  }

  udp.begin(4210);
  calibrateBaseline();
  Serial.println("Ready! Send 'LOG' to view history or 'CLEAR' to reset.");
}

void loop() {
  checkSerialCommands();

  // Recalibrate if push button on GPIO 18 is pressed
  if (digitalRead(CAL_BTN_PIN) == LOW) {
    delay(50); // Debounce
    if (digitalRead(CAL_BTN_PIN) == LOW) {
      digitalWrite(BUZZER_PIN, HIGH);
      delay(80);
      digitalWrite(BUZZER_PIN, LOW);

      isCrossing = false;
      digitalWrite(LED_PIN, LOW);
      calibrateBaseline();

      while (digitalRead(CAL_BTN_PIN) == LOW) delay(10);
    }
  }

  // Flush incoming UDP packets
  int packetSize = udp.parsePacket();
  if (packetSize) {
    char buf[8];
    udp.read(buf, sizeof(buf));
  }

  unsigned long nowMs = millis();

  // Sample and smooth RSSI every 50ms
  if (nowMs - lastSampleMs >= 50) {
    lastSampleMs = nowMs;
    int rawRSSI = WiFi.RSSI();
    smoothRSSI = (0.75 * smoothRSSI) + (0.25 * rawRSSI);
    float drop = baselineRSSI - smoothRSSI;

    Serial.print("Base:");  Serial.print(baselineRSSI, 1);
    Serial.print(",Now:");  Serial.print(smoothRSSI, 1);
    Serial.print(",Drop:"); Serial.println(drop, 1);

    if (drop >= DROP_THRESHOLD-3 && !isCrossing) {
      isCrossing = true;

      // Alert: Blue LED ON, trigger Windows shortcut, short beep
      digitalWrite(LED_PIN, HIGH);
      digitalWrite(BUZZER_PIN, HIGH);
      triggerBossKey();
      delay(150);
      digitalWrite(BUZZER_PIN, LOW);

      DateTime now = rtc.now();
      char tBuf[10];
      snprintf(tBuf, sizeof(tBuf), "%02d:%02d:%02d", now.hour(), now.minute(), now.second());
      lastTimeStr = String(tBuf);

      saveCrossingLog(now);
      Serial.print("Crossing logged at ");
      Serial.println(lastTimeStr);
    } else if (drop < (DROP_THRESHOLD - 2.0) && isCrossing) {
      isCrossing = false;
      digitalWrite(LED_PIN, LOW);
    }
  }

  // Update LCD every 200ms
  if (nowMs - lastDisplayMs >= 200) {
    lastDisplayMs = nowMs;
    lcd.setCursor(0, 0);
    if (isCrossing) {
      lcd.print("CROSSING! #");
      lcd.print(crossingCount);
      lcd.print("    ");
    } else {
      lcd.print("CLEAR     #");
      lcd.print(crossingCount);
      lcd.print("    ");
    }

    lcd.setCursor(0, 1);
    lcd.print("Last: ");
    lcd.print(lastTimeStr);
    lcd.print("  ");
  }
}