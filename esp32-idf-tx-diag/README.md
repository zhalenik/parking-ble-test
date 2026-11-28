# ESP32-C3 TX power sweep (45 s per stage)

Based on verified ESP-IDF/NimBLE power diagnostic commit 61709fa. Same BLE advertising payload (POWER-DIAG), interval 160 ms, CPU 40–80 MHz, automatic light sleep and modem sleep enabled from startup. No Wi-Fi. No parking UUID. Each stage stops advertising, sets TX power, restarts advertising and checks the controller's power readback. Readback is not an RF power measurement.

Default 9 stages: -12, -6, 0, +3, +6, +9, +12, +15, +18 dBm. Optional +20 dBm stage is enabled by setting TX_MAX_DBM=20 in platformio.ini only if permitted with the antenna gain and local EIRP limit. Lower the limit as necessary; +18 dBm with a 2 dBi antenna is about +20 dBm EIRP, excluding cable loss. Never transmit without a connected suitable 2.4 GHz antenna.

Each stage lasts 45 seconds including setup and LED flashes (number of flashes = stage number). Measure after the LED stops, preferably 10–35 s into the stage. At end advertising continues at 0 dBm. Reset to repeat.
Measure with USB unplugged at 3.3 V; use separate USB run for log at 115200 if needed. Keep phone, antenna orientation and distance constant. Record average RSSI over multiple new packets and mean current. For another distance, reset and repeat entire sweep.
Commands from repo root:
    pio run -d esp32-idf-tx-diag
    pio run -d esp32-idf-tx-diag -t upload --upload-port COM4
