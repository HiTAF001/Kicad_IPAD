// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import XCTest

/// A project in one file: opened, edited, saved, and opened again. The workflow keeps the files, so
/// that what was written can be read with other programs too.
final class ProjectFileTests: NetloomTests {
    /// The Save button's name while there is something to save.
    private var unsaved: XCUIElement { button("Save (unsaved changes)") }

    private func open(_ file: String, _ arguments: [String] = []) {
        start(["-NetloomProjectFile", file] + arguments)
        let opened = button("Search").waitForExistence(timeout: 60)
        note("\(file): \(opened ? "opened" : "DOES NOT OPEN")")
        XCTAssertTrue(opened)
        sleep(3)
    }

    private func saveInPlace(_ what: String) {
        XCTAssertTrue(unsaved.waitForExistence(timeout: 20), "no edit was made")
        touch(unsaved)
        let gone = unsaved.waitForNonExistence(timeout: 15)
        note("\(what): \(gone ? "saved" : "NOT SAVED")")
        picture("\(what)-saved")
        XCTAssertTrue(gone)
    }

    func testSaveAndReopen() {
        open("saved.netloom", ["-NetloomDemo", "edit"])
        saveInPlace("board")
        // the project came with its schematic
        touch(button("Schematic"))
        XCTAssertTrue(button("Board").waitForExistence(timeout: 30), "the schematic does not open")
        app.terminate()

        open("saved.netloom")
        picture("board-reopened")
        XCTAssertFalse(unsaved.exists)
    }

    /// Ended with unsaved work: the work is back, and "Save" still writes into the one file.
    func testRestoreAndSave() {
        open("restored.netloom", ["-NetloomDemo", "edit"])
        XCTAssertTrue(unsaved.waitForExistence(timeout: 20), "no edit was made")
        sleep(5)
        app.terminate()
        start()
        let restore = button("Restore")
        XCTAssertTrue(restore.waitForExistence(timeout: 20), "the unsaved work is gone")
        restore.tap()
        XCTAssertTrue(button("Finish editing").waitForExistence(timeout: 30))
        sleep(2)
        saveInPlace("restored")
        app.terminate()

        open("restored.netloom")
        picture("restored-reopened")
    }

    /// A project that has only its schematic: the board is made from it, saved into the project, and there
    /// when the project is opened again.
    func testBoardFromSchematicOnly() {
        open("schematic-only.netloom", ["-NetloomNoBoard", "YES"])
        XCTAssertFalse(button("Board").exists, "there is a board already")
        openMenu("Update PCB from schematic")
        let update = app.navigationBars["Update PCB from schematic"].firstMatch
        let next = update.buttons["Continue"].firstMatch
        XCTAssertTrue(next.waitForExistence(timeout: 30), "it does not ask for the board's size")
        next.tap()
        let apply = update.buttons["Update PCB"].firstMatch
        XCTAssertTrue(apply.waitForExistence(timeout: 60), "the parts are not found")
        sleep(3)
        picture("schematic-only-changes")
        apply.tap()
        XCTAssertTrue(unsaved.waitForExistence(timeout: 60), "nothing is put on the board")
        sleep(3)
        picture("schematic-only-board")
        saveInPlace("schematic-only")
        app.terminate()

        // work goes on where it ended: on the board, which is not empty any more
        open("schematic-only.netloom")
        picture("schematic-only-reopened")
        XCTAssertTrue(button("Schematic").waitForExistence(timeout: 20), "the board is not in the project")
        XCTAssertFalse(unsaved.exists)
    }

    /// The sheet that makes one file, or a KiCad folder, of what is open.
    func testMakeOne() {
        launch()
        openMenu("Project in one file")
        let one = button("Save as one file")
        XCTAssertTrue(one.waitForExistence(timeout: 20))
        sleep(4)
        picture("sheet")
        note("one file: enabled \(one.isEnabled)")
        touch(one)
        XCTAssertTrue(saveHere("one-file"))
        XCTAssertTrue(button("Search").waitForExistence(timeout: 30), "the new file does not open")
        sleep(2)
        picture("one-file-open")

        openMenu("Project in one file")
        let folder = button("Save as a KiCad folder")
        XCTAssertTrue(folder.waitForExistence(timeout: 20))
        sleep(4)
        touch(folder)
        saveHere("kicad-folder")
    }

    /// A zip from a computer opens as the project it holds; saving asks for a file of its own.
    func testZip() {
        open("computer.zip", ["-NetloomDemo", "edit"])
        XCTAssertTrue(unsaved.waitForExistence(timeout: 20), "no edit was made")
        touch(unsaved)
        let asked = button("Save as one file").waitForExistence(timeout: 20)
        note("zip: \(asked ? "asks for a file of its own" : "NO QUESTION")")
        picture("zip-save")
        XCTAssertTrue(asked)
    }
}
