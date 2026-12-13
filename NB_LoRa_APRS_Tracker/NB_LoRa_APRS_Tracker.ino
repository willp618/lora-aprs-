#include <SPI.h>
#include <Wire.h>
#include <RadioLib.h>
#include <TinyGPSPlus.h>
#include <math.h>

// =====================================================================
// FEATURE & PROFILE TOGGLES
// =====================================================================
// #define LICENSED_MODE   // Uncomment for Licensed Freq (no 1% duty cycle cap)
// #define WALKING_MODE    // Uncomment for Hiking/Walking; leave commented for Vehicle
#define USE_OLED           // Comment out if running headless without an OLED

#ifdef USE_OLED
  #include <Adafruit_GFX.h>
  #include <Adafruit_SSD1306.h>
  #define SCREEN_WIDTH  128
  #define SCREEN_HEIGHT 64   // Change to 32 if using a 0.91" 128x32 OLED
  #define OLED_ADDR     0x3C
  Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);
  bool oledReady = false;
#endif

// Frequency & Duty Cycle Profile
// Set this only to the frequency stated on your actual authorisation.
// Keep at 0.0 until you have that authorisation.
#define LICENSED_FREQ_MHZ  0.0
#define LICENSED_TX_POWER  22
#define SRD_TX_POWER       22

#ifdef LICENSED_MODE
  #define LORA_FREQ        LICENSED_FREQ_MHZ
  #define LORA_POWER       LICENSED_TX_POWER
  #define ENFORCE_1PCT     false
#else
  #define LORA_FREQ        169.4375
  #define LORA_POWER       SRD_TX_POWER
  #define ENFORCE_1PCT     true
#endif

// SmartBeaconing Motion Profile (Vehicle vs. Walking/Hiking)
#ifdef WALKING_MODE
  const char SYMBOL            = '[';    // '[' = Jogger / Hiker
  const float SLOW_SPEED_KMH   = 1.5;    // Below 1.5 km/h = stopped (avoids GPS drift)
  const float FAST_SPEED_KMH   = 12.0;   // Brisk hike / trail run
  const uint32_t FAST_RATE_SEC = ENFORCE_1PCT ? 90 : 60;
  const uint32_t SLOW_RATE_SEC = 1800;   // 30 minutes when resting/camped
  const uint32_t MIN_TURN_SEC  = ENFORCE_1PCT ? 80 : 20;
  const float TURN_MIN_ANGLE   = 45.0;   // Wider angle for trail switchbacks
  const float TURN_SLOPE       = 60.0;   // Gentle slope for low walking speeds
#else
  const char SYMBOL            = '>';    // '>' = Car / Vehicle
  const float SLOW_SPEED_KMH   = 5.0;    // ~3 mph stationary threshold
  const float FAST_SPEED_KMH   = 100.0;  // ~60 mph highway threshold
  const uint32_t FAST_RATE_SEC = 90;     // Canonical HamHUD highway interval (90s)
  const uint32_t SLOW_RATE_SEC = 1800;   // 30 minutes when parked
  const uint32_t MIN_TURN_SEC  = ENFORCE_1PCT ? 80 : 15;
  const float TURN_MIN_ANGLE   = 30.0;   // Canonical HamHUD 30 deg minimum turn
  const float TURN_SLOPE       = 255.0;  // Canonical HamHUD slope (deg * mph)
#endif

// Narrowband LoRa Parameters
#define LORA_BW         15600     // RadioLib 8.x SX1262 bandwidth setting (Hz)

// One-wire RF changeover on carrier MCU_RXEN (FakeTec nRF52840 P0.08).
// Select ONE pair: default HIGH=TX / LOW=RX.
#define RADIO_RXEN_TX_LEVEL  HIGH
#define RADIO_RXEN_RX_LEVEL  LOW
// Alternative pair to test inverted carrier logic:
// #define RADIO_RXEN_TX_LEVEL  LOW
// #define RADIO_RXEN_RX_LEVEL  HIGH
#define RADIO_RXEN_PIN       8
#define LORA_SF         7         // Spreading Factor 7
#define LORA_CR         5         // Coding Rate 4/5
#define LORA_SYNC       0x12      // Private/LoRa APRS sync word

// APRS Identity
const char* CALLSIGN = "YOURCALL";
const uint8_t SSID   = 7;

