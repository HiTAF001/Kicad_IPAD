// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Length tuning: meanders on the line of the selected track until its net has the wanted length, on the
// shorter track of a differential pair until both are equally long, or on both tracks together. The core
// plans them (kp_tuner, KiCad's tuning patterns); this shows the plan over the board while its numbers change.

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

/// What gets the meanders; the raw values are KP_TUNE_*.
enum TuneMode: Int32 {
    case single = 0
    /// the shorter track of a differential pair, to the length of the other one
    case skew = 1
    /// both tracks of a pair
    case pair = 2
}

/// What the user can choose, in millimetres.
struct TuneOptions: Equatable {
    /// Length of the net; for a pair that of the longer one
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
    var mode = TuneMode.single
    var net = 0
    var lengthNow = 0.0
    var lengthStraight = 0.0
    var lengthNew = 0.0
    /// The other net of the differential pair (0 = the net is in none), and its length
    var partner = 0
    var partnerNow = 0.0
    var partnerNew = 0.0
    var message = ""
    var overlay: TuneOverlay?

    /// Of the net, for a pair of the longer one
    var shownNow: Double { mode == .pair ? max(lengthNow, partnerNow) : lengthNow }
    var shownNew: Double { mode == .pair ? max(lengthNew, partnerNew) : lengthNew }
}

/// The planned lines over the board (two of a pair), and the plain ones they replace.
struct TuneOverlay: Equatable {
    var lines: [[SIMD2<Double>]] = []
    var paths: [[SIMD2<Double>]] = []
    var width: Double

    /// Around what leaves the plain lines; nil without meanders.
    var meanderBounds: BoardBounds? {
        var box: BoardBounds?

        for (path, line) in zip(paths, lines) {
            for p in path where !zip(line, line.dropFirst()).contains(where: { distance(p, $0, $1) < width / 4 }) {
                let b = box ?? BoardBounds(minX: p.x, minY: p.y, maxX: p.x, maxY: p.y)
                box = BoardBounds(minX: min(b.minX, p.x - width), minY: min(b.minY, p.y - width),
                                  maxX: max(b.maxX, p.x + width), maxY: max(b.maxY, p.y + width))
            }
        }

        return box
    }

    private func distance(_ p: SIMD2<Double>, _ a: SIMD2<Double>, _ b: SIMD2<Double>) -> Double {
        let d = b - a
        let squared = simd_length_squared(d)
        let t = squared > 0 ? min(max(simd_dot(p - a, d) / squared, 0), 1) : 0
        return simd_length(p - a - d * t)
    }
}

private struct TuneBarFrameKey: PreferenceKey {
    static let defaultValue: CGRect = .zero
    static func reduce(value: inout CGRect, nextValue: () -> CGRect) {
        let next = nextValue()

        if next != .zero {
            value = next
        }
    }
}

struct TuneSession {
    let handle: TuneHandle
    let item: PickedItem
    let netName: String
    /// Name of the other net of the pair, "" = none
    let partnerName: String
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
    @State private var barFrame: CGRect = .zero
    @State private var choosingNet = false
    @FocusState private var typing: Bool

    private var options: TuneOptions { session.options }
    private var plan: TunePlan { session.plan }

    private func length(_ v: Double) -> String { String(format: "%.3f mm", v) }

    /// The number in the field: the wanted length, or how much longer than the other track.
    private var wanted: String {
        let v = plan.mode == .skew ? options.target - plan.partnerNow : options.target
        return formatMillimetres((v * 1000).rounded() / 1000)
    }

    private var fieldTitle: LocalizedStringKey {
        plan.mode == .skew ? LocalizedStringKey("Difference") : LocalizedStringKey("Target")
    }

    private var title: String {
        plan.mode == .pair ? "\(session.netName) + \(session.partnerName)" : session.netName
    }

    private func difference(_ a: Double, _ b: Double) -> String {
        let shown = length(abs(a - b))
        return " · " + String(localized: "Difference: \(shown)")
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 8) {
                Image(systemName: "scribble")
                    .foregroundStyle(Color.accentColor)
                    .accessibilityHidden(true)

                VStack(alignment: .leading, spacing: 1) {
                    Text(verbatim: title)
                        .font(.subheadline.weight(.semibold))
                        .lineLimit(1)
                        .truncationMode(.middle)
                    Text(verbatim: String(localized: "Length now: \(length(plan.shownNow))")
                            + (plan.partner > 0 ? difference(plan.lengthNow, plan.partnerNow) : ""))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                        .minimumScaleFactor(0.8)
                }

                Spacer(minLength: 0)

                NamedIconButton(String(localized: "Close"), systemImage: "xmark", bubbleAlignment: .trailing) {
                    store.endTune()
                }
            }

            if plan.partner > 0 && !typing {
                Picker("What gets longer", selection: Binding(get: { plan.mode }, set: { store.startTune($0) })) {
                    Text("One track").tag(TuneMode.single)
                    Text("Equal lengths").tag(TuneMode.skew)
                    Text("Both tracks").tag(TuneMode.pair)
                }
                .pickerStyle(.segmented)
                .disabled(plan.hasPattern) // a pattern stays what it is
            }

            HStack(spacing: 8) {
                Text(fieldTitle)
                    .font(.subheadline)

                TextField(fieldTitle, text: $text)
                    .numberKeyboard()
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
                } else if plan.mode != .skew {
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

                if plan.hasPattern && !typing {
                    NamedIconButton(String(localized: "Remove meanders"), systemImage: "trash", role: .destructive) {
                        store.removeTune()
                    }
                }

                Button("Apply") {
                    typing = false
                    store.applyTune()
                }
                .buttonStyle(.borderedProminent)
                .disabled(!plan.ok)
            }
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 8)
        .frame(maxWidth: 420)
        .floatingBarSurface(in: RoundedRectangle(cornerRadius: 22, style: .continuous))
        .background(
            GeometryReader { proxy in
                Color.clear.preference(key: TuneBarFrameKey.self, value: proxy.frame(in: .global))
            }
        )
        .onPreferenceChange(TuneBarFrameKey.self) { barFrame = $0 }
        .padding(.horizontal, 8)
        .task(id: plan.mode) {
            try? await Task.sleep(nanoseconds: 400_000_000) // the bar has come in
            guard !Task.isCancelled else { return }
            store.revealTune(besideBar: barFrame)
        }
        .onAppear { text = wanted }
        .onChange(of: plan.mode) { _ in text = wanted }
        .onChange(of: text) { value in
            guard typing else { return }

            if plan.mode == .skew {
                guard let v = Double(value.replacingOccurrences(of: ",", with: ".")), v.isFinite else { return }
                store.updateTune { $0.target = plan.partnerNow + v }
            } else if let v = parseMillimetres(value) {
                store.updateTune { $0.target = v }
            }
        }
        .sheet(isPresented: $choosingNet) {
            NavigationStack {
                ZoneNetPickerView(nets: store.board?.nets ?? [], selectedNet: Binding(
                    get: { -1 },
                    set: { net in
                        guard let v = store.netLength(net) else { return }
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
        if !plan.message.isEmpty {
            Text(verbatim: plan.message)
                .foregroundStyle(plan.ok ? Color.orange : Color.red)
        } else if plan.ok {
            Text(verbatim: String(localized: "New length: \(length(plan.shownNew))")
                    + (plan.partner > 0 ? difference(plan.lengthNew, plan.partnerNew) : ""))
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
