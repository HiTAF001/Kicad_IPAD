// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import AuthenticationServices
import SwiftUI

/// Netloom Pro: status, the one-time purchase, restoring it, and the optional account (sign in
/// with an emailed code, Sign in with Apple, Google or GitHub; sign out; delete the account).
/// Shown only while `LicenseStore.featureEnabled` is on.
///
/// The app never grants a licence by itself and does not point to other ways of buying (App Review
/// guideline 3.1.1); a licence from elsewhere (a web sale, a gift, the student licence, a master
/// key) is only brought to this iPad by signing in.
struct ProSheet: View {
    @EnvironmentObject private var licence: LicenseStore
    @Environment(\.dismiss) private var dismiss
    @Environment(\.colorScheme) private var colorScheme
    @State private var email = ""
    @State private var code = ""
    @State private var confirmDelete = false

    var body: some View {
        NavigationStack {
            Form {
                statusSection
                storeSection
                accountSection
            }
            .navigationTitle("Netloom Pro")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Close") { dismiss() }
                }
            }
            .alert("Netloom Pro",
                   isPresented: Binding(get: { licence.errorMessage != nil || licence.notice != nil },
                                        set: { if !$0 { licence.errorMessage = nil; licence.notice = nil } })) {
                Button("OK", role: .cancel) {}
            } message: {
                Text(licence.errorMessage ?? licence.notice ?? "")
            }
            .confirmationDialog("Delete your Netloom account?", isPresented: $confirmDelete,
                                titleVisibility: .visible) {
                Button("Delete account", role: .destructive) {
                    Task { await licence.deleteAccount() }
                }

                Button("Cancel", role: .cancel) {}
            } message: {
                Text("Your email address and sessions are deleted from the licence server, with any licence that came through the account. App Store purchases are not affected.")
            }
            .task {
                await licence.refresh()
            }
        }
    }

    // MARK: - Status

    private var statusSection: some View {
        Section {
            HStack(spacing: 14) {
                Image(systemName: licence.isPro ? "checkmark.seal.fill" : "seal")
                    .font(.system(size: 34))
                    .foregroundStyle(licence.isPro ? Color.accentColor : Color.secondary)

                VStack(alignment: .leading, spacing: 4) {
                    Text(licence.isPro ? "Pro is active" as LocalizedStringKey : "Free plan")
                        .font(.headline)
                    Text(statusDetail)
                        .font(.subheadline)
                        .foregroundStyle(.secondary)
                }
            }
            .padding(.vertical, 4)
        }
    }

    private var statusDetail: String {
        if licence.purchased {
            return String(localized: "Bought on the App Store. Thank you!")
        }

        if let license = licence.license, licence.isPro {
            if license.plan == .master {
                return String(localized: "Every Netloom feature, for \(license.email)")
            }

            if license.plan == .student, let until = license.until {
                return String(localized: "Student licence until \(until.formatted(date: .long, time: .omitted))")
            }

            return String(localized: "Licence for \(license.email)")
        }

        return String(localized: "The KiCad-compatible core is free for everyone. Pro is a one-time purchase for the extras built on top of it.")
    }

    // MARK: - App Store

    private var storeSection: some View {
        Section {
            if licence.purchased {
                Label("Netloom Pro is yours for life on this Apple Account.", systemImage: "checkmark.circle")
            } else {
                Button {
                    Task { await licence.buy() }
                } label: {
                    HStack {
                        Text("Buy Netloom Pro")
                        Spacer()

                        if let product = licence.product {
                            Text(product.displayPrice)
                                .foregroundStyle(.secondary)
                        } else if !licence.storeLoaded {
                            ProgressView()
                        }
                    }
                }
                .disabled(licence.product == nil || licence.busy)
            }

            Button("Restore purchases") {
                Task { await licence.restore() }
            }
            .disabled(licence.busy)
        } header: {
            Text("App Store")
        } footer: {
            if licence.storeLoaded && licence.product == nil && !licence.purchased {
                Text("The App Store is not available right now.")
            } else {
                Text("One-time purchase, no subscription. It works on every iPad signed in with the same Apple Account, without a Netloom account.")
            }
        }
    }

    // MARK: - Account

    private var accountSection: some View {
        Section {
            if let license = licence.license {
                HStack {
                    Text("Email")
                    Spacer()
                    Text(license.email)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                        .truncationMode(.middle)
                }

                HStack {
                    Text("Licence")
                    Spacer()
                    Text(planName(license))
                        .foregroundStyle(.secondary)
                }

                Button("Refresh licence") {
                    Task { await licence.refresh(force: true) }
                }

                Button("Sign out") {
                    Task { await licence.signOut() }
                }

                Button("Delete account", role: .destructive) {
                    confirmDelete = true
                }
            } else if case .codeSent(let address) = licence.phase {
                Text("We sent a 6-digit code to \(address).")
                    .font(.subheadline)

                TextField("Code", text: $code)
                    .numberKeyboard(.numberPad)
                    .textContentType(.oneTimeCode)
                    .font(.title3.monospacedDigit())

                Button("Sign in") {
                    Task { await licence.signIn(code: code) }
                }
                .disabled(code.filter(\.isNumber).count != 6)

                Button("Use another address") {
                    code = ""
                    licence.phase = .idle
                }
            } else {
                if licence.showsAppleSignIn {
                    SignInWithAppleButton(.signIn) { request in
                        request.requestedScopes = [.email]
                        request.nonce = licence.appleRequestNonce()
                    } onCompletion: { result in
                        switch result {
                        case .success(let authorization):
                            let credential = authorization.credential as? ASAuthorizationAppleIDCredential
                            let token = credential?.identityToken.flatMap { String(data: $0, encoding: .utf8) }
                            let grant = credential?.authorizationCode.flatMap { String(data: $0, encoding: .utf8) }
                            Task { await licence.signInWithApple(identityToken: token, authorizationCode: grant) }
                        case .failure(let error):
                            licence.appleSignInFailed(error)
                        }
                    }
                    .signInWithAppleButtonStyle(colorScheme == .dark ? .white : .black)
                    .frame(height: 44)
                }

                ForEach(licence.webProviders) { provider in
                    Button {
                        Task { await licence.signIn(with: provider) }
                    } label: {
                        Label(provider == .google ? "Continue with Google" as LocalizedStringKey : "Continue with GitHub",
                              systemImage: "person.crop.circle")
                    }
                }

                TextField("Email address", text: $email)
                    .keyboardType(.emailAddress)
                    .textContentType(.emailAddress)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()

                Button("Send code") {
                    code = ""
                    Task { await licence.sendCode(to: email) }
                }
                .disabled(!email.contains("@"))
            }
        } header: {
            Text("Account")
        } footer: {
            if !licence.canSignIn {
                Text("Signing in is not available in this version yet.")
            } else if licence.signedIn {
                Text("Your email address is used only for your licence.")
            } else {
                Text("Have a Netloom licence or a student licence? Sign in with its email address to use it on this iPad. Buying Pro here needs no account.")
            }
        }
        .disabled(!licence.canSignIn || licence.busy)
    }

    private func planName(_ license: LicenseStore.License) -> String {
        switch license.plan {
        case .master:
            return String(localized: "Every feature (master key)")
        case .pro:
            return String(localized: "Pro (lifetime)")
        case .student:
            if let until = license.until, until > Date() {
                return String(localized: "Student until \(until.formatted(date: .abbreviated, time: .omitted))")
            }

            return String(localized: "Student licence ended")
        case .free:
            return String(localized: "Free")
        }
    }
}
