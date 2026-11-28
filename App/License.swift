// Netloom - PCB design for iPad
// Copyright (C) 2026 Seyhan Labs. Licensed under the GNU GPL v3 or later.

import CryptoKit
import Foundation
import Security
import StoreKit
import UIKit

/// Netloom Pro and the optional account.
///
/// Pro comes from the one-time in-app purchase (StoreKit 2, no account needed) or from a licence
/// issued by the Netloom licence server (server/license): a web sale, a gift or the student
/// licence. Signing in with an emailed code only brings such a licence to this device; it never
/// grants anything by itself. The server signs the licence with Ed25519 and the app checks it
/// offline against the public keys in Info.plist (NetloomLicensePublicKeys), so Pro keeps working
/// without a network until the token expires (60 days; refreshed whenever the app is online).
///
/// The store and sign-in screens stay hidden (`featureEnabled` false) until there is a real Pro
/// feature: App Review rejects an in-app purchase that unlocks nothing. Info.plist
/// NetloomProEnabled turns them on; the launch argument `-NetloomPro YES` does too (CI screenshots).
@MainActor
final class LicenseStore: ObservableObject {
    static let proProductID = "com.seyhanlabs.netloom.pro"

    enum Plan: String {
        case free, student, pro
    }

    /// What a verified licence token says.
    struct License: Equatable {
        let email: String
        let plan: Plan
        /// end of a student licence
        let until: Date?
        /// expiry of the token itself
        let expires: Date
    }

    enum SignInPhase: Equatable {
        case idle
        case codeSent(email: String)
    }

    @Published private(set) var product: Product?
    @Published private(set) var storeLoaded = false
    @Published private(set) var purchased = false
    @Published private(set) var license: License?
    @Published private(set) var busy = false
    @Published var phase: SignInPhase = .idle
    @Published var errorMessage: String?
    @Published var notice: String?

    let featureEnabled: Bool
    let serverURL: URL?
    private let publicKeys: [Curve25519.Signing.PublicKey]
    private let keychain = KeychainStrings(service: "com.seyhanlabs.netloom.license")
    private var started = false
    /// App Store transaction listener; lives as long as the app (the store is never released)
    private var updates: Task<Void, Never>?
    private var lastRefresh: Date?

    init(bundle: Bundle = .main, defaults: UserDefaults = .standard) {
        featureEnabled = (bundle.object(forInfoDictionaryKey: "NetloomProEnabled") as? Bool ?? false)
            || defaults.bool(forKey: "NetloomPro")

        if let text = bundle.object(forInfoDictionaryKey: "NetloomLicenseServer") as? String,
           let url = URL(string: text.trimmingCharacters(in: .whitespaces)), url.scheme == "https", url.host != nil {
            serverURL = url
        } else {
            serverURL = nil
        }

        let keys = bundle.object(forInfoDictionaryKey: "NetloomLicensePublicKeys") as? [String] ?? []
        publicKeys = keys.compactMap { text in
            LicenseStore.base64URLDecode(text).flatMap { try? Curve25519.Signing.PublicKey(rawRepresentation: $0) }
        }

        // Keychain items outlive the app; a fresh install starts signed out
        if !defaults.bool(forKey: "NetloomLicenseInstalled") {
            keychain.remove("session")
            keychain.remove("license")
            defaults.set(true, forKey: "NetloomLicenseInstalled")
        }
    }

    /// Signing in needs a server and at least one key to check its licences with.
    var canSignIn: Bool {
        serverURL != nil && !publicKeys.isEmpty
    }

    var signedIn: Bool {
        license != nil
    }

    /// Pro from either source; a student licence counts while it lasts.
    var isPro: Bool {
        if purchased {
            return true
        }

        guard let license, license.expires > Date() else { return false }

        if license.plan == .student, let until = license.until {
            return until > Date()
        }

        return license.plan != .free
    }

    /// Starts the App Store listener and loads the product and the stored licence. Does nothing
    /// while the Pro screens are switched off.
    func start() {
        guard featureEnabled, !started else { return }

        started = true

        if let token = keychain.get("license") {
            license = verify(token)
        }

        updates = Task { [weak self] in
            for await result in Transaction.updates {
                if case .verified(let transaction) = result {
                    await transaction.finish()
                }

                await self?.updateEntitlements()
            }
        }

        Task {
            await loadProduct()
            await updateEntitlements()
            await refresh()
        }
    }

    // MARK: - App Store

    private func loadProduct() async {
        do {
            product = try await Product.products(for: [Self.proProductID]).first
        } catch {
            product = nil
        }

        storeLoaded = true
    }

