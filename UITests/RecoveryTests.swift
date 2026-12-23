// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import XCTest

/// Unsaved work has to survive the end of the app, whichever way it ends.
final class RecoveryTests: NetloomTests {
    private var card: XCUIElement { app.staticTexts["Unsaved work"].firstMatch }
    /// The Save button's name while there is something to save.
    private var save: XCUIElement { button("Save (unsaved changes)") }

    /// Nothing of another test in the way.
    private func clean() {
        start()
        XCTAssertTrue(button("New project").waitForExistence(timeout: 30))
        sleep(2)

        for _ in 0..<6 where card.exists {
            dropFirst()
        }
    }

    private func dropFirst() {
        let trash = app.buttons["Delete"].firstMatch
        let place = trash.frame
        trash.tap()
        sleep(1)
        // the question has the same word on its button
        let sure = app.buttons.matching(identifier: "Delete").allElementsBoundByIndex.first { $0.isHittable && $0.frame != place }
        XCTAssertNotNil(sure, "nothing asks before the work is deleted")
        sure?.tap()
        sleep(2)
    }

    /// Turns a footprint, ends the app without saving, and looks what is left.
    private func endAndRestore(_ way: String, _ sample: String, _ demo: String, _ end: () -> Void) {
        clean()
        launch(sample, ["-NetloomDemo", demo])
        XCTAssertTrue(save.waitForExistence(timeout: 20), "no edit was made")
        end()
        start()
        let offered = card.waitForExistence(timeout: 20)
        note("\(way): \(offered ? "offered" : "LOST")")
        picture("\(way)-start")
        XCTAssertTrue(offered, "the unsaved work is gone")

        guard offered else { return }

        button("Restore").tap()
        let back = button("Finish editing").waitForExistence(timeout: 30)
        sleep(2)
        note("\(way): \(back ? "restored" : "NOT RESTORED"), save \(save.exists ? "wanted" : "NOT WANTED")")
        picture("\(way)-restored")
        XCTAssertTrue(back && save.exists)

        // ended again without a further edit: still there
        app.terminate()
        start()
        let still = card.waitForExistence(timeout: 20)
        note("\(way): a second time \(still ? "offered" : "LOST")")
        XCTAssertTrue(still)

        guard still else { return }

        dropFirst()
        picture("\(way)-deleted")
        app.terminate()
        start()
        XCTAssertTrue(button("New project").waitForExistence(timeout: 30))
        sleep(3)
        note("\(way): deleted, \(card.exists ? "STILL THERE" : "gone")")
        XCTAssertFalse(card.exists)
    }

    /// Ended by the system while it lies in the background, right after the edit.
    func testBackground() {
        endAndRestore("background", "pic_programmer", "edit") {
            XCUIDevice.shared.press(.home)
            sleep(3)
            app.terminate()
        }
    }

    /// A crash: no word before the end.
    func testKilled() {
        endAndRestore("killed", "pic_programmer", "edit") {
            sleep(5)
            app.terminate()
        }
    }

    func testSchematic() {
        endAndRestore("schematic", "pic_programmer_sch", "schedit") {
            sleep(5)
            app.terminate()
        }
    }

    /// "Continue without saving" is the user's word: nothing is offered afterwards.
    func testDiscarded() {
        clean()
        launch("pic_programmer", ["-NetloomDemo", "edit"])
        XCTAssertTrue(save.waitForExistence(timeout: 20), "no edit was made")
        sleep(4)
        button("Start screen").tap()
        let question = button("Continue without saving")
        XCTAssertTrue(question.waitForExistence(timeout: 5))
        question.tap()
        XCTAssertTrue(button("New project").waitForExistence(timeout: 10))
        sleep(2)
        note("discarded: \(card.exists ? "STILL OFFERED" : "gone")")
        XCTAssertFalse(card.exists)
        picture("discarded")
    }
}
