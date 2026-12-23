// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import XCTest

/// Everything that is written to a file gets there: into Netloom's folder at once, or to a place chosen
/// in the system's window. That window belongs to another program and fills late in the simulator.
final class SaveTests: NetloomTests {
    private var unsaved: XCUIElement { button("Save (unsaved changes)") }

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
        launch("pic_programmer", ["-NetloomDemo", "edit"])

        let save = app.navigationBars.buttons["Save"].firstMatch
        let out = app.navigationBars.buttons.matching(NSPredicate(format: "label IN {'Cancel', 'Close'}")).firstMatch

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

        sleep(3)
        save.tap()

        // the system asks when an earlier test left a file of that name there
        let both = app.buttons["Keep Both"].firstMatch

        if both.waitForExistence(timeout: 10) {
            note("place: the name is taken, both are kept")
            both.tap()
        }

        let saved = unsaved.waitForNonExistence(timeout: 30)
        note("place: \(saved ? "saved" : "NOT SAVED")")
        picture("place-saved")
        XCTAssertTrue(saved)
    }
}