// Modular MeshMess / FakeTec Pins
const uint8_t VBAT_PIN = 31; // P0.31 battery voltage divider (1M + 1M = 2.0x)
const uint8_t I2C_SDA  = 36; // P1.04
const uint8_t I2C_SCL  = 11; // P0.11

SPIClass customSPI(NRF_SPIM2, 2, 43, 47);            // MISO=2, SCK=43, MOSI=47
SX1262 radio = new Module(45, 10, 9, 29, customSPI); // CS=45, DIO1=10, RST=9, BUSY=29
APRSClient aprs(&radio);
TinyGPSPlus gps;

// Listen-before-talk (SX1262 CAD) settings.
const uint8_t LBT_MAX_ATTEMPTS = 5;
const uint32_t LBT_BACKOFF_MIN_MS = 400;
const uint32_t LBT_BACKOFF_MAX_MS = 1500;
const uint32_t LBT_DEFER_RETRY_MS = 5000;
uint32_t lastLbtDeferMs = 0;

// State tracking
uint32_t lastTxMs = 0;
uint32_t lastUiMs = 0;
uint32_t minDutyCycleWaitMs = 0;
uint32_t txCount = 0;

// Basic airtime x100 spacing placeholder for the 1% profile.
// Replace this with rolling-window airtime accounting.
bool dutyCycleAllowsTx(uint32_t nowMs) {
#if ENFORCE_1PCT
  return (nowMs - lastTxMs) >= minDutyCycleWaitMs;
#else
  (void)nowMs;
  return true;
#endif
}

void recordTxAirtime(uint32_t airtimeMs) {
#if ENFORCE_1PCT
  minDutyCycleWaitMs = airtimeMs * 100UL;
#else
  (void)airtimeMs;
  minDutyCycleWaitMs = 0;
#endif
}
double lastHeading = 0.0;
bool firstFixSent = false;

// Keep the GPS UART drained during random back-off periods.
void waitWhileReadingGps(uint32_t waitMs) {
  uint32_t started = millis();
  while ((uint32_t)(millis() - started) < waitMs) {
    while (Serial1.available() > 0) {
      gps.encode(Serial1.read());
    }
    delay(1);
  }
}

// Check for LoRa activity before transmitting. CAD uses the radio's current
// LoRa settings. If CAD reports an error, fail closed and do not transmit.
bool listenBeforeTransmit() {
  for (uint8_t attempt = 1; attempt <= LBT_MAX_ATTEMPTS; attempt++) {
    radio.standby();
    int16_t cadState = radio.scanChannel();

    if (cadState == RADIOLIB_CHANNEL_FREE) {
      Serial.printf("LBT: channel clear (attempt %u)\n", attempt);
      radio.standby();
      return true;
    }

    if (cadState != RADIOLIB_LORA_DETECTED) {
      Serial.printf("LBT: CAD error %d; transmission deferred\n", cadState);
      radio.sleep();
      lastLbtDeferMs = millis();
      return false;
    }

    Serial.printf("LBT: LoRa activity detected (attempt %u/%u)\n",
                  attempt, LBT_MAX_ATTEMPTS);

    if (attempt < LBT_MAX_ATTEMPTS) {
      uint32_t backoffMs = random(LBT_BACKOFF_MIN_MS,
                                  LBT_BACKOFF_MAX_MS + 1);
      waitWhileReadingGps(backoffMs);
    }
  }

  Serial.println("LBT: channel stayed busy; beacon deferred");
  radio.sleep();
  lastLbtDeferMs = millis();
  return false;
}

float readBatteryVoltage() {
  analogReference(AR_INTERNAL_3_0);
  analogReadResolution(12);
  delay(2);

  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) {
    sum += analogRead(VBAT_PIN);
  }
  return ((sum / 8.0) / 4096.0) * 6.0;
}

int estimateBatteryPercent(float vbat) {
  if (vbat >= 4.20) return 100;
  if (vbat <= 3.30) return 0;
  return (int)(((vbat - 3.30) / (4.20 - 3.30)) * 100.0);
}

