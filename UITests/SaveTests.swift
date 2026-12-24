// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import XCTest

/// Everything that is written to a file gets there: into Netloom's folder at once, or to a place chosen
/// in the system's window. That window belongs to another program and fills late in the simulator.
final class SaveTests: NetloomTests {
    private var unsaved: XCUIElement { button("Save (unsaved changes)") }
    /// The way out of the system's window; it is there as long as the window.
    private var out: XCUIElement {
        app.navigationBars.buttons.matching(NSPredicate(format: "label IN {'Cancel', 'Close'}")).firstMatch
    }

    private func press(_ element: XCUIElement, _ what: String) -> Bool {
        let ready = expectation(for: NSPredicate(format: "exists == true AND enabled == true"), evaluatedWith: element)

        guard XCTWaiter().wait(for: [ready], timeout: 90) == .completed else {
            note("\(what): THE BUTTON IS NOT READY")
            picture("\(what)-not-ready")
            XCTFail("\(what): nothing to press")
            return false
        }

        element.tap()
        return true
    }

    func testPdf() {
        launch()
        openMenu("PDF output")

        if press(app.navigationBars["PDF output"].buttons["Save"].firstMatch, "pdf") {
            saveHere("pdf")
        }
    }

    /// The list of a schematic is saved, and a line of it leads to its part.
    func testBom() {
        launch("pic_programmer_sch")
        openMenu("Bill of materials")
        let bar = app.navigationBars["Bill of materials"]

        if press(bar.buttons["Save"].firstMatch, "bom") {
            saveHere("bom")
        }

        picture("bom")
        let line = app.buttons.matching(NSPredicate(format: "label CONTAINS '220uF'")).firstMatch
        XCTAssertTrue(line.waitForExistence(timeout: 10), "no line for the 220uF capacitor")
        line.tap()
        let gone = bar.waitForNonExistence(timeout: 10)
        sleep(2)
        note("bom: \(gone ? "leads to the part" : "STAYS OPEN")")
        picture("bom-part")
        XCTAssertTrue(gone)
    }

    func testFabrication() {
        launch()
        openMenu("Fabrication files")

        if press(app.navigationBars["Fabrication files"].buttons.matching(NSPredicate(format: "label BEGINSWITH 'Save'")).firstMatch, "fabrication") {
            saveHere("fabrication")
        }
    }

    /// An edited sample has no file of its own: Save asks where, and afterwards nothing is unsaved.
    func testBoard() {
        launch("pic_programmer", ["-NetloomDemo", "edit"])

        guard press(unsaved, "board") else { return }

        saveHere("board")
        XCTAssertTrue(unsaved.waitForNonExistence(timeout: 10), "still unsaved")
    }

    /// Meanders on a track: another length is typed, its plan is applied, and the board is unsaved then.
    func testTuneLength() {
        launch("pic_programmer", ["-NetloomDemo", "tune"])
        let planned = app.staticTexts.matching(NSPredicate(format: "label BEGINSWITH 'New length'")).firstMatch
        XCTAssertTrue(planned.waitForExistence(timeout: 20), "nothing is planned")
        picture("tune")

        let field = app.textFields["Target"].firstMatch
        field.tap()
        field.press(forDuration: 1.2)

        if app.menuItems["Select All"].waitForExistence(timeout: 5) {
            app.menuItems["Select All"].tap()
        }

        field.typeText("45")
        XCTAssertTrue(app.staticTexts["New length: 45.000 mm"].waitForExistence(timeout: 5), "the typed length is not planned")
        picture("tune-typed")

        guard press(app.buttons["Apply"].firstMatch, "tune") else { return }

        let kept = unsaved.waitForExistence(timeout: 20)
        note("tune: \(kept ? "applied" : "NOT APPLIED")")
        picture("tune-applied")
        XCTAssertTrue(kept)
    }

    /// Leaving a schematic with unsaved edits, when its edit bar is already gone.
    func testLeaveSchematic() {
        launch("pic_programmer_sch", ["-NetloomDemo", "schedit"])
        XCTAssertTrue(unsaved.waitForExistence(timeout: 30), "no edit was made")
        button("Finish editing").tap()
        XCTAssertTrue(button("Edit").waitForExistence(timeout: 10))
        button("Start screen").tap()

        guard press(button("Save"), "schematic") else { return }

        saveHere("schematic")
        let left = button("New project").waitForExistence(timeout: 20)
        note("schematic: \(left ? "saved, then left" : "STAYS")")
        XCTAssertTrue(left)
    }

