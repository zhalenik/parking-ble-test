# Parking BLE beacons, ESP-IDF + NimBLE

Two standalone projects preserve the previous Arduino firmware and the iOS/server protocol.
- esp32-idf-ibeacon: 100 ms nonconnectable iBeacon, UUID F47D8F33-25FA-4DC8-92CB-8BE1199A6410, Major=1, Minor=1. Measured power field -50 dBm is provisional based on the external antenna test; calibrate per installation.
- esp32-idf-gatt: 1285 ms connectable advertising, service c6ec1c8d-e23a-4751-93f8-31d4d4a17b10, read characteristic c6ec1c8d-e23a-4751-93f8-31d4d4a17b11, value gatt:parking-01. Public identity preferred, no pairing required. Restarts advertising after disconnect. Connection timing is negotiated by the central; advertising interval is not connection interval.
- Both: +12 dBm advertising, default link power +12 dBm (also explicitly requested per GATT connection), modem sleep, auto light sleep, CPU 40–80 MHz, no Wi-Fi initialization, LED off. Check antenna gain / local EIRP requirements.
- GATT uses fixed 1285 ms from startup to satisfy the requested long interval. Apple suggests a 20 ms fast advertising phase at first; if discovery in background is slow, reduce to 546.25 ms (874 units) or add a fast initial phase. iBeacon uses Apple's fixed 100 ms specification.
- Change BEACON_TX_POWER and BEACON_ADV_UNITS in platformio.ini; 1 unit = 0.625 ms.
- Build and upload from repo root:
    pio run -d esp32-idf-ibeacon -t upload --upload-port COM4
    pio run -d esp32-idf-gatt -t upload --upload-port COM4
- If USB port vanishes due to light sleep, enter ROM download manually (hold BOOT while resetting).
- Measure at 3.3 V with USB disconnected. Check iBeacon enter/exit, GATT discovery/read/disconnect/reconnect, iOS background after long idle, current in both GATT advertising and connected states. If GATT cached service or peripheral ID fails after firmware change, use Forget Device once. RSSI alone is not a calibrated distance estimate.
- Previous firmware remains on main at 58bfa81.