#ifdef USE_OLED
void updateOled(float vbat, int batPct, uint32_t nextInSec, bool isTxNow) {
  if (!oledReady) return;

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  // Header: Callsign + Battery
  display.setCursor(0, 0);
  display.printf("%s-%d", CALLSIGN, SSID);
  display.setCursor(74, 0);
  display.printf("%.2fV %d%%", vbat, batPct);
  display.drawFastHLine(0, 10, SCREEN_WIDTH, SSD1306_WHITE);

  // Line 2: Frequency, Duty Cycle & Motion Profile
  display.setCursor(0, 14);
  display.printf("%.4f %s %s", LORA_FREQ, ENFORCE_1PCT ? "1%" : "LIC",
                 (SYMBOL == '[') ? "WLK" : "CAR");

  // Line 3: GPS Fix & Satellites
  display.setCursor(0, 26);
  if (gps.location.isValid()) {
    display.printf("GPS: OK (%lu sats)", gps.satellites.value());
    display.setCursor(0, 38);
    display.printf("%.4f, %.4f", gps.location.lat(), gps.location.lng());
  } else {
    display.printf("GPS: Searching (%lu)", gps.satellites.value());
    display.setCursor(0, 38);
    display.print("Waiting for fix...");
  }

  // Line 5: TX Count & Countdown / Status
  display.setCursor(0, 52);
  if (isTxNow) {
    display.print(">> TRANSMITTING <<");
  } else {
    display.printf("TX:%lu  Next:%lus", txCount, nextInSec);
  }

  display.display();
}
#endif

void setup() {
  pinMode(RADIO_RXEN_PIN, OUTPUT);
  digitalWrite(RADIO_RXEN_PIN, RADIO_RXEN_RX_LEVEL);
  Serial.begin(115200);
  Serial1.begin(9600); // FakeTec GPS UART (RX=P0.20 / 20, TX=P0.22 / 22)
  randomSeed(micros() ^ analogRead(VBAT_PIN));

  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

#ifdef USE_OLED
  Wire.setPins(I2C_SDA, I2C_SCL);
  Wire.begin();
  if (display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    oledReady = true;
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.println("NB-LoRa APRS Tracker");
    display.println("Initializing radio...");
    display.display();
  }
#endif

#ifdef LICENSED_MODE
  if (LORA_FREQ <= 0.0) {
    Serial.println("Set LICENSED_FREQ_MHZ to your authorised frequency before enabling LICENSED_MODE.");
    while (true) delay(1000);
  }
#endif

  customSPI.begin();

  // RadioLib 8.x uses ConfigLoRa_t and integer Hz units.
  // Preserve the previous 1.8 V TCXO setting.
  radio.tcxoVoltage = RadioLibTCXOVoltage_t::Voltage1V8;

  ConfigLoRa_t loraConfig;
  loraConfig.frequency = (uint32_t)(LORA_FREQ * 1000000.0 + 0.5);
  loraConfig.bandwidth = LORA_BW;
  loraConfig.spreadingFactor = LORA_SF;
  loraConfig.codingRate = LORA_CR;
  loraConfig.syncWord = LORA_SYNC;
  loraConfig.power = LORA_POWER;
  loraConfig.preambleLength = 8;

  int state = radio.begin(loraConfig);
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("Radio init failed: %d\n", state);
    while (true) delay(1000);
  }

  radio.setDio2AsRfSwitch(true);

  if (aprs.begin(SYMBOL, CALLSIGN, SSID) != RADIOLIB_ERR_NONE) {
    Serial.println("APRS init failed");
    while (true) delay(1000);
  }

  radio.sleep();
}

void formatAprsCoords(double lat, double lon, char* latStr, char* lonStr) {
  char ns = (lat >= 0) ? 'N' : 'S';
  double absLat = fabs(lat);
  int latDeg = (int)absLat;
  int latHundredths = (int)lround((absLat - latDeg) * 6000.0);
  if (latHundredths >= 6000) { latDeg++; latHundredths = 0; }
  snprintf(latStr, 10, "%02d%02d.%02d%c", latDeg,
           latHundredths / 100, latHundredths % 100, ns);

  char ew = (lon >= 0) ? 'E' : 'W';
  double absLon = fabs(lon);
  int lonDeg = (int)absLon;
  int lonHundredths = (int)lround((absLon - lonDeg) * 6000.0);
  if (lonHundredths >= 6000) { lonDeg++; lonHundredths = 0; }
  snprintf(lonStr, 11, "%03d%02d.%02d%c", lonDeg,
           lonHundredths / 100, lonHundredths % 100, ew);
}

float headingDiff(double h1, double h2) {
  float diff = fabs(h1 - h2);
  return (diff > 180.0) ? (360.0 - diff) : diff;
}

