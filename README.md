# ESP8266 WiFi Repeater with OLED Display

A NodeMCU ESP8266-based Wi-Fi extender/repeater prototype with a 0.96-inch SSD1306 OLED status display. The sketch uses the ESP8266 Arduino core's NAT (NAPT) functionality to share an upstream Wi-Fi connection through a SoftAP and displays connection, client, signal and memory information.

## Hardware

- NodeMCU 1.0 / ESP8266
- 0.96-inch SSD1306 OLED, 128×64, I²C
- Upstream 2.4 GHz Wi-Fi router
- USB power supply suitable for the ESP8266 board

## OLED wiring

| OLED pin | NodeMCU |
|---|---|
| VCC | 3.3V |
| GND | GND |
| SDA | D2 (GPIO 4) |
| SCL | D1 (GPIO 5) |

The sketch uses an SSD1306 128×64 U8g2 hardware-I²C constructor.

## Software requirements

- Arduino IDE
- ESP8266 Arduino core version 3.0.0 or newer
- U8g2 library by olikraus
- ESP8266 core lwIP NAPT headers and support

## Arduino IDE settings

The source comments specify these settings:

- Board: NodeMCU 1.0 (ESP-12E Module)
- lwIP Variant: v2 Higher Bandwidth
- CPU Frequency: 160 MHz

Menu labels may vary by ESP8266 core version.

## Configure and upload

1. Open `ESP8266_WiFi_Repeater_OLED.ino` in Arduino IDE.
2. Edit `STA_SSID` and `STA_PASSWORD` to match your upstream router.
3. Set `AP_SSID` and `AP_PASSWORD` for the hotspot broadcast by the ESP8266. Use a password of at least 8 characters.
4. Install the U8g2 library and select the NodeMCU board and settings listed above.
5. Connect the OLED as shown and upload the sketch.
6. Open Serial Monitor at 115200 baud to view startup and connection messages.

**Do not commit real Wi-Fi passwords.** The values in the published sketch are placeholders. Keep local credentials out of public commits.

## OLED information

The display is designed to show the number of connected SoftAP clients, upstream/downstream proxy byte rates, upstream connection state, Wi-Fi channel, signal strength (RSSI), and free heap.

## Important implementation notes

- The sketch enables NAPT on the SoftAP interface and starts a DNS UDP listener/forwarder on port 53.
- The current speed counters are incremented only by packets handled in `forwardDNS()`. They are DNS-proxy byte rates, not a measurement of all traffic forwarded through NAT. The OLED labels in the original design describe general IN/OUT speed; interpret these values as DNS-proxy activity.
- The sketch's DNS forwarder sends requests to `DNS_UPSTREAM_1`. `DNS_UPSTREAM_2` is defined but is not currently used for fallback.
- The sketch has been uploaded as source but has not been compiled or tested on physical hardware as part of this repository update. Validate NAPT support, channel behaviour, DNS forwarding and actual internet connectivity in your own setup.
- An ESP8266 is a 2.4 GHz device with limited RAM and throughput; performance depends on signal strength, interference, connected-client count and firmware configuration.

## Repository contents

```text
SP8266-WiFi-Repeater/
├── ESP8266_WiFi_Repeater_OLED.ino
├── README.md
└── .gitignore
```

## Author

Narasimha Swamy
