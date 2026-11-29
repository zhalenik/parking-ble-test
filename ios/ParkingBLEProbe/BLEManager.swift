import Foundation
import Combine
import CoreBluetooth
import CoreLocation
import SwiftUI
import UIKit

/// Public beacons: no pairing, connection or stored peripheral identity.
/// Core Location wakes the app; Core Bluetooth scan is an independent diagnostic path.
final class BLEManager: NSObject, ObservableObject, CBCentralManagerDelegate, CLLocationManagerDelegate {
    static let shared = BLEManager()
    static let serviceUUID = CBUUID(string: "c6ec1c8d-e23a-4751-93f8-31d4d4a17b10")
    static let beaconUUID = UUID(uuidString: "F47D8F33-25FA-4DC8-92CB-8BE1199A6410")!
    private static let gateRegion = "parking-ibeacon-region-01"
    private static let officeRegion = "parking-ibeacon-office-01"
    private static let advKey = "pilot-public-adv-enabled"
    private static let beaconKey = "pilot-ibeacon-enabled"
    private static let restoreID = "parking-public-scan-v2"

    @Published private(set) var bluetoothStatus = "Bluetooth: инициализация"
    @Published private(set) var advStatus = "BLE Advertising выключен"
    @Published private(set) var beaconStatus = "iBeacon выключен"
    @Published private(set) var advEnabled: Bool
    @Published private(set) var beaconEnabled: Bool
    @Published private(set) var advDiscoveries = 0
    @Published private(set) var beaconEntries = 0
    @Published private(set) var officeEntries = 0
    @Published private(set) var lastRSSI: Int?
    @Published private(set) var recentEvents: [String] = []

    private let location = CLLocationManager()
    private var central: CBCentralManager!
    private var recentAdv = [String: Date]()

    private override init() {
        let defaults = UserDefaults.standard
        advEnabled = defaults.object(forKey: Self.advKey) == nil
            ? defaults.bool(forKey: "pilot-gatt-enabled")
            : defaults.bool(forKey: Self.advKey)
        beaconEnabled = defaults.bool(forKey: Self.beaconKey)
        super.init()
        defaults.removeObject(forKey: "pilot-last-gatt-peripheral-uuid")
        recentEvents = EventLog.shared.tail()
        location.delegate = self
        central = CBCentralManager(delegate: self, queue: .main, options: [
            CBCentralManagerOptionRestoreIdentifierKey: Self.restoreID,
            CBCentralManagerOptionShowPowerAlertKey: true
        ])
        log("PILOT_INIT_V3", details: "adv=\(advEnabled) ibeacon=\(beaconEnabled)")
        if beaconEnabled { configureRegions(prompt: false) }
    }

    func logExternal(_ event: String, details: String = "") { log(event, details: details) }
    private func log(_ event: String, rssi: Int? = nil, id: UUID? = nil, details: String = "") {
        let rendered = EventLog.shared.append(event: event, rssi: rssi, peripheral: id, details: details)
        recentEvents.insert(rendered, at: 0)
        if recentEvents.count > 50 { recentEvents.removeLast(recentEvents.count - 50) }
    }
    func mark() { log("MANUAL_MARK") }
    func resetLog() {
        EventLog.shared.reset()
        recentEvents = EventLog.shared.tail()
        log("CSV_RESET")
    }
    func recordScenePhase(_ phase: ScenePhase) {
        switch phase {
        case .active:
            log("APP_ACTIVE")
            if beaconEnabled { configureRegions(prompt: false) }
            ensureScan(reason: "foreground")
        case .inactive: log("APP_INACTIVE")
        case .background: log("APP_BACKGROUND")
        @unknown default: log("APP_UNKNOWN_PHASE")
        }
    }

