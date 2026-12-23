// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Length tuning: meanders on the line of the selected track until its net has the wanted length. The
// core plans them (kp_tuner, KiCad's tuning pattern); this shows the plan over the board while its
// numbers change.

import SwiftUI
import simd

/// Owns a core tuner; it looks at the board it was made for.
final class TuneHandle {
    let pointer: OpaquePointer
    let board: LoadedBoard

    init(_ pointer: OpaquePointer, board: LoadedBoard) {
        self.pointer = pointer
        self.board = board
    }

    deinit {
        kp_tuner_free(pointer)
    }
}

/// What the user can choose, in millimetres.
struct TuneOptions: Equatable {
    var target: Double
    var minAmplitude: Double
    var maxAmplitude: Double
    var spacing: Double
    var cornerPercent: Int
    /// 0 = both sides in turn, 1 = right of the line, -1 = left of it
    var side: Int
}

struct TunePlan {
    /// There is something to write to the board.
    var ok = false
    /// The net gets exactly the wanted length.
    var reached = false
    var hasPattern = false
    var net = 0
    var lengthNow = 0.0
    var lengthStraight = 0.0
    var lengthNew = 0.0
    var message = ""
    var overlay: TuneOverlay?
}

/// The planned line over the board, and the plain line it replaces.
struct TuneOverlay: Equatable {
    var line: [SIMD2<Double>]
    var path: [SIMD2<Double>]
    var width: Double
}

struct TuneSession {
    let handle: TuneHandle
    let item: PickedItem
    let netName: String
    var options: TuneOptions
    var plan: TunePlan
    /// Written; the plan stays in view until the board has been built anew.
    var committed = false
}

extension BoardStore {
    var canTune: Bool {
        guard canEdit, let type = selection?.item.itemType else { return false }
        return type == .track || type == .arc
    }

    /// The tuner, while the track it is for stays selected and no other tool is on.
    var activeTune: TuneSession? {
        guard let tune, !tune.committed, editMode, !show3D, tune.handle.board === board,
              selection?.item == tune.item, !drawTool, !zoneDrawTool, shapeDrawTool == nil else { return nil }
        return tune
    }

    var tuneOverlay: TuneOverlay? {
        guard let tune, tune.handle.board === board, tune.committed || activeTune != nil else { return nil }
        return tune.plan.overlay
    }
}

/// The numbers of the tuner, above the board like the drawing bars.
struct TuneBar: View {
    @EnvironmentObject private var store: BoardStore
    let session: TuneSession

    @State private var text = ""
    @State private var choosingNet = false
    @FocusState private var typing: Bool

    private var options: TuneOptions { session.options }

