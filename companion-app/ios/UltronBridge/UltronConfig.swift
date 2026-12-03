import Foundation
import Security

// Central config for the iOS bridge, shared by the app and the App Intents.
// The token is stored in the Keychain; the rest in UserDefaults. After pairing,
// `isLinked` is true and Ultron is authorized to drive this phone.
enum UltronConfig {
    static var relayBase: String {
        get { UserDefaults.standard.string(forKey: "ultron.relay") ?? "" }
        set { UserDefaults.standard.set(newValue, forKey: "ultron.relay") }
    }
    static var deviceId: String {
        if let v = UserDefaults.standard.string(forKey: "ultron.device") { return v }
        let v = UUID().uuidString
        UserDefaults.standard.set(v, forKey: "ultron.device")
        return v
    }
    static var isLinked: Bool {
        get { UserDefaults.standard.bool(forKey: "ultron.linked") }
        set { UserDefaults.standard.set(newValue, forKey: "ultron.linked") }
    }
    static var token: String? {
        get { Keychain.read("ultron.token") }
        set { if let v = newValue { Keychain.set("ultron.token", v) } else { Keychain.delete("ultron.token") } }
    }
    static func authorizedHeader() -> String { "Bearer \(token ?? "")" }
}

enum Keychain {
    static func set(_ key: String, _ value: String) {
        let data = Data(value.utf8)
        let q: [String: Any] = [kSecClass as String: kSecClassGenericPassword,
                                kSecAttrAccount as String: key]
        SecItemDelete(q as CFDictionary)
        var add = q; add[kSecValueData as String] = data
        SecItemAdd(add as CFDictionary, nil)
    }
    static func read(_ key: String) -> String? {
        let q: [String: Any] = [kSecClass as String: kSecClassGenericPassword,
                                kSecAttrAccount as String: key,
                                kSecReturnData as String: true,
                                kSecMatchLimit as String: kSecMatchLimitOne]
        var out: AnyObject?
        guard SecItemCopyMatching(q as CFDictionary, &out) == errSecSuccess,
              let d = out as? Data else { return nil }
        return String(data: d, encoding: .utf8)
    }
    static func delete(_ key: String) {
        SecItemDelete([kSecClass as String: kSecClassGenericPassword,
                       kSecAttrAccount as String: key] as CFDictionary)
    }
}
