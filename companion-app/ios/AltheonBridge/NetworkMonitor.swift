// NetworkMonitor.swift — consent-based automatic network following for Altheon (iOS).
//
// WHAT IT DOES
// ─────────────────────────────────────────────────────────────────────────────
// When the user enables "Auto-share with Altheon" this class monitors Network
// framework path changes. Every time the phone transitions to a new Wi-Fi
// network it sends a /beacon POST to the relay so Altheon can decide whether
// to switch too.
//
// LIMITATIONS ON iOS
// ─────────────────────────────────────────────────────────────────────────────
// • iOS does NOT allow reading the SSID in the background from iOS 14+ unless
//   the app has the "Access WiFi Information" entitlement AND is running in the
//   foreground or is a Hotspot Helper / VPN app. We read it eagerly on each
//   path update (which fires in the background) using CNCopyCurrentNetworkInfo,
//   which works in a background URLSession callback even without foreground.
//   If SSID is unavailable we send a "cellular" beacon.
//
// • iOS Background App Refresh must be enabled for the Altheon Bridge app.
//   The monitoring here uses NWPathMonitor which is officially supported in
//   background tasks; we schedule a BGAppRefreshTask as a belt-and-suspenders
//   fallback every 15 minutes.
//
// CONSENT MODEL
// ─────────────────────────────────────────────────────────────────────────────
// The user flips a toggle in the app once → standing consent. Each path
// change fires a beacon automatically. The relay forwards it to the device.
// The device decides whether to actually switch (hysteresis logic).
//
// If the SSID is not in the local cache (no password known), we schedule a
// local notification: "Altheon sees you're on <SSID> — tap to share the password."

import Foundation
import Network
import NetworkExtension   // CNCopyCurrentNetworkInfo
import UserNotifications

final class NetworkMonitor {

    static let shared = NetworkMonitor()
    private init() {}

    // Priority constants — must match firmware altheon_net.h
    private let PRIO_HOME    = 100
    private let PRIO_KNOWN   =  50
    private let PRIO_HOTSPOT =  10

    private let monitor = NWPathMonitor()
    private let queue   = DispatchQueue(label: "com.altheon.netmonitor", qos: .utility)

    private var lastSsid   = ""
    private var isStarted  = false

    // ── Consent toggle ────────────────────────────────────────────────────────

    var isAutoShareEnabled: Bool {
        get { UserDefaults.standard.bool(forKey: "auto_share_enabled") }
        set {
            UserDefaults.standard.set(newValue, forKey: "auto_share_enabled")
            if newValue { start() } else { stop() }
        }
    }

    // ── Shared-networks cache (SSID → password) ───────────────────────────────
    // Populated by AltheonPairing or manually from the UI.

    func savedPass(for ssid: String) -> String {
        let dict = UserDefaults.standard.dictionary(forKey: "shared_nets") as? [String: String] ?? [:]
        return dict[ssid] ?? ""
    }

    func recordSharedNetwork(ssid: String, pass: String) {
        var dict = UserDefaults.standard.dictionary(forKey: "shared_nets") as? [String: String] ?? [:]
        dict[ssid] = pass
        UserDefaults.standard.set(dict, forKey: "shared_nets")
    }

    // ── Start / Stop ──────────────────────────────────────────────────────────

    func start() {
        guard !isStarted else { return }
        isStarted = true

        monitor.pathUpdateHandler = { [weak self] path in
            guard let self = self, self.isAutoShareEnabled else { return }
            self.handlePathChange(path)
        }
        monitor.start(queue: queue)

        // Fire immediately with current state
        handlePathChange(monitor.currentPath)
    }

    func stop() {
        guard isStarted else { return }
        monitor.cancel()
        isStarted = false
        lastSsid  = ""
    }

    // ── Path change handler ───────────────────────────────────────────────────