    func testChosenPlace() {
        takeName("pic_programmer.kicad_pcb")
        launch("pic_programmer", ["-NetloomDemo", "edit"])

        let save = app.navigationBars.buttons["Save"].firstMatch

        // the window came twice now and then, and that ended the app: opened and left a few times
        for round in 1...4 {
            guard press(unsaved, "place"), press(app.alerts.buttons["Choose a place…"].firstMatch, "place") else { return }

            XCTAssertTrue(save.waitForExistence(timeout: 90), "round \(round): the system's window stays away")

            guard out.waitForExistence(timeout: 10) else {
                note("place: no way out of the system's window")
                app.swipeDown(velocity: .fast)
                break
            }

            out.tap()
            XCTAssertTrue(save.waitForNonExistence(timeout: 30), "round \(round): the system's window stays")
            note("place: opened and left \(round)")
        }

        guard press(unsaved, "place"), press(app.alerts.buttons["Choose a place…"].firstMatch, "place") else { return }

        let came = save.waitForExistence(timeout: 90)
        picture("place")
        note("place: the system's window \(came ? "is there" : "STAYS EMPTY")")
        XCTAssertTrue(came)

        guard came else { return }

        let before = onDisk()
        XCTAssertTrue(saveThere("place"), "the name was not taken: \"Keep Both\" was not tried")
        let done = unsaved.waitForNonExistence(timeout: 30)
        note("place: \(done ? "saved" : "NOT SAVED")")
        picture("place-saved")
        XCTAssertTrue(done)

        // what the app says is not enough: one file more, and the earlier ones as they were
        let first = onDisk()
        let file = newFile(before, first, "place")

        // from now on the board has its file: Save writes there and does not ask
        app.buttons.matching(NSPredicate(format: "label BEGINSWITH 'Undo'")).firstMatch.tap()

        guard press(unsaved, "place-again") else { return }

        let asked = app.alerts.firstMatch.waitForExistence(timeout: 5)
        let again = unsaved.waitForNonExistence(timeout: 10)
        note("place: the next Save \(asked ? "ASKS WHERE" : again ? "writes there" : "DOES NOT WRITE")")
        picture("place-again")
        XCTAssertFalse(asked)
        XCTAssertTrue(again)
        let written = changed(first, onDisk())
        note("place: written then: \(written)")
        XCTAssertEqual(written, [file ?? "the new file"], "the next Save went somewhere else")
    }