    private func regions() -> [CLBeaconRegion] {
        [(Self.gateRegion, UInt16(1)), (Self.officeRegion, UInt16(2))].map { item in
            let r = CLBeaconRegion(uuid: Self.beaconUUID, major: 1, minor: item.1, identifier: item.0)
            r.notifyOnEntry = true
            r.notifyOnExit = true
            return r
        }
    }
    private func beaconId(_ region: CLRegion) -> String? {
        guard region.identifier == Self.gateRegion || region.identifier == Self.officeRegion else { return nil }
        let minor = region.identifier == Self.officeRegion ? 2 : 1
        return "ibeacon:\(Self.beaconUUID.uuidString):1:\(minor)"
    }
    func startBeaconMonitoring() {
        beaconEnabled = true
        UserDefaults.standard.set(true, forKey: Self.beaconKey)
        log("IBEACON_ENABLE")
        configureRegions(prompt: true)
    }
    func stopBeaconMonitoring() {
        beaconEnabled = false
        UserDefaults.standard.set(false, forKey: Self.beaconKey)
        for region in location.monitoredRegions where beaconId(region) != nil {
            location.stopMonitoring(for: region)
        }
        beaconStatus = "iBeacon выключен"
        log("IBEACON_STOP")
    }
    private func configureRegions(prompt: Bool) {
        guard beaconEnabled else { return }
        guard CLLocationManager.isMonitoringAvailable(for: CLBeaconRegion.self) else {
            beaconStatus = "Мониторинг iBeacon недоступен"
            log("IBEACON_UNAVAILABLE")
            return
        }
        guard location.authorizationStatus == .authorizedAlways else {
            beaconStatus = "Нужно разрешение геолокации «Всегда»"
            log("IBEACON_NEEDS_ALWAYS", details: "auth=\(location.authorizationStatus.rawValue)")
            if prompt { location.requestAlwaysAuthorization() }
            return
        }
        for r in regions() {
            if !location.monitoredRegions.contains(where: { $0.identifier == r.identifier }) {
                location.startMonitoring(for: r)
                log("IBEACON_MONITOR_START", details: beaconId(r) ?? "")
            }
        }
        beaconStatus = "Мониторинг ворот и офиса"
        log("IBEACON_MONITOR_STATUS", details: "authorized=\(location.authorizationStatus.rawValue) regions=\(location.monitoredRegions.count)")
    }
    func locationManagerDidChangeAuthorization(_ manager: CLLocationManager) {
        log("LOCATION_AUTH", details: "status=\(manager.authorizationStatus.rawValue)")
        if beaconEnabled { configureRegions(prompt: false) }
    }
    func locationManager(_ manager: CLLocationManager, didStartMonitoringFor region: CLRegion) {
        guard let id = beaconId(region) else { return }
        log("IBEACON_MONITOR_READY", details: id)
        manager.requestState(for: region)
    }
    func locationManager(_ manager: CLLocationManager, didDetermineState state: CLRegionState, for region: CLRegion) {
        guard let id = beaconId(region) else { return }
        let value: String
        switch state {
        case .inside: value = "INSIDE"
        case .outside: value = "OUTSIDE"
        case .unknown: value = "UNKNOWN"
        @unknown default: value = "UNKNOWN"
        }
        // Initial state is diagnostic only; it must not cause a gate request.
        log("IBEACON_STATE", details: "\(id) \(value)")
    }
    func locationManager(_ manager: CLLocationManager, didEnterRegion region: CLRegion) {
        guard beaconEnabled, let id = beaconId(region) else { return }
        if region.identifier == Self.officeRegion {
            officeEntries += 1
            log("OFFICE_ENTER", details: id)
        } else {
            beaconEntries += 1
            log("IBEACON_ENTER", details: id)
        }
        APIClient.shared.submit(source: "ibeacon", beaconId: id, event: "enter")
        // Fresh scan at the gate region boundary, not on office entry.
        if region.identifier == Self.gateRegion { ensureScan(reason: "gate_enter", restart: true) }
    }
    func locationManager(_ manager: CLLocationManager, didExitRegion region: CLRegion) {
        guard beaconEnabled, let id = beaconId(region) else { return }
        log(region.identifier == Self.officeRegion ? "OFFICE_EXIT" : "IBEACON_EXIT", details: id)
        if region.identifier == Self.gateRegion { ensureScan(reason: "gate_exit", restart: true) }
    }
    func locationManager(_ manager: CLLocationManager, monitoringDidFailFor region: CLRegion?, withError error: Error) {
        beaconStatus = "Ошибка мониторинга iBeacon"
        log("IBEACON_MONITOR_ERROR", details: "\(region?.identifier ?? "-") code=\((error as NSError).code)")
    }

