// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import SwiftUI

extension View {
    /// Ends the type of a view here. Every modifier wraps the type of what it is applied to, and Swift works out such
    /// a type by recursion on the main thread, with some 14 KB a level. An iPhone gives that thread 1 MB (a simulator
    /// 8 MB): 57 modifiers in one chain ended the app as soon as it was opened. tools/check_view_chains.py counts them.
    func erased() -> AnyView {
        AnyView(self)
    }
}
