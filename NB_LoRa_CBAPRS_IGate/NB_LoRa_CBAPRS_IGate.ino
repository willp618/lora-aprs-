#include <WiFi.h>
#include <RadioLib.h>

// Wi-Fi and APRS-IS configuration.
const char* WIFI_SSID    = "YOUR_WIFI";
const char* WIFI_PASS    = "YOUR_PASS";
const char* APRS_HOST    = "cbaprs.dyndns.org";
const uint16_t APRS_PORT = 27235;
const char* IGATE_CALL   = "YOURCALL-10";
const char* IGATE_PASS   = "12345";  // Replace with the APRS-IS passcode for IGATE_CALL.

// LoRa APRS settings: these must match the tracker.
#define LORA_FREQ   169.4375
#define LORA_BW     15.6
#define LORA_SF     7
#define LORA_CR     5       // RadioLib coding-rate denominator: 5 means 4/5.
#define LORA_SYNC   0x12
#define LORA_POWER  22

// Existing ESP32 pin assumptions retained from the previous sketch.
// Verify these against the actual ESP32-to-radio-carrier wiring before powering up.
static const int RADIO_CS_PIN   = 5;
static const int RADIO_DIO1_PIN = 26;
static const int RADIO_RST_PIN  = 14;
static const int RADIO_BUSY_PIN = 27;
// Single carrier MCU_RXEN control. GPIO32 is a provisional LOLIN32 pin choice.
static const int RADIO_MCU_RXEN_PIN = 32;
// Select ONE pair: default HIGH=TX / LOW=RX.
#define RADIO_RXEN_TX_LEVEL  HIGH
#define RADIO_RXEN_RX_LEVEL  LOW
// Alternative pair to test inverted carrier logic:
// #define RADIO_RXEN_TX_LEVEL  LOW
// #define RADIO_RXEN_RX_LEVEL  HIGH

SX1262 radio = new Module(RADIO_CS_PIN, RADIO_DIO1_PIN,
                          RADIO_RST_PIN, RADIO_BUSY_PIN);
WiFiClient client;

// RadioLib calls this from the DIO1 interrupt. Keep the callback very short.
volatile bool radioIrqFlag = false;
void setRadioFlag() {
  radioIrqFlag = true;
}

static const uint32_t WIFI_RETRY_MS       = 10000;
static const uint32_t APRS_RETRY_MS       = 5000;
static const uint32_t RADIO_RESTART_MS    = 1000;
static const uint32_t DUPLICATE_WINDOW_MS = 30000;
static const uint8_t  DUPLICATE_SLOTS     = 12;

uint32_t lastWiFiAttemptMs = 0;
uint32_t lastAprsAttemptMs = 0;
uint32_t lastRadioRestartMs = 0;
bool aprsIsVerified = false;
bool radioNeedsRestart = false;
String serverLine;

struct DuplicateEntry {
  String packet;
  uint32_t seenAt;
};
DuplicateEntry duplicateCache[DUPLICATE_SLOTS];
uint8_t duplicateNext = 0;

bool isDuplicate(const String& packet, uint32_t now) {
  for (uint8_t i = 0; i < DUPLICATE_SLOTS; ++i) {
    if (duplicateCache[i].packet == packet &&
        (uint32_t)(now - duplicateCache[i].seenAt) < DUPLICATE_WINDOW_MS) {
      return true;
    }
  }

  duplicateCache[duplicateNext].packet = packet;
  duplicateCache[duplicateNext].seenAt = now;
  duplicateNext = (duplicateNext + 1) % DUPLICATE_SLOTS;
  return false;
}

void handleAprsServerLine(const String& line) {
  if (line.length() == 0) return;

  Serial.println("APRS-IS: " + line);

  // APRS-IS reports whether the login passcode was accepted in its logresp line.
  if (line.indexOf("unverified") >= 0 &&
      line.indexOf(IGATE_CALL) >= 0) {
    aprsIsVerified = false;
    Serial.println("APRS-IS login rejected: check callsign and passcode.");
    client.stop();
    return;
  }

  if (line.indexOf("verified") >= 0 &&
      line.indexOf(IGATE_CALL) >= 0) {
    aprsIsVerified = true;
    Serial.println("APRS-IS login verified; RF packets may be gated.");
  }
}

void serviceAprsServerInput() {
  while (client.connected() && client.available()) {
    char c = (char)client.read();

    if (c == '\n') {
      serverLine.trim();
      handleAprsServerLine(serverLine);
      serverLine = "";
    } else if (c != '\r') {
      if (serverLine.length() < 250) {
        serverLine += c;
      } else {
        // Discard an overlong line rather than allowing unbounded String growth.
        serverLine = "";
      }
    }
  }
}

