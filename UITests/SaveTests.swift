// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import XCTest

/// Trial: which of the system's save windows come up empty.
final class SaveTests: NetloomTests {
    private func look(_ way: String) {
        for (i, wait) in [4, 10, 20].enumerated() {
            sleep(UInt32(wait))
            picture("\(way)-\(i)")
        }

        let texts = app.staticTexts.allElementsBoundByIndex.prefix(40).map { $0.label }
        note("\(way): cells \(app.cells.count), fields \(app.textFields.count), buttons \(app.buttons.allElementsBoundByIndex.prefix(40).map { $0.label }), texts \(texts)")
        let tree = XCTAttachment(string: app.debugDescription)
        tree.name = "\(way)-tree"
        tree.lifetime = .keepAlways
        add(tree)
    }

    private func sheet(_ entry: String, _ way: String, _ arguments: [String]) {
        launch("pic_programmer", arguments)
        button("More").tap()
        let item = button(entry)
        XCTAssertTrue(item.waitForExistence(timeout: 5))
        item.tap()
        let save = button("Save")
        let ready = expectation(for: NSPredicate(format: "enabled == true"), evaluatedWith: save)
        XCTAssertEqual(XCTWaiter().wait(for: [ready], timeout: 90), .completed)
        save.tap()
        look(way)
    }

    func testStepSwiftUI() { sheet("3D model (STEP)", "step-swiftui", []) }
    func testStepUIKit() { sheet("3D model (STEP)", "step-uikit", ["-NetloomSaver", "uikit"]) }
    func testPdfSwiftUI() { sheet("PDF output", "pdf-swiftui", []) }
    func testPdfUIKit() { sheet("PDF output", "pdf-uikit", ["-NetloomSaver", "uikit"]) }

    private func board(_ way: String, _ arguments: [String]) {
        // an edited sample has no file of its own: Save asks for one, straight from the board
        launch("pic_programmer", ["-NetloomDemo", "edit"] + arguments)
        let save = button("Save (unsaved changes)")
        XCTAssertTrue(save.waitForExistence(timeout: 20))
        save.tap()
        look(way)
    }

    func testBoardSwiftUI() { board("board-swiftui", []) }
    func testBoardUIKit() { board("board-uikit", ["-NetloomSaver", "uikit"]) }

    func testOpen() {
        start()
        XCTAssertTrue(button("Open").waitForExistence(timeout: 30))
        button("Open").tap()
        look("open")
    }
}
