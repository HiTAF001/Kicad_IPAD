// Netloom - PCB design for iPad
// Copyright (C) 2026 Seyhan Labs. Licensed under the GNU GPL v3 or later.

import SwiftUI

@main
struct NetloomApp: App {
    @StateObject private var store = BoardStore()
    @StateObject private var licence = LicenseStore()

    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(store)
                .environmentObject(licence)
                .onOpenURL { url in
                    store.open(url: url)
                }
        }
    }
}
