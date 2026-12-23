// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Layouts that fit a telephone as well as a tablet. A bar that is wider than the screen would push
// everything else out of it.

import SwiftUI

/// The buttons of a floating bar. Where the screen is too narrow for all of them the tools scroll, and
/// what stands at the end of the bar (save, done) stays in reach.
struct ToolRow<Tools: View, Fixed: View>: View {
    var spacing: CGFloat = 2
    @ViewBuilder let tools: () -> Tools
    @ViewBuilder let fixed: () -> Fixed

    var body: some View {
        ViewThatFits(in: .horizontal) {
            HStack(spacing: spacing) {
                tools()
                fixed()
            }

            HStack(spacing: spacing) {
                ScrollView(.horizontal, showsIndicators: false) {
                    HStack(spacing: spacing) {
                        tools()
                    }
                }
                .modifier(NamesStayVisible())

                fixed()
            }
        }
    }
}

extension ToolRow where Fixed == EmptyView {
    init(spacing: CGFloat = 2, @ViewBuilder tools: @escaping () -> Tools) {
        self.init(spacing: spacing, tools: tools, fixed: { EmptyView() })
    }
}

/// The name a button shows while it is held stands outside of the bar; a scroll view would cut it off.
struct NamesStayVisible: ViewModifier {
    func body(content: Content) -> some View {
        if #available(iOS 17.0, *) {
            content
                .scrollClipDisabled()
                .clipShape(OpenAboveAndBelow())
        } else {
            content
        }
    }

    private struct OpenAboveAndBelow: Shape {
        func path(in rect: CGRect) -> Path {
            Path(rect.insetBy(dx: 0, dy: -80))
        }
    }
}

/// A list and the details of what is picked in it: side by side, or one above the other where there is
/// no room for two columns (a telephone held upright).
struct ListAndDetail<Master: View, Detail: View>: View {
    /// The list's width beside the details.
    let width: ClosedRange<CGFloat>
    /// The list's part of the height above them.
    var share: CGFloat = 0.42
    @ViewBuilder let list: () -> Master
    /// Gets true where it stands below the list.
    @ViewBuilder let detail: (Bool) -> Detail

    var body: some View {
        GeometryReader { space in
            let below = space.size.width < 500
            let layout = below ? AnyLayout(VStackLayout(spacing: 0)) : AnyLayout(HStackLayout(spacing: 0))

            layout {
                list()
                    .frame(minWidth: below ? 0 : width.lowerBound, maxWidth: below ? .infinity : width.upperBound)
                    .frame(height: below ? (space.size.height * share).rounded() : nil)
                Divider()
                detail(below)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .clipped()
            }
        }
    }
}
