// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import SwiftUI

@main
struct NetloomApp: App {
    @StateObject private var store = BoardStore()
    @StateObject private var licence = LicenseStore()
    @StateObject private var locations = LocationStore()

    init() {
        TouchDebug.start()
    }

    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(store)
                .environmentObject(licence)
                .environmentObject(locations)
                .onOpenURL { url in
                    store.open(url: url)
                }
        }
    }
}