    func updateEntitlements() async {
        var owned = false

        for await result in Transaction.currentEntitlements {
            if case .verified(let transaction) = result, transaction.productID == Self.proProductID,
               transaction.revocationDate == nil {
                owned = true
            }
        }

        purchased = owned
    }

    func buy() async {
        guard let product, !busy else { return }

        busy = true
        defer { busy = false }

        do {
            switch try await product.purchase() {
            case .success(let verification):
                if case .verified(let transaction) = verification {
                    await transaction.finish()
                    await updateEntitlements()
                } else {
                    errorMessage = String(localized: "The App Store could not verify the purchase.")
                }

            case .pending:
                notice = String(localized: "The purchase is waiting for approval.")

            case .userCancelled:
                break

            @unknown default:
                break
            }
        } catch {
            errorMessage = error.localizedDescription
        }
    }

    func restore() async {
        guard !busy else { return }

        busy = true
        defer { busy = false }

        do {
            try await AppStore.sync()
        } catch StoreKitError.userCancelled {
            return
        } catch {
            errorMessage = error.localizedDescription
            return
        }

        await updateEntitlements()

        if !purchased {
            notice = String(localized: "No Netloom Pro purchase was found for this Apple Account.")
        }
    }

    // MARK: - Account

    func sendCode(to address: String) async {
        let email = address.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()

        guard canSignIn, !email.isEmpty, !busy else { return }

        busy = true
        defer { busy = false }

        do {
            _ = try await post("v1/auth/start", body: ["email": email, "lang": Self.mailLanguage])
            phase = .codeSent(email: email)
        } catch {
            errorMessage = message(for: error)
        }
    }

    func signIn(code: String) async {
        guard case .codeSent(let email) = phase, !busy else { return }

        busy = true
        defer { busy = false }

        do {
            let digits = code.filter(\.isNumber)
            let json = try await post("v1/auth/verify",
                                      body: ["email": email, "code": digits, "device": UIDevice.current.model])

            guard let session = json["session"] as? String, let token = json["license"] as? String,
                  let verified = verify(token) else {
                throw ServerError(code: "bad_license", status: 0)
            }

            keychain.set(session, for: "session")
            keychain.set(token, for: "license")
            license = verified
            lastRefresh = Date()
            phase = .idle
        } catch let error as ServerError where error.code == "code_expired" || error.code == "too_many_attempts" {
            phase = .idle
            errorMessage = message(for: error)
        } catch {
            errorMessage = message(for: error)
        }
    }

    /// Fetches a fresh licence (new plan, later expiry). Offline it keeps the stored one.
    func refresh(force: Bool = false) async {
        guard canSignIn, let session = keychain.get("session") else { return }

        if !force, let lastRefresh, Date().timeIntervalSince(lastRefresh) < 3600 {
            return
        }

        do {
            let json = try await post("v1/license/refresh", body: [:], session: session)

            if let token = json["license"] as? String, let verified = verify(token) {
                keychain.set(token, for: "license")
                license = verified
                lastRefresh = Date()
            }
        } catch let error as ServerError where error.status == 401 {
            clearAccount()   // signed out or deleted elsewhere
        } catch {
            if force {
                errorMessage = message(for: error)
            }
        }
    }

    func signOut() async {
        if let session = keychain.get("session") {
            _ = try? await post("v1/account/logout", body: [:], session: session)
        }

        clearAccount()
    }

    /// App Review guideline 5.1.1(v): the account can be deleted from inside the app.
    func deleteAccount() async {
        guard let session = keychain.get("session"), !busy else { return }

        busy = true
        defer { busy = false }

        do {
            _ = try await post("v1/account/delete", body: [:], session: session)
            clearAccount()
            notice = String(localized: "Your account was deleted.")
        } catch let error as ServerError where error.status == 401 {
            clearAccount()
            errorMessage = String(localized: "The session has ended. Sign in again to delete the account.")
        } catch {
            errorMessage = message(for: error)
        }
    }

    private func clearAccount() {
        keychain.remove("session")
        keychain.remove("license")
        license = nil
        lastRefresh = nil
        phase = .idle
    }

    // MARK: - Licence tokens

