# ESP-IDF NimBLE power diagnostic: 7 x 45 seconds

Independent experiment. Original parking firmware and Arduino diagnostic branches are unchanged.
ESP-IDF 5.5.3 via PlatformIO Espressif32 6.13.0. Main crystal configuration matches Espressif's nimble/power_save example for ESP32-C3 without 32 kHz crystal.
The diagnostic advertises POWER-DIAG, not the parking IDs. No Wi-Fi initialization.
The compiled configuration is checked at compile time. Modem sleep is enabled from BLE initialization; stages 6-7 add automatic light sleep and DFS. Stages 3-5 use fixed 80 MHz with no automatic light sleep.

| Stage | Mode |
|---|---|
| 1 | 160 MHz, no radio |
| 2 | 80 MHz, no radio |
| 3 | Modem sleep, BLE 160 ms |
| 4 | Modem sleep, BLE 500 ms |
| 5 | Modem sleep, BLE 1000 ms |
| 6 | Modem + auto light sleep / DFS, BLE 1000 ms |
| 7 | Modem + auto light sleep / DFS, BLE 160 ms |

From repository root:
    pio run -d esp32-idf-power-diag
    pio run -d esp32-idf-power-diag -t upload --upload-port COM4

USB serial JTAG at 115200 for a separate log run. Native USB can disconnect or prevent automatic light sleep when connected; measure with USB unplugged. Supply regulated 3.3 V through a meter; do not simultaneously power from USB. Reset once connected to start the cycle. LED flashes the stage number and goes off; record after at least 5 seconds. 45 seconds includes stage setup and flashes. Stage 7 remains active at the end.
If USB upload fails, manually enter ROM download mode with BOOT (GPIO9) held while resetting; release BOOT afterward. If the PM configuration is rejected or BLE initialization fails, the test aborts, rather than reporting false measurements.

Reference: https://github.com/espressif/esp-idf/tree/v5.5.3/examples/bluetooth/nimble/power_save
