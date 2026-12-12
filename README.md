# 169 MHz LoRa APRS

This repository contains the firmware for a small, private LoRa APRS-style
tracking setup. It has two parts: a tracker and an ESP32 iGate.

It uses 169 MHz, not the usual 144.800 MHz amateur APRS frequency.

## What's here

- [Tracker firmware](NB_LoRa_APRS_Tracker/NB_LoRa_APRS_Tracker.ino) – runs on
  the nRF52840 board and reads position data from a GPS. An SSD1306 OLED is
  supported.
- [iGate firmware](NB_LoRa_CBAPRS_IGate/NB_LoRa_CBAPRS_IGate.ino) – runs on an
  ESP32, receives LoRa APRS packets and forwards them to the configured
  CBAPRS/APRS-IS server over Wi-Fi.
- `169MHz_NB_LoRa_APRS_Package.zip` – a packaged copy of the project. Check
  that it is refreshed when firmware changes are made.

## Radio settings

The tracker and iGate are configured to use the same LoRa profile:

| Setting | Value |
|---|---:|
| Frequency | 169.4375 MHz |
| Bandwidth | 15.6 kHz |
| Spreading factor | SF7 |
| Coding rate | 4/5 |
| Sync word | 0x12 |
| Tracker TX power setting | +22 dBm |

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

The tracker radio carrier's single RF changeover control is connected to
nRF52840 P0.08 (`RADIO_RXEN_PIN`). The firmware has two selectable polarity
pairs (`RADIO_RXEN_TX_LEVEL` and `RADIO_RXEN_RX_LEVEL`): it currently
defaults to HIGH for transmit and LOW for receive. If the carrier switches
the other way, comment out that pair and enable the alternative pair in the
sketch. The polarity has not yet been confirmed by a hardware test.

Check the remaining pin assignments in the sketch against your tracker board
before building. The SPI, GPS UART, OLED I²C and battery-sense pins are set
in the source.

## Setting up the iGate

Open
`NB_LoRa_CBAPRS_IGate/NB_LoRa_CBAPRS_IGate.ino` and replace the example
Wi-Fi SSID/password, iGate callsign and APRS-IS passcode. Check the configured
CBAPRS server hostname and port before uploading.

The current sketch assumes NSS=5, DIO1=26, NRST=14 and BUSY=27. The carrier
uses one RF changeover signal, `MCU_RXEN`, rather than separate host RXEN
and TXEN signals. The iGate currently assigns this to ESP32 GPIO32 as a
provisional wiring choice; verify it against your actual LOLIN32/breadboard
connections before powering the radio.

Both tracker and iGate sketches contain selectable polarity pairs:
`RADIO_RXEN_TX_LEVEL` and `RADIO_RXEN_RX_LEVEL`. They currently default
to HIGH=transmit and LOW=receive. To test the opposite carrier polarity,
comment out those two definitions and uncomment the alternative LOW=transmit,
HIGH=receive pair. Only one pair must be active at a time. The actual polarity
is not yet confirmed on hardware.

### iGate behaviour

The iGate is receive-only. It uses RadioLib's DIO1 interrupt notification and
returns the SX1262 to receive mode after processing each packet. It is
configured to:

- receive the LoRa APRS binary framing prefix (`<0xFF><0x01>`) and pass the
  remaining TNC2 packet to the APRS-IS forwarding logic;
- connect to Wi-Fi and retry after a disconnection;
- connect to the configured APRS-IS server, send its login and wait for a
  verified login response before forwarding;
- reject malformed TNC2 packets and packets with `NOGATE`, `RFONLY`,
  `TCPIP` or existing `qAR`/`qAO` path markers;
- suppress repeated packets held in a small in-memory duplicate cache for
  30 seconds; and
- add the `,qAR,<IGATE_CALL>` third-party path when forwarding to APRS-IS.

Serial diagnostics include radio initialisation and receive errors, received
packet RSSI/SNR, Wi-Fi/APRS-IS connection state, login status and forwarding
decisions.

This is a lightweight adaptation of the receive/reconnect approach used by
the CA2RXU LoRa APRS iGate project, not a complete import of CA2RXU. It does
not currently include CA2RXU's full configuration, filtering or packet
management features. The duplicate cache is volatile and is lost on reboot.
The sketch has not yet been verified on the physical ESP32/radio wiring, so
compile and test it with the actual board before relying on it.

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