    func startAdv() {
        advEnabled = true
        UserDefaults.standard.set(true, forKey: Self.advKey)
        log("ADV_ENABLE")
        ensureScan(reason: "enable")
    }
    func stopAdv() {
        advEnabled = false
        UserDefaults.standard.set(false, forKey: Self.advKey)
        if central.state == .poweredOn { central.stopScan() }
        advStatus = "BLE Advertising выключен"
        log("ADV_STOP")
    }
    func rescanAdv() { ensureScan(reason: "manual", restart: true) }
    private func ensureScan(reason: String, restart: Bool = false) {
        guard advEnabled, central != nil else { return }
        guard central.state == .poweredOn else {
            advStatus = "Ожидает Bluetooth"
            log("ADV_SCAN_WAIT", details: "\(reason) state=\(central.state.rawValue)")
            return
        }
        if central.isScanning && !restart {
            log("ADV_SCAN_ACTIVE", details: reason)
            return
        }
        if central.isScanning { central.stopScan() }
        // iOS coalesces duplicates in background regardless of options.
        central.scanForPeripherals(withServices: [Self.serviceUUID], options: nil)
        advStatus = "Поиск общедоступных меток"
        log("ADV_SCAN_START", details: reason)
    }
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        switch central.state {
        case .poweredOn: bluetoothStatus = "Bluetooth включён"
        case .poweredOff: bluetoothStatus = "Bluetooth выключен"
        case .unauthorized: bluetoothStatus = "Bluetooth не разрешён"
        case .unsupported: bluetoothStatus = "BLE не поддерживается"
        case .resetting: bluetoothStatus = "Bluetooth перезапускается"
        case .unknown: bluetoothStatus = "Bluetooth неизвестен"
        @unknown default: bluetoothStatus = "Bluetooth неизвестен"
        }
        log("BLE_STATE", details: bluetoothStatus)
        if central.state == .poweredOn { ensureScan(reason: "powered_on") }
    }
    func centralManager(_ central: CBCentralManager, willRestoreState state: [String: Any]) {
        let restored = state[CBCentralManagerRestoredStatePeripheralsKey] as? [CBPeripheral] ?? []
        let services = state[CBCentralManagerRestoredStateScanServicesKey] as? [CBUUID] ?? []
        log("ADV_STATE_RESTORED", details: "peripherals=\(restored.count) services=\(services)")
        if central.state == .poweredOn {
            for p in restored { central.cancelPeripheralConnection(p) }
            if advEnabled { ensureScan(reason: "restore") }
            else { central.stopScan() }
        }
    }
    func centralManager(_ central: CBCentralManager, didDiscover found: CBPeripheral,
                        advertisementData: [String: Any], rssi RSSI: NSNumber) {
        guard advEnabled else { return }
        guard let data = advertisementData[CBAdvertisementDataManufacturerDataKey] as? Data else {
            log("ADV_IGNORED", rssi: RSSI.intValue, id: found.identifier, details: "no manufacturer data")
            return
        }
        let b = [UInt8](data)
        guard b.count == 8, Array(b.prefix(4)) == [0xff, 0xff, 0x50, 0x01] else {
            log("ADV_IGNORED", rssi: RSSI.intValue, id: found.identifier, details: "other protocol")
            return
        }
        let number = b.dropFirst(4).reduce(UInt32(0)) { ($0 << 8) | UInt32($1) }
        guard number > 0 else { return }
        let id = String(format: "adv:parking-%02u", number)
        advDiscoveries += 1
        lastRSSI = RSSI.intValue
        advStatus = "Обнаружен: \(id)"
        log("ADV_DISCOVERED", rssi: RSSI.intValue, id: found.identifier, details: id)
        // Short packet-level suppression, by logical ID, never by peripheral UUID.
        let now = Date()
        recentAdv = recentAdv.filter { now.timeIntervalSince($0.value) < 5 }
        guard recentAdv[id] == nil else { return }
        recentAdv[id] = now
        APIClient.shared.submit(source: "adv", beaconId: id, event: "discovered")
    }
}