    /// Trial: what iOS does with a taken name, and what it tells.
    func testWhatIsTold() {
        let name = "pic_programmer.kicad_pcb"

        guard let documents = NetloomTests.documents else { return }

        for move in ["NO", "YES"] {
            for choice in ["Keep Both", "Replace", "free"] {
                let what = "\(move == "YES" ? "move" : "copy") \(choice)"
                app?.terminate()

                for (folder, _) in places() where FileManager.default.fileExists(atPath: folder.path) {
                    for old in (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? [] where old.hasPrefix("pic_programmer") {
                        try? FileManager.default.removeItem(at: folder.appendingPathComponent(old))
                    }

                    if choice != "free" {
                        try? Data(String(repeating: "earlier\n", count: 50).utf8).write(to: folder.appendingPathComponent(name))
                    }
                }

                try? FileManager.default.removeItem(at: documents.appendingPathComponent(".told.log"))
                sleep(3)
                launch("pic_programmer", ["-NetloomDemo", "edit", "-NetloomTrialMove", move])

                guard press(unsaved, what), press(app.alerts.buttons["Choose a place…"].firstMatch, what) else { continue }

                let save = app.navigationBars.buttons["Save"].firstMatch

                guard save.waitForExistence(timeout: 90) else {
                    note("\(what): the window stays away")
                    continue
                }

                sleep(3)
                state("\(what) | before")
                save.tap()
                let answer = app.buttons[choice].firstMatch
                let end = Date(timeIntervalSinceNow: 60)

                while !answer.exists, out.exists, Date() < end {
                    usleep(500_000)
                }

                if answer.waitForExistence(timeout: 2) {
                    sleep(1)
                    answer.tap()
                    note("\(what): answered")
                }

                _ = out.waitForNonExistence(timeout: 20)

                for wait in [1, 4, 10] {
                    sleep(UInt32(wait))
                    state("\(what) | after +\(wait)")
                }

                let told = (try? String(contentsOf: documents.appendingPathComponent(".told.log"), encoding: .utf8)) ?? "NOTHING TOLD"
                told.split(separator: "\n").forEach { note("\(what) | app: \($0)") }
                picture("told-\(what)")
            }
        }
    }

    private func state(_ what: String) {
        for (folder, place) in places() {
            for file in (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? [] where file.hasPrefix("pic_programmer") {
                let about = try? FileManager.default.attributesOfItem(atPath: folder.appendingPathComponent(file).path)
                let changed = (about?[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0
                note("\(what): \(place)\(file) \(about?[.size] ?? 0) no \(about?[.systemFileNumber] ?? 0) changed \(changed)")
            }
        }
    }

    /// Netloom's folder and "On My iPad". In the simulator the test sees both.
    private func places() -> [(folder: URL, name: String)] {
        let containers = URL(fileURLWithPath: NSHomeDirectory()).deletingLastPathComponent()
            .deletingLastPathComponent().deletingLastPathComponent()
        let groups = containers.appendingPathComponent("Shared/AppGroup")
        let shared = (try? FileManager.default.contentsOfDirectory(at: groups, includingPropertiesForKeys: nil)) ?? []
        var places = shared.map { (folder: $0.appendingPathComponent("File Provider Storage"), name: "On My iPad/") }

        if let documents = NetloomTests.documents {
            places.append((folder: documents, name: "Netloom/"))
        }

        return places
    }

    /// Wherever the system's window opens, the name is taken, and by a file with the very same in it: the one
    /// that testBoard saved.
    private func takeName(_ name: String) {
        guard let earlier = NetloomTests.documents?.appendingPathComponent(name),
              let data = try? Data(contentsOf: earlier) else {
            note("no earlier \(name)")
            return
        }

        for (folder, _) in places() {
            let url = folder.appendingPathComponent(name)

            if !FileManager.default.fileExists(atPath: url.path) {
                try? data.write(to: url)
            }
        }
    }

    private func onDisk() -> [String: Data] {
        var files: [String: Data] = [:]

        for (folder, name) in places() {
            // the system's own hidden files change by themselves
            for path in (try? FileManager.default.subpathsOfDirectory(atPath: folder.path)) ?? []
            where !path.split(separator: "/").contains(where: { $0.hasPrefix(".") }) {
                files[name + path] = try? Data(contentsOf: folder.appendingPathComponent(path))
            }
        }

        return files
    }

    private func changed(_ before: [String: Data], _ after: [String: Data]) -> [String] {
        Set(before.keys).union(after.keys).filter { before[$0] != after[$0] }.sorted()
    }

    /// The one file that came, with nothing else touched.
    private func newFile(_ before: [String: Data], _ after: [String: Data], _ what: String) -> String? {
        let came = changed(before, after)
        note("\(what): on the disk came \(came), over an earlier file: \(came.filter { before[$0] != nil })")
        XCTAssertEqual(came.count, 1, "not one new file")
        XCTAssertTrue(came.allSatisfy { before[$0] == nil }, "an earlier file was written over")
        return came.first
    }

    /// Save in the system's window; when an earlier test left a file of that name, both are kept. What the app
    /// then says must be the file's name and not the folder's. Returns whether the name was taken.
    @discardableResult
    private func saveThere(_ what: String) -> Bool {
        sleep(3)
        app.navigationBars.buttons["Save"].firstMatch.tap()
        let both = app.buttons["Keep Both"].firstMatch
        let end = Date(timeIntervalSinceNow: 60)

        // on a slow machine the question took longer than ten seconds; the window stays until then
        while !both.exists, out.exists, Date() < end {
            usleep(500_000)
        }

        let taken = both.waitForExistence(timeout: 2)

        if taken {
            note("\(what): the name is taken, both are kept")

            // a tap while the question still comes up is lost
            for _ in 0..<3 where both.exists {
                sleep(1)
                both.tap()
                _ = both.waitForNonExistence(timeout: 5)
            }
        }

        // the message goes away by itself: on a slow machine it can be gone before the test has looked
        let told = app.descendants(matching: .any).matching(NSPredicate(format: "label BEGINSWITH 'Saved'")).firstMatch
        let name = told.waitForExistence(timeout: 10) ? told.label : nil
        note("\(what): \(name ?? "the message was not seen")")
        XCTAssertTrue(name?.hasPrefix("Saved: pic_programmer") ?? true, "it says \(name ?? "")")
        return taken
    }

    /// A project saved as one file at a chosen place is open from there afterwards.
    func testChosenPlaceProject() {
        launch()
        openMenu("Project in one file")

        guard press(button("Save as one file"), "project"),
              press(app.alerts.buttons["Choose a place…"].firstMatch, "project") else { return }

        let came = app.navigationBars.buttons["Save"].firstMatch.waitForExistence(timeout: 90)
        XCTAssertTrue(came, "the system's window stays away")

        guard came else { return }

        let before = onDisk()
        saveThere("project")
        XCTAssertTrue(button("Search").waitForExistence(timeout: 60), "nothing is open")
        let title = app.staticTexts.matching(NSPredicate(format: "label BEGINSWITH 'pic_programmer'")).firstMatch
        let open = title.waitForExistence(timeout: 30)
        note("project: \(open ? "open as \(title.label)" : "ANOTHER THING IS OPEN")")
        picture("project-open")
        XCTAssertTrue(open)
        _ = newFile(before, onDisk(), "project")
    }
}
