# 169 MHz LoRa APRS

This repository contains the firmware for a small, private LoRa APRS-style
tracking setup. It has two parts: a tracker and an ESP32 iGate.

It uses 169 MHz, not the usual 144.800 MHz amateur APRS frequency.

## What's here

- [Tracker firmware](NB_LoRa_APRS_Tracker/NB_LoRa_APRS_Tracker.ino) – runs on
  the nRF52840 board and reads position data from a GPS. An SSD1306 OLED is
  supported.
- [iGate firmware](NB_LoRa_CBAPRS_IGate/NB_LoRa_CBAPRS_IGate.ino) – runs on an
  ESP32, receives packets from the radio and passes them to the configured
  CBAPRS/APRS-IS server over Wi-Fi.
- `169MHz_NB_LoRa_APRS_Package.zip` – a packaged copy of the project.

## Radio settings

The tracker is currently set to:

| Setting | Value |
|---|---:|
| Frequency | 169.4375 MHz |
| Bandwidth | 15.6 kHz |
| Spreading factor | SF7 |
| Coding rate | 4/5 |
| Sync word | 0x12 |
| TX power setting | +22 dBm |

The iGate needs to use the same frequency, bandwidth, spreading factor, coding
rate and sync word.

The tracker defaults to the 169.4375 MHz profile. Its optional
`LICENSED_MODE` profile is for use only when you have the relevant
authorisation. Set `LICENSED_FREQ_MHZ` to the frequency on that authorisation
before enabling it. This profile disables the firmware's 1% transmission
limiter; it does not check or enforce the conditions of an authorisation.

The +22 dBm setting is the radio's conducted output power, not ERP. Antenna
gain and cable losses affect the radiated power, and the permitted limits
depend on the applicable UK rules or your authorisation. Having these values
in the firmware does not, by itself, make a setup compliant.

## Building the tracker

Open
`NB_LoRa_APRS_Tracker/NB_LoRa_APRS_Tracker.ino` in the Arduino IDE and install
these libraries:

- RadioLib
- TinyGPSPlus
- Adafruit SSD1306
- Adafruit GFX Library

Set `CALLSIGN` and `SSID` in the sketch. The optional build settings are:

- `WALKING_MODE` – uses the walking/hiking SmartBeaconing profile.
- `USE_OLED` – enables the SSD1306 display (enabled by default).
- `LICENSED_MODE` – selects the separately configured licensed profile.

Check the pin assignments in the sketch against your tracker board before
building. The SPI and radio control pins, GPS UART, OLED I²C pins and battery
sense input are set in the source.

## Setting up the iGate

Open
`NB_LoRa_CBAPRS_IGate/NB_LoRa_CBAPRS_IGate.ino` and fill in your Wi-Fi
details, callsign and APRS-IS passcode. Replace the example credentials before
using it. Check the CBAPRS server address and port as well.

The sketch currently assigns NSS=5, DIO1=26, NRST=14 and BUSY=27, with RF
switch control on pins 32 and 33. Check these against the actual ESP32
breadboard wiring rather than assuming they match your setup.

The iGate looks for the three-byte LoRa APRS prefix (`<\\xff\\x01`), strips
it from the received packet and adds the `,qAR,<IGATE_CALL>` path before
forwarding the packet when the APRS-IS connection is available.

## Duty cycle

The tracker's 1% setting currently spaces transmissions using an airtime
times 100 calculation. This is a basic placeholder, not a rolling-window
duty-cycle tracker, so don't rely on it as proof that a transmission schedule
meets the applicable rules. The correct limits and accounting depend on the
frequency and the terms of the relevant UK rules or authorisation.

## Packet format

The tracker uses RadioLib's LoRa APRS client and framing. The iGate expects
the LoRa APRS binary prefix and forwards the packet content in TNC2 form.
The tracker and iGate need matching radio settings to communicate.
