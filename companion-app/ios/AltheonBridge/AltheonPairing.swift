import Foundation
import UserNotifications

// One-tap linking. Altheon shows a pairing code (on the 480x480 panel) and a
// relay URL; the user enters/scans them once. The app registers with the relay,
// receives a device token, stores it in the Keychain, reports what it can do,
// and marks itself linked — after which Altheon is automatically authorized to
// send this phone commands. No manual token copying.
@MainActor
final class Pairing: ObservableObject {
    @Published var status: String = AltheonConfig.isLinked ? "Linked to Altheon" : "Not linked"
    @Published var busy = false

    struct PairResponse: Codable { let token: String }

    func link(relay: String, code: String) async {
        busy = true; defer { busy = false }
        AltheonConfig.relayBase = relay.trimmingCharacters(in: .whitespaces)

        // 1) Ask for the permission that lets Altheon wake us (silent push).
        let granted = (try? await UNUserNotificationCenter.current()
            .requestAuthorization(options: [.alert, .sound, .badge])) ?? false

        // 2) Register this device with the relay using the pairing code.
        guard let url = URL(string: "\(AltheonConfig.relayBase)/pair") else {
            status = "Bad relay URL"; return
        }
        var req = URLRequest(url: url); req.httpMethod = "POST"
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        let body: [String: Any] = [
            "code": code,
            "device_id": AltheonConfig.deviceId,
            "platform": "ios",
            "capabilities": capabilities(pushGranted: granted),
        ]
        req.httpBody = try? JSONSerialization.data(withJSONObject: body)

        do {
            let (data, resp) = try await URLSession.shared.data(for: req)
            guard (resp as? HTTPURLResponse)?.statusCode == 200,
                  let pr = try? JSONDecoder().decode(PairResponse.self, from: data) else {
                status = "Pairing failed — check the code"; return
            }
            // 3) Store the token securely; from now Altheon is authorized.
            AltheonConfig.token = pr.token
            AltheonConfig.isLinked = true
            status = "Linked to Altheon ✓"
        } catch {
            status = "Network error: \(error.localizedDescription)"
        }
    }

    // Tell Altheon what this phone can do, so it only sends supported commands.
    private func capabilities(pushGranted: Bool) -> [String: Any] {
        [
            "push": pushGranted,
            // On iOS, hands-free sending/calling runs through the Shortcuts
            // automation (Send Message / Call actions). The app reports that
            // path so Altheon knows iOS is "automation-assisted", not silent.
            "send": ["imessage", "sms", "whatsapp", "instagram"],
            "call": ["cellular", "whatsapp"],
            "inbound_relay": false,   // iOS can't read other apps' notifications
            "mechanism": "shortcuts_automation",
        ]
    }

    // Register the APNs push token so the relay can wake the Dispatcher promptly.
    func registerPushToken(_ deviceToken: Data) async {
        guard AltheonConfig.isLinked,
              let url = URL(string: "\(AltheonConfig.relayBase)/push-token") else { return }
        let hex = deviceToken.map { String(format: "%02x", $0) }.joined()
        var req = URLRequest(url: url); req.httpMethod = "POST"
        req.setValue(AltheonConfig.authorizedHeader(), forHTTPHeaderField: "Authorization")
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        req.httpBody = try? JSONSerialization.data(withJSONObject:
            ["device_id": AltheonConfig.deviceId, "apns": hex])
        _ = try? await URLSession.shared.data(for: req)
    }

    func unlink() {
        AltheonConfig.token = nil
        AltheonConfig.isLinked = false
        status = "Not linked"
    }
}
