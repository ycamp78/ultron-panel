import SwiftUI
import UIKit

// Ultron Bridge for iOS.
//
// IMPORTANT — iOS is far more sandboxed than Android:
//  * An app CANNOT run a background HTTP server, auto-tap other apps, or read
//    other apps' notifications. So the iOS bridge works by POLLING Ultron for
//    pending commands and OPENING the target app pre-filled via its URL scheme.
//    The user taps the final Send/Call (iOS gives no way around this).
//  * Cellular calls: `tel://` opens the dialer; the user confirms.
//  * WhatsApp/Instagram: their URL schemes open a pre-filled chat/profile.
//  * Incoming-message relay (Android's notification listener) is NOT possible
//    on iOS. Use Shortcuts "personal automations" for limited inbound triggers.
//
// Architecture: the app polls GET <relay>/commands (when foregrounded, on
// background-refresh, or woken by a push), then dispatches each via URL scheme.

@main
struct UltronBridgeApp: App {
    var body: some Scene { WindowGroup { ContentView() } }
}

struct Command: Codable {
    let action: String      // "send" | "call"
    let channel: String     // "whatsapp" | "instagram" | "cellular" | "sms"
    let to: String
    let text: String?
}

final class Bridge: ObservableObject {
    @Published var log: [String] = []

    func poll() {
        guard UltronConfig.isLinked,
              let url = URL(string: "\(UltronConfig.relayBase)/commands") else { return }
        var req = URLRequest(url: url)
        req.setValue(UltronConfig.authorizedHeader(), forHTTPHeaderField: "Authorization")
        URLSession.shared.dataTask(with: req) { data, _, _ in
            guard let data = data,
                  let cmds = try? JSONDecoder().decode([Command].self, from: data) else { return }
            DispatchQueue.main.async { cmds.forEach { self.dispatch($0) } }
        }.resume()
    }

    // Share a Wi-Fi network with Ultron. iOS does not let an app read saved
    // Wi-Fi passwords, so the user enters it here (once). Ultron then auto-joins.
    func shareWifi(ssid: String, pass: String, done: @escaping (Bool) -> Void) {
        guard UltronConfig.isLinked, let url = URL(string: "\(UltronConfig.relayBase)/wifi") else { done(false); return }
        var req = URLRequest(url: url); req.httpMethod = "POST"
        req.setValue(UltronConfig.authorizedHeader(), forHTTPHeaderField: "Authorization")
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        req.httpBody = try? JSONSerialization.data(withJSONObject: ["ssid": ssid, "pass": pass])
        URLSession.shared.dataTask(with: req) { _, resp, _ in
            done((resp as? HTTPURLResponse)?.statusCode == 200)
        }.resume()
    }

    func dispatch(_ c: Command) {
        let urlStr: String?
        switch c.channel {
        case "cellular": urlStr = c.action == "call" ? "tel://\(c.to)" : "sms:\(c.to)&body=\(enc(c.text))"
        case "sms":      urlStr = "sms:\(c.to)&body=\(enc(c.text))"
        case "whatsapp": urlStr = "whatsapp://send?phone=\(c.to.replacingOccurrences(of: "+", with: ""))&text=\(enc(c.text))"
        case "instagram":urlStr = "instagram://user?username=\(c.to)"
        default: urlStr = nil
        }
        guard let s = urlStr, let url = URL(string: s) else { log.append("bad command"); return }
        UIApplication.shared.open(url) { ok in
            self.log.append("\(c.action) \(c.channel) -> \(c.to): \(ok ? "opened" : "failed")")
        }
    }

    private func enc(_ s: String?) -> String {
        (s ?? "").addingPercentEncoding(withAllowedCharacters: .urlQueryAllowed) ?? ""
    }
}

struct ContentView: View {
    @StateObject private var bridge = Bridge()
    @StateObject private var pairing = Pairing()
    @State private var relay = UltronConfig.relayBase
    @State private var code = ""
    @State private var wifiSsid = ""
    @State private var wifiPass = ""
    @State private var timer: Timer?

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            Text("Ultron Bridge").font(.largeTitle).bold()

            if !UltronConfig.isLinked {
                // One-tap linking. Ultron shows the relay URL + a pairing code
                // on its screen; enter them once and Ultron is authorized.
                Text("Link this phone to Ultron").font(.headline)
                TextField("Relay URL (shown on Ultron)", text: $relay)
                    .textFieldStyle(.roundedBorder).autocapitalization(.none)
                TextField("Pairing code", text: $code)
                    .textFieldStyle(.roundedBorder).autocapitalization(.allCharacters)
                Button {
                    Task { await pairing.link(relay: relay, code: code) }
                } label: {
                    HStack { if pairing.busy { ProgressView() }; Text("Grant access to Ultron") }
                }.buttonStyle(.borderedProminent).disabled(pairing.busy)
                Text("Granting access registers this phone with Ultron automatically — "
                     + "no tokens to copy.").font(.footnote).foregroundColor(.secondary)
            } else {
                Text("Ultron has access to this phone.").foregroundColor(.green)
                Text("Set up the ‘Ultron Dispatcher’ Shortcut automation for hands-free "
                     + "messaging/calls (see README).").font(.footnote).foregroundColor(.secondary)
                Button("Poll now") { bridge.poll() }.buttonStyle(.bordered)

                Divider()
                Text("Share Wi-Fi with Ultron").font(.headline)
                TextField("Network name", text: $wifiSsid).textFieldStyle(.roundedBorder)
                SecureField("Wi-Fi password", text: $wifiPass).textFieldStyle(.roundedBorder)
                Text("iOS can't read saved Wi-Fi passwords — enter it once.")
                    .font(.caption2).foregroundColor(.secondary)
                Button("Share this Wi-Fi") {
                    // Cache the password for future auto-beacons on this SSID
                    NetworkMonitor.shared.recordSharedNetwork(ssid: wifiSsid, pass: wifiPass)
                    bridge.shareWifi(ssid: wifiSsid, pass: wifiPass) { _ in }
                }.buttonStyle(.bordered)

                Divider()
                // Auto-follow toggle
                Toggle(isOn: Binding(
                    get: { NetworkMonitor.shared.isAutoShareEnabled },
                    set: { NetworkMonitor.shared.isAutoShareEnabled = $0 }
                )) {
                    VStack(alignment: .leading) {
                        Text("Auto-follow: Ultron switches when you do").font(.headline)
                        Text("Ultron will join any saved network your phone connects to.")
                            .font(.caption).foregroundColor(.secondary)
                    }
                }

                Button("Unlink", role: .destructive) { pairing.unlink() }
            }

            Text(pairing.status).font(.caption).foregroundColor(.secondary)
            Divider()
            ForEach(bridge.log.reversed(), id: \.self) { Text($0).font(.caption.monospaced()) }
            Spacer()
        }
        .padding()
        .onAppear {
            timer = Timer.scheduledTimer(withTimeInterval: 5, repeats: true) { _ in
                if UltronConfig.isLinked { bridge.poll() }
            }
            // Resume monitoring if consent was previously given
            if NetworkMonitor.shared.isAutoShareEnabled {
                NetworkMonitor.shared.start()
            }
        }
        .onDisappear { timer?.invalidate() }
    }
}