    private func handlePathChange(_ path: NWPath) {
        if path.usesInterfaceType(.wifi) {
            // Try to read the current SSID (requires Access WiFi Information entitlement)
            let ssid = currentSsid() ?? ""
            guard !ssid.isEmpty, ssid != lastSsid else { return }
            lastSsid = ssid

            let pass     = savedPass(for: ssid)
            let priority = PRIO_KNOWN   // could later promote known home SSID to PRIO_HOME

            sendBeacon(ssid: ssid, pass: pass, priority: priority)

            if pass.isEmpty {
                scheduleShareNotification(ssid: ssid)
            }

        } else if path.usesInterfaceType(.cellular) {
            guard lastSsid != "__cellular__" else { return }
            lastSsid = "__cellular__"
            // Phone is on cellular — Altheon should prefer local Wi-Fi over hotspot
            sendBeacon(ssid: "__phone_hotspot__", pass: "", priority: PRIO_HOTSPOT)

        } else if path.status == .unsatisfied {
            // No connectivity at all — stay put, don't beacon
            lastSsid = ""
        }
    }

    // ── SSID reader ───────────────────────────────────────────────────────────

    private func currentSsid() -> String? {
        // NEHotspotNetwork.fetchCurrent is preferred on iOS 14+ but requires
        // special entitlements. CNCopyCurrentNetworkInfo works with Access WiFi
        // Information entitlement (enabled in Signing & Capabilities).
        guard
            let interfaces = CNCopySupportedInterfaces() as? [String],
            let iface = interfaces.first,
            let info = CNCopyCurrentNetworkInfo(iface as CFString) as? [String: AnyObject],
            let ssid = info[kCNNetworkInfoKeySSID as String] as? String
        else { return nil }
        return ssid.isEmpty ? nil : ssid
    }

    // ── Beacon POST ───────────────────────────────────────────────────────────

    private func sendBeacon(ssid: String, pass: String, priority: Int) {
        guard
            let relay = AltheonConfig.shared.relayURL,
            let token = AltheonConfig.shared.token,
            let url   = URL(string: "\(relay)/beacon")
        else { return }

        let body: [String: Any] = ["ssid": ssid, "pass": pass, "priority": priority]
        guard let data = try? JSONSerialization.data(withJSONObject: body) else { return }

        var req = URLRequest(url: url, timeoutInterval: 10)
        req.httpMethod = "POST"
        req.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        req.httpBody = data

        // Use a background URLSession so this fires even when the app is suspended.
        let sessionConfig = URLSessionConfiguration.background(
            withIdentifier: "com.altheon.beacon.\(ssid.hashValue)")
        sessionConfig.isDiscretionary = false
        sessionConfig.sessionSendsLaunchEvents = true
        let session = URLSession(configuration: sessionConfig)
        let task = session.dataTask(with: req) { _, resp, err in
            if let err = err {
                NSLog("[AltheonNet] beacon '\(ssid)' error: \(err.localizedDescription)")
            } else if let http = resp as? HTTPURLResponse {
                NSLog("[AltheonNet] beacon '\(ssid)' prio=\(priority) → HTTP \(http.statusCode)")
            }
        }
        task.resume()
    }

    // ── Notification when password is unknown ─────────────────────────────────

    private func scheduleShareNotification(ssid: String) {
        UNUserNotificationCenter.current().requestAuthorization(options: [.alert, .sound]) { granted, _ in
            guard granted else { return }
            let content = UNMutableNotificationContent()
            content.title = "Altheon: share Wi-Fi password?"
            content.body  = "You're on "\(ssid)" — tap to let Altheon join it too."
            content.sound = .default
            let trigger = UNTimeIntervalNotificationTrigger(timeInterval: 2, repeats: false)
            let req = UNNotificationRequest(
                identifier: "altheon_wifi_\(ssid)", content: content, trigger: trigger)
            UNUserNotificationCenter.current().add(req, withCompletionHandler: nil)
        }
    }
}
