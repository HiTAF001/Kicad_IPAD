// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import SwiftUI
import UIKit

extension View {
    /// The keyboard of a field for numbers. Since iPadOS 26 a tablet shows the number pads in a small window
    /// of their own: the first touch outside of it only closes it, the sheet moves, and the touch on a button
    /// is lost. (Others report that it can also end an app when it is open over a sheet.) The keys for numbers
    /// of the ordinary keyboard do none of this.
    func numberKeyboard(_ telephone: UIKeyboardType = .decimalPad) -> some View {
        keyboardType(UIDevice.current.userInterfaceIdiom == .pad ? .numbersAndPunctuation : telephone)
    }

    /// The number pad of a telephone has no key that closes it: scrolling does. The keyboard of an iPad has one.
    @ViewBuilder
    func scrollClosesKeyboard() -> some View {
        if UIDevice.current.userInterfaceIdiom == .pad {
            self
        } else {
            scrollDismissesKeyboard(.interactively)
        }
    }
}

/// A form row for a number with its name in front of it. A name that is only the placeholder of the box is
/// gone as soon as there is a number.
@MainActor
func numberRow(_ title: LocalizedStringKey, _ text: Binding<String>, _ telephone: UIKeyboardType = .decimalPad) -> some View {
    HStack {
        Text(title)
        TextField("", text: text)
            .numberKeyboard(telephone)
            .multilineTextAlignment(.trailing)
            .accessibilityLabel(Text(title))
    }
}
