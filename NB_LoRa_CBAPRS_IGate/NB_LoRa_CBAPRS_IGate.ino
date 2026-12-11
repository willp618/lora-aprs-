#include <WiFi.h>
#include <RadioLib.h>

// Wi-Fi & CBAPRS Server Configuration
const char* WIFI_SSID    = "YOUR_WIFI";
const char* WIFI_PASS    = "YOUR_PASS";
const char* APRS_HOST    = "cbaprs.dyndns.org";
const uint16_t APRS_PORT = 27235;
const char* IGATE_CALL   = "YOURCALL-10";
const char* IGATE_PASS   = "12345"; // CBAPRS passcode

// Narrowband LoRa Parameters (Must match tracker)
#define LORA_FREQ   169.4375  // 169 MHz ISM SRD channel (or your licensed MHz)
#define LORA_BW     15.6      // SX1262 nominal 15.6 kHz bandwidth
#define LORA_SF     7         // Spreading Factor 7
#define LORA_CR     5         // Coding Rate 4/5
#define LORA_SYNC   0x12      // Private/LoRa APRS sync word
#define LORA_POWER  22        // +22 dBm

// ESP32 + E22-170M22S Pins: NSS=5, DIO1=26, NRST=14, BUSY=27
SX1262 radio = new Module(5, 26, 14, 27);
WiFiClient client;

void connectAPRS() {
  if (client.connected()) return;
  if (client.connect(APRS_HOST, APRS_PORT)) {
    client.printf("user %s pass %s vers CustomLoRaIGate 1.0\r\n", IGATE_CALL, IGATE_PASS);
    Serial.println("Connected to CBAPRS server");
  }
}

void setup() {
  Serial.begin(115200);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWi-Fi connected");

  // Initialize SX1262 with 1.8V TCXO
  int state = radio.begin(LORA_FREQ, LORA_BW, LORA_SF, LORA_CR, LORA_SYNC, LORA_POWER, 8, 1.8);
  radio.setRfSwitchPins(32, 33); // RXEN = GPIO 32, TXEN = GPIO 33
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("Radio init failed: %d\n", state);
    while (true) delay(1000);
  }
  Serial.println("169 MHz NB-LoRa iGate listening...");
}

void loop() {
  connectAPRS();

  // Drain any incoming server keepalive lines
  while (client.connected() && client.available()) {
    client.read();
  }

  String rxData;
  int state = radio.receive(rxData);
  if (state == RADIOLIB_ERR_NONE) {
    // Verify the 3-byte LoRa APRS header (<\xff\x01)
    if (rxData.length() > 3 && rxData[0] == '<' && (uint8_t)rxData[1] == 0xFF && (uint8_t)rxData[2] == 0x01) {
      String tnc2 = rxData.substring(3); // Strip 3-byte header
      Serial.printf("RX (RSSI: %.1f dBm, SNR: %.1f dB): %s\n",
                    radio.getRSSI(), radio.getSNR(), tnc2.c_str());

      if (client.connected()) {
        // Inject qAR,<IGATE_CALL> before the colon (:) per APRS-IS iGate rules
        int colonIdx = tnc2.indexOf(':');
        if (colonIdx > 0) {
          String gatedPacket = tnc2.substring(0, colonIdx) + ",qAR," + IGATE_CALL + tnc2.substring(colonIdx);
          client.println(gatedPacket);
          Serial.println("Gated -> " + gatedPacket);
        }
      }
    }
  }
}
