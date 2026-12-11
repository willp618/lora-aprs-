# 169 MHz Narrowband LoRa APRS (Tracker & CBAPRS iGate)

## Included Sketches
1. `NB_LoRa_APRS_Tracker/NB_LoRa_APRS_Tracker.ino`
   - Target Hardware: nice!nano (nRF52840) on NomDeTom Modular MeshMess + Ebyte E22-170M22S (or NiceRF LoRa1262-150 with 1.8V TCXO).
   - Required Libraries: `RadioLib`, `TinyGPSPlus`, `Adafruit SSD1306`, `Adafruit GFX Library`.
   - Features:
     - `169.4375 MHz`, `15.63 kHz` BW, `SF7`, `CR 4/5`, `0x12` sync word.
     - Toggleable `#define LICENSED_MODE` (canonical HamHUD SmartBeaconing) vs. default 169 MHz ISM mode (strict `<1%` duty cycle floor enforced dynamically from TX air time).
     - Toggleable `#define WALKING_MODE` (foot/hiking thresholds) vs. default vehicle thresholds.
     - Toggleable `#define USE_OLED` for SSD1306 (`SDA = 36 / P1.04`, `SCL = 11 / P0.11`).
     - Battery voltage & percentage telemetry on `P0.31` + nRF52 tickless idle sleep and SX1262 deep sleep between transmissions.

2. `NB_LoRa_CBAPRS_IGate/NB_LoRa_CBAPRS_IGate.ino`
   - Target Hardware: ESP32 + Ebyte E22-170M22S (`RXEN = GPIO 32`, `TXEN = GPIO 33`, `CS = 5`, `DIO1 = 26`, `RST = 14`, `BUSY = 27`).
   - Required Library: `RadioLib`.
   - Features:
     - Listens on `169.4375 MHz`, `15.63 kHz` BW, `SF7`, `CR 4/5`.
     - Validates the 3-byte LoRa APRS header (`<\xff\x01`), injects `,qAR,<IGATE_CALL>`, and forwards packets to `cbaprs.dyndns.org:27235`.
