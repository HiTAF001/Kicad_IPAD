// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import SwiftUI

/// Glass backdrop on iOS 26+, ultra-thin material with a subtle shadow on earlier iOS versions.
struct FloatingBarBackground<S: Shape>: ViewModifier {
    let shape: S

    @ViewBuilder
    func body(content: Content) -> some View {
        #if compiler(>=6.2)
        if #available(iOS 26.0, *) {
            content.glassEffect(.regular, in: shape)
        } else {
            fallback(content)
        }
        #else
        fallback(content)
        #endif
    }

    private func fallback(_ content: Content) -> some View {
        content
            .background(.ultraThinMaterial, in: shape)
            .overlay(shape.stroke(Color(uiColor: .separator).opacity(0.4), lineWidth: 0.5))
            .shadow(color: .black.opacity(0.18), radius: 8, y: 3)
    }
}

extension View {
    /// Floating glass/material capsule surface used by the top bar, tool bars and hint pill.
    func floatingBarSurface() -> some View {
        modifier(FloatingBarBackground(shape: Capsule()))
    }

    /// Floating glass/material surface in a custom shape (for example, Circle).
    func floatingBarSurface<S: Shape>(in shape: S) -> some View {
        modifier(FloatingBarBackground(shape: shape))
    }
}

/// Icon-only button that runs its action on tap and shows its name in a capsule bubble on a
/// 0.5 s touch-and-hold without running the action.
struct NamedIconButton: View {
    let name: String
    let systemImage: String
    var role: ButtonRole? = nil
    var tint: Color? = nil
    var isActive: Bool = false
    var bubbleAlignment: HorizontalAlignment = .center
    var bubbleEdge: VerticalEdge = .bottom
    let action: () -> Void

    @Environment(\.isEnabled) private var isEnabled
    @State private var held = false
    @State private var showBubble = false
    @State private var hideTask: Task<Void, Never>?

    init(_ name: String,
         systemImage: String,
         role: ButtonRole? = nil,
         tint: Color? = nil,
         isActive: Bool = false,
         bubbleAlignment: HorizontalAlignment = .center,
         bubbleEdge: VerticalEdge = .bottom,
         action: @escaping () -> Void) {
        self.name = name
        self.systemImage = systemImage
        self.role = role
        self.tint = tint
        self.isActive = isActive
        self.bubbleAlignment = bubbleAlignment
        self.bubbleEdge = bubbleEdge
        self.action = action
    }

    private var iconColor: Color {
        if !isEnabled {
            return Color(uiColor: .tertiaryLabel)
        }
        if let tint {
            return tint
        }
        if role == .destructive {
            return .red
        }
        if isActive {
            return .accentColor
        }
        return .primary
    }

    var body: some View {
        Group {
            if TouchDebug.oldButtons {
                button.buttonStyle(OldIconButtonStyle(onLongPress: revealBubble))
            } else {
                button.buttonStyle(NamedIconButtonStyle(held: $held, onHold: revealBubble))
            }
        }
        .hoverEffect()
        .help(name)
        .accessibilityLabel(name)
        .overlay(alignment: Alignment(horizontal: bubbleAlignment,
                                      vertical: bubbleEdge == .bottom ? .bottom : .top)) {
            if showBubble {
                bubble
                    .alignmentGuide(bubbleEdge == .bottom ? .bottom : .top) { d in
                        bubbleEdge == .bottom ? d[.top] - 6 : d[.bottom] + 6
                    }
                    .transition(.opacity.combined(with: .scale(scale: 0.92)))
                    .allowsHitTesting(false)
            }
        }
        .zIndex(showBubble ? 100 : 0)
        .onDisappear {
            hideTask?.cancel()
            hideTask = nil
            showBubble = false
        }
    }

    private var button: some View {
        Button(role: role) {
            TouchDebug.log("action \(name) held \(held)")

            // the finger stayed to read the name
            guard !held else { return }

            action()
        } label: {
            Image(systemName: systemImage)
                .foregroundStyle(iconColor)
                .frame(width: 44, height: 44)
                .background {
                    if isActive && isEnabled {
                        Circle()
                            .fill(Color.accentColor.opacity(0.16))
                            .padding(4)
                    }
                }
                .contentShape(Rectangle())
        }
    }

    private var bubble: some View {
        Text(name)
            .font(.caption.weight(.medium))
            .foregroundStyle(Color(uiColor: .label))
            .lineLimit(1)
            .fixedSize()
            .padding(.horizontal, 10)
            .padding(.vertical, 5)
            .background(.regularMaterial, in: Capsule())
            .overlay(Capsule().stroke(Color(uiColor: .separator).opacity(0.5), lineWidth: 0.5))
            .shadow(color: .black.opacity(0.22), radius: 6, y: 2)
    }

    private func revealBubble() {
        hideTask?.cancel()
        withAnimation(.easeOut(duration: 0.15)) {
            showBubble = true
        }
        hideTask = Task { @MainActor in
            try? await Task.sleep(nanoseconds: 1_500_000_000)
            guard !Task.isCancelled else { return }
            withAnimation(.easeIn(duration: 0.2)) {
                showBubble = false
            }
        }
    }
}

/// Dims the icon while it is touched and reports a 0.5 s touch-and-hold, which shows the name.
/// The tap itself is the system button's own.
private struct NamedIconButtonStyle: ButtonStyle {
    @Binding var held: Bool
    let onHold: () -> Void

    func makeBody(configuration: Configuration) -> some View {
        NamedIconButtonBody(configuration: configuration, held: $held, onHold: onHold)
    }
}

private struct NamedIconButtonBody: View {
    let configuration: ButtonStyleConfiguration
    @Binding var held: Bool
    let onHold: () -> Void
    @State private var holdTask: Task<Void, Never>?

    var body: some View {
        configuration.label
            .opacity(configuration.isPressed ? 0.45 : 1.0)
            .onChange(of: configuration.isPressed) { pressed in
                holdTask?.cancel()

                if pressed {
                    held = false
                    holdTask = Task { @MainActor in
                        try? await Task.sleep(nanoseconds: 500_000_000)
                        guard !Task.isCancelled else { return }
                        held = true
                        onHold()
                    }
                } else if held {
                    // the button's action comes with the release; it has been skipped by then
                    holdTask = Task { @MainActor in
                        try? await Task.sleep(nanoseconds: 300_000_000)
                        guard !Task.isCancelled else { return }
                        held = false
                    }
                }
            }
    }
}

/// Separates a short tap (which triggers the button) from a 0.5 s touch-and-hold (which reveals
/// the button's name without triggering it).
private struct OldIconButtonStyle: PrimitiveButtonStyle {
    let onLongPress: () -> Void

    func makeBody(configuration: Configuration) -> some View {
        OldIconButtonBody(configuration: configuration, onLongPress: onLongPress)
    }
}

private struct OldIconButtonBody: View {
    let configuration: PrimitiveButtonStyleConfiguration
    let onLongPress: () -> Void
    @Environment(\.isEnabled) private var isEnabled
    @GestureState private var isPressed = false

    var body: some View {
        let longPress = LongPressGesture(minimumDuration: 0.5)
            .updating($isPressed) { value, state, _ in
                state = value
            }
        let gesture = longPress.exclusively(before: TapGesture())
            .onEnded { value in
                TouchDebug.log("button gesture ended \(value) enabled \(isEnabled)")
                guard isEnabled else { return }
                switch value {
                case .first:
                    onLongPress()
                case .second:
                    configuration.trigger()
                }
            }

        configuration.label
            .opacity(isPressed ? 0.45 : 1.0)
            .highPriorityGesture(gesture)
    }
}