    /// Checks a licence token (JWT, EdDSA) against the embedded public keys; nil if it is forged,
    /// not ours or expired.
    func verify(_ token: String) -> License? {
        let parts = token.split(separator: ".", omittingEmptySubsequences: false)

        guard parts.count == 3,
              let headerData = Self.base64URLDecode(parts[0]),
              let payloadData = Self.base64URLDecode(parts[1]),
              let signature = Self.base64URLDecode(parts[2]),
              let header = (try? JSONSerialization.jsonObject(with: headerData)) as? [String: Any],
              header["alg"] as? String == "EdDSA",
              let claims = (try? JSONSerialization.jsonObject(with: payloadData)) as? [String: Any] else {
            return nil
        }

        let signed = Data("\(parts[0]).\(parts[1])".utf8)

        guard publicKeys.contains(where: { $0.isValidSignature(signature, for: signed) }) else { return nil }

        guard claims["iss"] as? String == "netloom-license",
              let email = claims["email"] as? String,
              let plan = (claims["plan"] as? String).flatMap(Plan.init(rawValue:)),
              let exp = claims["exp"] as? NSNumber else {
            return nil
        }

        let expires = Date(timeIntervalSince1970: exp.doubleValue)

        guard expires > Date() else { return nil }

        let until = (claims["until"] as? NSNumber).map { Date(timeIntervalSince1970: $0.doubleValue) }
        return License(email: email, plan: plan, until: until, expires: expires)
    }

    static func base64URLDecode<S: StringProtocol>(_ text: S) -> Data? {
        var normal = text.replacingOccurrences(of: "-", with: "+").replacingOccurrences(of: "_", with: "/")

        while normal.count % 4 != 0 {
            normal += "="
        }

        return Data(base64Encoded: normal)
    }

    // MARK: - Server

    private struct ServerError: Error {
        let code: String
        let status: Int
        var retryAfter: Int?
        var attemptsLeft: Int?
    }

    /// The language of the code email: Turkish or English.
    private static var mailLanguage: String {
        Locale.preferredLanguages.first?.lowercased().hasPrefix("tr") == true ? "tr" : "en"
    }

    private func post(_ path: String, body: [String: Any], session: String? = nil) async throws -> [String: Any] {
        guard let serverURL else { throw ServerError(code: "not_configured", status: 0) }

        var request = URLRequest(url: serverURL.appendingPathComponent(path))
        request.httpMethod = "POST"
        request.timeoutInterval = 20
        request.setValue("application/json", forHTTPHeaderField: "Content-Type")

        if let session {
            request.setValue("Bearer \(session)", forHTTPHeaderField: "Authorization")
        }

        request.httpBody = try JSONSerialization.data(withJSONObject: body)

        let (data, response) = try await URLSession.shared.data(for: request)
        let json = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] ?? [:]
        let status = (response as? HTTPURLResponse)?.statusCode ?? 0

        guard (200..<300).contains(status) else {
            throw ServerError(code: json["error"] as? String ?? "http_\(status)", status: status,
                              retryAfter: (json["retry_after"] as? NSNumber)?.intValue,
                              attemptsLeft: (json["attempts_left"] as? NSNumber)?.intValue)
        }

        return json
    }

    private func message(for error: Error) -> String {
        guard let error = error as? ServerError else {
            return String(localized: "The licence server could not be reached. Check the connection and try again.")
        }

        switch error.code {
        case "invalid_email":
            return String(localized: "That does not look like an email address.")
        case "cooldown":
            return String(localized: "Wait \(Int(error.retryAfter ?? 60)) seconds before asking for a new code.")
        case "rate_limited":
            return String(localized: "Too many requests. Try again a little later.")
        case "invalid_code":
            if let left = error.attemptsLeft {
                return String(localized: "Wrong code. Tries left: \(Int(left)).")
            }

            return String(localized: "Wrong code.")
        case "code_expired":
            return String(localized: "The code has expired. Ask for a new one.")
        case "too_many_attempts":
            return String(localized: "Too many wrong tries. Ask for a new code.")
        case "mail_failed", "mail_unavailable":
            return String(localized: "The email could not be sent. Try again a little later.")
        default:
            return String(localized: "The licence server could not complete the request. Try again later.")
        }
    }
}

/// Strings in the keychain (generic passwords), kept on this device only.
struct KeychainStrings {
    let service: String

    private func query(_ account: String) -> [String: Any] {
        [kSecClass as String: kSecClassGenericPassword,
         kSecAttrService as String: service,
         kSecAttrAccount as String: account]
    }

    func get(_ account: String) -> String? {
        var q = query(account)
        q[kSecReturnData as String] = true
        q[kSecMatchLimit as String] = kSecMatchLimitOne
        var item: CFTypeRef?

        guard SecItemCopyMatching(q as CFDictionary, &item) == errSecSuccess, let data = item as? Data else {
            return nil
        }

        return String(data: data, encoding: .utf8)
    }

    func set(_ value: String, for account: String) {
        remove(account)
        var q = query(account)
        q[kSecValueData as String] = Data(value.utf8)
        q[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        SecItemAdd(q as CFDictionary, nil)
    }

    func remove(_ account: String) {
        SecItemDelete(query(account) as CFDictionary)
    }
}
