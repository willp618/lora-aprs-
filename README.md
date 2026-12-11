# 169 MHz Narrowband LoRa APRS

A private LoRa APRS-style tracker and Wi-Fi iGate project using the
RadioLib LoRa APRS packet format. This is a narrowband 169 MHz setup, not
the conventional 144.800 MHz amateur APRS frequency.

## Repository contents

- [Tracker firmware](NB_LoRa_APRS_Tracker/NB_LoRa_APRS_Tracker.ino)
  - nRF52840-based tracker with GPS, optional SSD1306 OLED, battery telemetry,
    and an SX1262-based E22-170M22S radio.
- [ESP32 CBAPRS iGate firmware](NB_LoRa_CBAPRS_IGate/NB_LoRa_CBAPRS_IGate.ino)
  - Receives LoRa APRS packets and forwards accepted packets to the configured
    CBAPRS/APRS-IS server over Wi-Fi.
- `169MHz_NB_LoRa_APRS_Package.zip`
  - Packaged project files.

## Radio profile

The tracker default profile is currently:

| Setting | Value |
|---|---:|
| Frequency | 169.4375 MHz |
| Bandwidth | 15.6 kHz |
| Spreading factor | SF7 |
| Coding rate | 4/5 |
| Sync word | 0x12 |
| Configured TX power | +22 dBm |

The tracker has two compile-time profiles:

- **Default SRD profile:** 169.4375 MHz with the 1% airtime-spacing placeholder
  enabled.
- **Licensed profile:** uncomment `#define LICENSED_MODE` and set
  `LICENSED_FREQ_MHZ` to the frequency on your actual authorisation. It
  disables the 1% limiter in this firmware profile. Do not enable it until
  you have the relevant authorisation and have configured the permitted
  operating parameters.

The configured +22 dBm is conducted radio output, not ERP. Antenna gain,
feed-line loss and the applicable licence/SRD conditions must be included
when checking the permitted radiated power. The firmware settings alone do
not establish regulatory compliance.

The iGate sketch has its own radio settings. Keep its frequency, bandwidth,
spreading factor, coding rate and sync word matched to the tracker. Its
current source defaults are 169.4375 MHz, 15.63 kHz, SF7, 4/5 and sync word
0x12; change the iGate bandwidth setting to 15.6 kHz to match the current
tracker setting before operating them together.

## Tracker setup

1. Open `NB_LoRa_APRS_Tracker/NB_LoRa_APRS_Tracker.ino` in the Arduino IDE
   or your preferred Arduino-compatible build environment.
2. Install the required libraries:
   - RadioLib
   - TinyGPSPlus
   - Adafruit SSD1306
   - Adafruit GFX Library
3. Set `CALLSIGN` and `SSID` for your station.
4. Select the optional compile-time features:
   - `WALKING_MODE` for the walking/hiking SmartBeaconing profile.
   - `USE_OLED` for the SSD1306 display (enabled by default).
   - `LICENSED_MODE` only when using the separately configured authorised
     frequency profile.
5. Check that the board, GPS UART, SPI, I²C and radio pin assignments in the
   sketch match the actual tracker hardware before compiling and transmitting.

The tracker sketch currently configures its nRF52840 SPI pins and radio
control pins directly in the source. Its OLED I²C pins and battery-sense input
are also defined there.

## ESP32 iGate setup

1. Open `NB_LoRa_CBAPRS_IGate/NB_LoRa_CBAPRS_IGate.ino`.
2. Enter your Wi-Fi SSID and password.
3. Set `IGATE_CALL` and the appropriate APRS-IS passcode for that callsign.
   Replace all example credentials before connecting.
4. Confirm the configured CBAPRS host and port are appropriate for your
   service.
5. Verify the ESP32 GPIO assignments against your actual breadboard wiring.
   The sketch currently uses NSS=5, DIO1=26, NRST=14 and BUSY=27, with RF
   switch control pins 32 and 33.
6. Match the iGate radio settings to the tracker as described above.

The iGate validates the three-byte LoRa APRS prefix (`<\\xff\\x01`), removes
that prefix, adds a `,qAR,<IGATE_CALL>` path element, and forwards the packet
when the APRS-IS connection is available.

## Duty-cycle accounting note

The tracker's current 1% mode uses a simple transmission-airtime-times-100
minimum interval as a placeholder. It is **not** a rolling-window airtime
ledger and should not be treated as a complete duty-cycle compliance
implementation. Replace it with the intended rolling-window accounting and
verify the applicable UK authorisation and operating conditions before use.

## Packet compatibility

The tracker uses RadioLib's LoRa APRS client and packet framing. The iGate
expects the LoRa APRS binary prefix and forwards the decoded TNC2 packet
content. Both ends must use matching LoRa PHY settings for reception.