    private func length(_ v: Double) -> String { String(format: "%.3f mm", v) }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 8) {
                Image(systemName: "scribble")
                    .foregroundStyle(Color.accentColor)
                    .accessibilityHidden(true)

                VStack(alignment: .leading, spacing: 1) {
                    Text(verbatim: session.netName)
                        .font(.subheadline.weight(.semibold))
                        .lineLimit(1)
                        .truncationMode(.middle)
                    Text("Length now: \(length(session.plan.lengthNow))")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }

                Spacer(minLength: 0)

                NamedIconButton(String(localized: "Close"), systemImage: "xmark", bubbleAlignment: .trailing) {
                    store.endTune()
                }
            }

            HStack(spacing: 8) {
                Text("Target")
                    .font(.subheadline)

                TextField("Target", text: $text)
                    .keyboardType(.decimalPad)
                    .textFieldStyle(.roundedBorder)
                    .font(.body.monospacedDigit())
                    .focused($typing)
                    .frame(minWidth: 90, maxWidth: 150)

                Text(verbatim: "mm")
                    .font(.subheadline)
                    .foregroundStyle(.secondary)

                Spacer(minLength: 0)

                if typing {
                    NamedIconButton(String(localized: "Done"), systemImage: "keyboard.chevron.compact.down") {
                        typing = false
                    }
                } else {
                    NamedIconButton(String(localized: "Same length as…"), systemImage: "equal.circle") {
                        choosingNet = true
                    }
                }

                sideMenu
            }

            if !typing {
                HStack(spacing: 12) {
                    number(String(localized: "Height"), options.maxAmplitude, step: 0.1) { value in
                        store.updateTune {
                            $0.maxAmplitude = value
                            $0.minAmplitude = min($0.minAmplitude, value)
                        }
                    }

                    number(String(localized: "Spacing"), options.spacing, step: 0.05) { value in
                        store.updateTune { $0.spacing = value }
                    }
                }
            }

            HStack(spacing: 10) {
                status
                    .font(.footnote)
                    .lineLimit(2)
                    .frame(maxWidth: .infinity, alignment: .leading)

                if session.plan.hasPattern && !typing {
                    NamedIconButton(String(localized: "Remove meanders"), systemImage: "trash", role: .destructive) {
                        store.removeTune()
                    }
                }

                Button("Apply") {
                    typing = false
                    store.applyTune()
                }
                .buttonStyle(.borderedProminent)
                .disabled(!session.plan.ok)
            }
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 8)
        .frame(maxWidth: 420)
        .floatingBarSurface(in: RoundedRectangle(cornerRadius: 22, style: .continuous))
        .padding(.horizontal, 8)
        .onAppear { text = formatMillimetres((options.target * 1000).rounded() / 1000) }
        .onChange(of: text) { value in
            guard typing, let v = parseMillimetres(value) else { return }
            store.updateTune { $0.target = v }
        }
        .sheet(isPresented: $choosingNet) {
            NavigationStack {
                ZoneNetPickerView(nets: store.board?.nets ?? [], selectedNet: Binding(
                    get: { -1 },
                    set: { net in
                        guard let v = store.trackLength(ofNet: net) else { return }
                        text = formatMillimetres((v * 1000).rounded() / 1000)
                        store.updateTune { $0.target = v }
                    }), allowsNoNet: false)
                    .toolbar {
                        ToolbarItem(placement: .cancellationAction) {
                            Button("Cancel") { choosingNet = false }
                        }
                    }
            }
            .presentationDetents([.medium, .large])
            .opaquePresentation()
        }
    }

    @ViewBuilder
    private var status: some View {
        if !session.plan.message.isEmpty {
            Text(verbatim: session.plan.message)
                .foregroundStyle(session.plan.ok ? Color.orange : Color.red)
        } else if session.plan.ok {
            Text("New length: \(length(session.plan.lengthNew))")
                .foregroundStyle(.green)
        } else {
            Text("Enter the wanted length of the net")
                .foregroundStyle(.secondary)
        }
    }

    private var sideMenu: some View {
        Menu {
            Picker("Side", selection: Binding(get: { options.side },
                                              set: { side in store.updateTune { $0.side = side } })) {
                Text("Both sides").tag(0)
                Text("Right").tag(1)
                Text("Left").tag(-1)
            }
        } label: {
            Image(systemName: options.side == 0 ? "arrow.up.and.down" : options.side > 0 ? "arrow.right.to.line" : "arrow.left.to.line")
                .frame(width: 44, height: 44)
                .contentShape(Rectangle())
        }
        .hoverEffect()
        .help(String(localized: "Side"))
        .accessibilityLabel(Text("Side"))
    }

    private func number(_ title: String, _ value: Double, step: Double,
                        set: @escaping (Double) -> Void) -> some View {
        Stepper {
            VStack(alignment: .leading, spacing: 0) {
                Text(verbatim: title)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Text(verbatim: "\(formatMillimetres(value)) mm")
                    .font(.footnote.monospacedDigit())
            }
            .lineLimit(1)
            .fixedSize()
        } onIncrement: {
            set(((value + step) / step).rounded() * step)
        } onDecrement: {
            set(max(step, ((value - step) / step).rounded() * step))
        }
    }
}