void serviceWiFi() {
  uint32_t now = millis();

  if (WiFi.status() == WL_CONNECTED) return;

  if ((uint32_t)(now - lastWiFiAttemptMs) >= WIFI_RETRY_MS) {
    lastWiFiAttemptMs = now;
    Serial.println("Wi-Fi disconnected; attempting reconnect.");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
}

void serviceAprsConnection() {
  uint32_t now = millis();

  if (WiFi.status() != WL_CONNECTED) return;

  if (client.connected()) {
    serviceAprsServerInput();
    return;
  }

  aprsIsVerified = false;
  if ((uint32_t)(now - lastAprsAttemptMs) < APRS_RETRY_MS) return;

  lastAprsAttemptMs = now;
  client.stop();
  Serial.printf("Connecting to APRS-IS %s:%u ...\n", APRS_HOST, APRS_PORT);

  if (client.connect(APRS_HOST, APRS_PORT)) {
    serverLine = "";
    client.printf("user %s pass %s vers NB-LoRa-IGate 1.1\r\n",
                  IGATE_CALL, IGATE_PASS);
    Serial.println("APRS-IS TCP connected; waiting for login verification.");
  } else {
    Serial.println("APRS-IS connection failed; will retry.");
  }
}

bool isValidLoRaAprsPacket(const String& packet) {
  // LoRa APRS payload after removing the three-byte <0xFF><0x01> framing header.
  if (packet.length() < 10) return false;

  int colon = packet.indexOf(':');
  int angle = packet.indexOf('>');

  if (angle <= 0 || colon <= angle + 1) return false;
  if (packet.indexOf('\r') >= 0 || packet.indexOf('\n') >= 0) return false;

  String source = packet.substring(0, angle);
  String path = packet.substring(angle + 1, colon);

  if (source == IGATE_CALL) return false;  // Do not gate this iGate's own packets.
  if (path.indexOf("NOGATE") >= 0 || path.indexOf("RFONLY") >= 0) return false;
  if (path.indexOf("TCPIP") >= 0 || path.indexOf("qAR") >= 0 ||
      path.indexOf("qAO") >= 0) return false;

  return true;
}

void gatePacketToAprsIs(const String& packet) {
  if (!isValidLoRaAprsPacket(packet)) {
    Serial.println("RX packet rejected: invalid TNC2 or gating path.");
    return;
  }

  Serial.printf("RX RSSI %.1f dBm, SNR %.1f dB: %s\n",
                radio.getRSSI(), radio.getSNR(), packet.c_str());

  if (!client.connected() || !aprsIsVerified) {
    Serial.println("Packet received but not gated: APRS-IS is not verified.");
    return;
  }

  uint32_t now = millis();
  if (isDuplicate(packet, now)) {
    Serial.println("RX duplicate ignored.");
    return;
  }

  // Add the APRS-IS third-party q construct immediately before the information field.
  int colon = packet.indexOf(':');
  String gatedPacket = packet.substring(0, colon) + ",qAR," +
                       IGATE_CALL + packet.substring(colon);

  client.print(gatedPacket);
  client.print("\r\n");
  Serial.println("Gated to APRS-IS: " + gatedPacket);
}

void serviceRadio() {
  if (!radioIrqFlag) {
    // Only restart after a reported RX restart failure; do not disturb normal reception.
    if (radioNeedsRestart &&
        (uint32_t)(millis() - lastRadioRestartMs) >= RADIO_RESTART_MS) {
      lastRadioRestartMs = millis();
      int state = radio.startReceive();
      if (state == RADIOLIB_ERR_NONE) {
        radioNeedsRestart = false;
        Serial.println("Radio receive mode restored.");
      } else {
        Serial.printf("Radio restart failed: %d\n", state);
      }
    }
    return;
  }

  noInterrupts();
  radioIrqFlag = false;
  interrupts();

  String rxData;
  int state = radio.readData(rxData);

  if (state == RADIOLIB_ERR_NONE) {
    if (rxData.length() >= 4 &&
        rxData[0] == '<' &&
        (uint8_t)rxData[1] == 0xFF &&
        (uint8_t)rxData[2] == 0x01) {
      gatePacketToAprsIs(rxData.substring(3));
    } else {
      Serial.println("RX packet ignored: LoRa APRS framing header not present.");
    }
  } else if (state == RADIOLIB_ERR_CRC_MISMATCH) {
    Serial.println("RX CRC error; packet discarded.");
  } else {
    Serial.printf("Radio receive error: %d\n", state);
  }

  int restartState = radio.startReceive();
  if (restartState != RADIOLIB_ERR_NONE) {
    Serial.printf("Could not return radio to receive mode: %d\n", restartState);
    radioNeedsRestart = true;
    lastRadioRestartMs = millis();
  } else {
    radioNeedsRestart = false;
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  lastWiFiAttemptMs = millis();
  Serial.println("Starting Wi-Fi and NB-LoRa APRS iGate.");

  pinMode(RADIO_MCU_RXEN_PIN, OUTPUT);
  digitalWrite(RADIO_MCU_RXEN_PIN, RADIO_RXEN_RX_LEVEL);

  int state = radio.begin(LORA_FREQ, LORA_BW, LORA_SF, LORA_CR,
                          LORA_SYNC, LORA_POWER, 8, 1.8);
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("Radio initialisation failed: %d\n", state);
    while (true) delay(1000);
  }

  radio.setDio1Action(setRadioFlag);
  radio.setCRC(true);
  radio.setRxBoostedGainMode(true);

  state = radio.startReceive();
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("Could not start radio receive mode: %d\n", state);
    while (true) delay(1000);
  }

  Serial.println("Radio ready: 169.4375 MHz, BW 15.6 kHz, SF7, CR4/5, sync 0x12.");
  Serial.println("iGate is receive-only; APRS-IS forwarding waits for verified login.");
}

void loop() {
  serviceWiFi();
  serviceAprsConnection();
  serviceRadio();
  delay(1);
}