void loop() {
  while (Serial1.available() > 0) {
    gps.encode(Serial1.read());
  }

  uint32_t now = millis();
  uint32_t elapsedSec = (now - lastTxMs) / 1000;
  double speedKmh = gps.speed.isValid() ? gps.speed.kmph() : 0.0;
  double speedMph = gps.speed.isValid() ? gps.speed.mph()  : 0.0;
  double heading  = gps.course.isValid() ? gps.course.deg() : lastHeading;

  // 1. Speed-scaled beacon rate
  uint32_t targetRateSec = SLOW_RATE_SEC;
  if (speedKmh > SLOW_SPEED_KMH) {
    if (speedKmh >= FAST_SPEED_KMH) {
      targetRateSec = FAST_RATE_SEC;
    } else {
      targetRateSec = (uint32_t)(FAST_RATE_SEC * (FAST_SPEED_KMH / speedKmh));
      if (targetRateSec > SLOW_RATE_SEC) targetRateSec = SLOW_RATE_SEC;
    }
  }

  uint32_t effectiveTargetSec = targetRateSec;
  if (ENFORCE_1PCT && (minDutyCycleWaitMs / 1000) > effectiveTargetSec) {
    effectiveTargetSec = minDutyCycleWaitMs / 1000;
  }
  uint32_t remainingSec = (elapsedSec >= effectiveTargetSec) ? 0 : (effectiveTargetSec - elapsedSec);

#ifdef USE_OLED
  if (now - lastUiMs >= 1000) {
    lastUiMs = now;
    float vbat = readBatteryVoltage();
    updateOled(vbat, estimateBatteryPercent(vbat), remainingSec, false);
  }
#endif

  if (!gps.location.isValid() || !gps.location.isUpdated()) {
    delay(25);
    return;
  }

  // 2. SmartBeaconing triggers
  bool shouldTx = false;
  if (!firstFixSent) {
    shouldTx = true;
  } else if (elapsedSec >= targetRateSec) {
    shouldTx = true;
  } else if (speedKmh > SLOW_SPEED_KMH && elapsedSec >= MIN_TURN_SEC && speedMph > 0.1) {
    float turnThreshold = TURN_MIN_ANGLE + (TURN_SLOPE / speedMph);
    if (headingDiff(heading, lastHeading) >= turnThreshold) {
      shouldTx = true;
    }
  }

  // 3. Enforce strict 1% duty cycle floor in ISM mode
  if (!dutyCycleAllowsTx(now)) {
    shouldTx = false;
  }

  // Avoid hammering CAD if the channel was recently busy.
  if (lastLbtDeferMs != 0 &&
      (uint32_t)(now - lastLbtDeferMs) < LBT_DEFER_RETRY_MS) {
    shouldTx = false;
  }

  if (shouldTx) {
    // Desynchronise trackers that happen to beacon at the same time.
    waitWhileReadingGps(random(0, 501));

    if (!listenBeforeTransmit()) {
      delay(25);
      return;
    }

    float vbat = readBatteryVoltage();
    int batPct = estimateBatteryPercent(vbat);

#ifdef USE_OLED
    updateOled(vbat, batPct, 0, true);
#endif

    char latStr[10], lonStr[11], comment[56];
    formatAprsCoords(gps.location.lat(), gps.location.lng(), latStr, lonStr);
    snprintf(comment, sizeof(comment), "%03d/%03d Bat=%.2fV (%d%%) NB-LoRa",
             (int)heading, (int)gps.speed.knots(), vbat, batPct);

    radio.standby();
    uint32_t txStart = millis();
    char destination[] = "GPS";
    digitalWrite(RADIO_RXEN_PIN, RADIO_RXEN_TX_LEVEL);
    delay(2);  // Allow carrier RF changeover to settle.
    int state = aprs.sendPosition(destination, 1, latStr, lonStr, comment);
    digitalWrite(RADIO_RXEN_PIN, RADIO_RXEN_RX_LEVEL);
    uint32_t txDuration = millis() - txStart;
    radio.sleep();

    if (state == RADIOLIB_ERR_NONE) {
      lastTxMs = millis();
      lastLbtDeferMs = 0;
      lastHeading = heading;
      firstFixSent = true;
      txCount++;
      recordTxAirtime(txDuration);
      Serial.printf("TX OK: %s | Air: %lu ms | Next >= %lu s\n",
                    comment, txDuration, minDutyCycleWaitMs / 1000);
    } else {
      Serial.printf("TX failed: %d\n", state);
    }
  }

  delay(25);
}
