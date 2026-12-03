import AppIntents
import Foundation

// More iOS automation via App Intents + the Shortcuts app.
//
// WHY THIS IS THE REAL UNLOCK ON iOS
// ----------------------------------
// An app cannot silently send an iMessage, SMS, WhatsApp message, or place a
// call on iOS. But the Shortcuts app's own "Send Message" and "Call" actions
// CAN run hands-free when a Shortcut runs them. So instead of the app trying to
// send, the app exposes Ultron's command queue as App Intents; a "Ultron
// Dispatcher" Shortcut pulls the next command and runs the native send/call
// action — genuinely without a per-message tap.
//
// Trigger the Dispatcher Shortcut with any unattended automation that fits:
// a time/alarm automation set to "Run Immediately", arriving home, a Focus
// change, NFC tag, or "Hey Siri, Ultron dispatch". Latency is bounded by how
// often it runs; a silent push from your relay can prompt a run.

@available(iOS 16.0, *)
struct NextUltronCommandIntent: AppIntent {
    static var title: LocalizedStringResource = "Next Ultron Command"
    static var description = IntentDescription(
        "Fetches the next queued command from Ultron as JSON for the Shortcut to act on.")

    @MainActor
    func perform() async throws -> some IntentResult & ReturnsValue<String> {
        guard UltronConfig.isLinked,
              let url = URL(string: "\(UltronConfig.relayBase)/commands/next") else {
            return .result(value: "{}")
        }
        var req = URLRequest(url: url)
        req.setValue(UltronConfig.authorizedHeader(), forHTTPHeaderField: "Authorization")
        let (data, _) = try await URLSession.shared.data(for: req)
        let json = String(data: data, encoding: .utf8) ?? "{}"
        return .result(value: json)   // e.g. {"id":"7","action":"send","channel":"whatsapp","to":"+39...","text":"..."}
    }
}

@available(iOS 16.0, *)
struct AckUltronCommandIntent: AppIntent {
    static var title: LocalizedStringResource = "Mark Ultron Command Done"
    static var description = IntentDescription("Acknowledge a command so it isn't repeated.")

    @Parameter(title: "Command ID") var commandId: String

    @MainActor
    func perform() async throws -> some IntentResult {
        guard UltronConfig.isLinked,
              let url = URL(string: "\(UltronConfig.relayBase)/commands/\(commandId)/ack") else {
            return .result()
        }
        var req = URLRequest(url: url); req.httpMethod = "POST"
        req.setValue(UltronConfig.authorizedHeader(), forHTTPHeaderField: "Authorization")
        _ = try? await URLSession.shared.data(for: req)
        return .result()
    }
}

// Makes the intents appear in Shortcuts and callable by voice ("Hey Siri...").
@available(iOS 16.0, *)
struct UltronShortcuts: AppShortcutsProvider {
    static var appShortcuts: [AppShortcut] {
        AppShortcut(intent: NextUltronCommandIntent(),
                    phrases: ["Ultron dispatch", "Get next \(.applicationName) command"],
                    shortTitle: "Ultron Dispatch",
                    systemImageName: "antenna.radiowaves.left.and.right")
        AppShortcut(intent: AckUltronCommandIntent(),
                    phrases: ["Mark \(.applicationName) command done"],
                    shortTitle: "Ultron Ack",
                    systemImageName: "checkmark.circle")
    }
}
