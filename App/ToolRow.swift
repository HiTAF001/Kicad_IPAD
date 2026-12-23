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
                ScrollingTools(spacing: spacing, tools: tools)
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

/// Tools that scroll sideways. Where there are more of them they fade out towards a small arrow, which
/// moves on to the next ones when it is tapped.
private struct ScrollingTools<Tools: View>: View {
    let spacing: CGFloat
    @ViewBuilder let tools: () -> Tools

    /// All tools, seen from the left end of the part that shows.
    @State private var row = CGRect.zero
    @State private var visible: CGFloat = 0

    private var moreBefore: Bool { row.minX < -6 }
    private var moreAfter: Bool { visible > 0 && row.maxX > visible + 6 }

    var body: some View {
        ScrollViewReader { reader in
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: spacing) {
                    tools()
                }
                .background(GeometryReader { space in
                    Color.clear.preference(key: ToolRowFrame.self, value: space.frame(in: .named("tools")))
                })
                .id("row")
            }
            .coordinateSpace(name: "tools")
            .background(GeometryReader { space in
                Color.clear.preference(key: ToolRowWidth.self, value: space.size.width)
            })
            .onPreferenceChange(ToolRowFrame.self) { row = $0 }
            .onPreferenceChange(ToolRowWidth.self) { visible = $0 }
            .modifier(NamesStayVisible())
            .mask {
                HStack(spacing: 0) {
                    fade(moreBefore, from: .leading, to: .trailing)
                    Rectangle()
                    fade(moreAfter, from: .trailing, to: .leading)
                }
                .padding(.vertical, -80)
            }
            .overlay(alignment: .leading) {
                if moreBefore {
                    pointer("chevron.compact.left") { move(reader, by: -0.8 * visible) }
                }
            }
            .overlay(alignment: .trailing) {
                if moreAfter {
                    pointer("chevron.compact.right") { move(reader, by: 0.8 * visible) }
                }
            }
        }
    }

    private func fade(_ shown: Bool, from start: UnitPoint, to end: UnitPoint) -> some View {
        LinearGradient(colors: [.black.opacity(shown ? 0 : 1), .black], startPoint: start, endPoint: end)
            .frame(width: 30)
    }

    private func pointer(_ name: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: name)
                .font(.system(size: 22, weight: .semibold))
                .foregroundStyle(.secondary)
                .frame(width: 20, height: 44)
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityHidden(true) // the tools themselves can be reached one after the other
    }

    private func move(_ reader: ScrollViewProxy, by distance: CGFloat) {
        let hidden = row.width - visible

        guard hidden > 0 else { return }

        let part = min(1, max(0, (distance - row.minX) / hidden))
        withAnimation(.easeInOut(duration: 0.25)) {
            reader.scrollTo("row", anchor: UnitPoint(x: part, y: 0.5))
        }
    }
}

private struct ToolRowFrame: PreferenceKey {
    static let defaultValue = CGRect.zero

    static func reduce(value: inout CGRect, nextValue: () -> CGRect) {
        let next = nextValue()

        if next != .zero {
            value = next
        }
    }
}

private struct ToolRowWidth: PreferenceKey {
    static let defaultValue: CGFloat = 0

    static func reduce(value: inout CGFloat, nextValue: () -> CGFloat) {
        value = max(value, nextValue())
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
