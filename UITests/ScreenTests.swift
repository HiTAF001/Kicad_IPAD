// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import UIKit
import XCTest

/// Goes through the screens the bars do not lead to at once: the start screen, a new board, the tools of
/// both edit bars, the part editors, board setup. After every step the buttons one gets out with have to
/// be on the screen: a bar that is too wide pushes everything out of it.
final class ScreenTests: NetloomTests {
    // MARK: Steps

    private func begins(_ text: String) -> XCUIElement {
        app.buttons.matching(NSPredicate(format: "label BEGINSWITH %@", text)).firstMatch
    }

    private func bar(_ title: String) -> XCUIElement {
        app.navigationBars[title].firstMatch
    }

    /// Taps like a finger and waits for what has to come of it.
    @discardableResult
    private func tap(_ element: XCUIElement, _ title: String, brings result: XCUIElement) -> Bool {
        guard element.waitForExistence(timeout: 8) else {
            note("\(title): NOT THERE")
            picture("\(title)-missing")
            XCTFail("\(title) is not there")
            return false
        }

        element.tap()
        let came = result.waitForExistence(timeout: 12)
        note("\(title): \(came ? "works" : "DOES NOTHING")")
        usleep(700_000)
        picture(title)
        XCTAssertTrue(came, "\(title) does nothing")
        return came
    }

    /// The rows further down a list are only made once they are scrolled to.
    private func scroll(to element: XCUIElement) {
        for _ in 0..<6 where !(element.exists && element.isHittable) {
            app.swipeUp(velocity: .slow)
        }
    }

    /// Closes the sheet in front.
    private func close(_ title: String) {
        for name in ["Cancel", "Close", "Done"] {
            let out = app.navigationBars[title].buttons[name].firstMatch

            if out.exists {
                out.tap()
                break
            }
        }

        let gone = bar(title).waitForNonExistence(timeout: 8)
        note("\(title): \(gone ? "closes" : "DOES NOT CLOSE")")
        XCTAssertTrue(gone, "\(title) does not close")
    }

    /// The way out is on the screen, whatever tools are open.
    private func inside(_ step: String, _ names: [String]) {
        let screen = app.windows.firstMatch.frame

        for name in names {
            let element = begins(name)
            let there = element.exists && screen.contains(element.frame)
            note("\(step): \(name) \(there ? "on the screen" : "OUTSIDE \(element.exists ? "\(element.frame)" : "")")")
            XCTAssertTrue(there, "\(step): \(name) is outside of the screen")
        }
    }

    private func onTheStartScreen() {
        start()
        XCTAssertTrue(button("New project").waitForExistence(timeout: 40))
        sleep(1)
    }

    /// The buttons of the start screen's bar; some are behind its "More" on a telephone.
    private func startMenu(_ entry: String) {
        let menu = button("New part")

        if !menu.exists || !menu.isHittable {
            for name in ["More", "overflow", "Show more"] where app.navigationBars.buttons[name].exists {
                app.navigationBars.buttons[name].firstMatch.tap()
                break
            }
        }

        XCTAssertTrue(menu.waitForExistence(timeout: 5), "no New part")
        menu.tap()
        let item = button(entry)
        XCTAssertTrue(item.waitForExistence(timeout: 5), "\(entry) is not in the menu")

        // iOS 27 does not report the open menu as still
        touch(item)
    }

    /// Touches the place where something was found: looking it up again can take minutes on a busy Mac.
    private func touch(_ element: XCUIElement) {
        let place = element.frame
        let origin = app.frame.origin
        app.coordinate(withNormalizedOffset: .zero)
            .withOffset(CGVector(dx: place.midX - origin.x, dy: place.midY - origin.y))
            .tap()
    }

    /// A button under a field that is still being typed in: the first touch has to count, whatever the keyboard
    /// and the sheet of an iPad do then.
    private func touchWhileTyping(_ element: XCUIElement, _ title: String, works: () -> Bool) {
        touch(element)

        if works() {
            note("\(title): the first touch counts")
            return
        }

        picture("\(title)-first-touch")
        touch(element)
        note("\(title): the first touch is LOST, the second \(works() ? "works" : "is lost too")")
        XCTFail("\(title): the first touch is lost")
    }

    // MARK: The start screen

    func testStartScreen() {
        onTheStartScreen()
        picture("start")

        if tap(button("Projects and locations"), "Projects and locations", brings: bar("Projects and locations")) {
            close("Projects and locations")
        }

        if tap(button("New project"), "New project", brings: bar("New project")) {
            close("New project")
        }

        if tap(button("Help"), "Help", brings: bar("Help")) {
            close("Help")
        }
    }

    // MARK: From nothing

    /// Looks for something in a library window and takes the first that is found.
    private func take(_ title: String, search field: String, _ text: String, _ button: String, brings result: XCUIElement) -> Bool {
        let search = app.textFields[field].firstMatch
        XCTAssertTrue(search.waitForExistence(timeout: 10), "\(title): nothing to search with")
        search.tap()
        search.typeText(text)
        let ok = bar(title).buttons[button].firstMatch
        let ready = expectation(for: NSPredicate(format: "enabled == true"), evaluatedWith: ok)
        XCTAssertEqual(XCTWaiter().wait(for: [ready], timeout: 60), .completed, "\(text) is not found")
        sleep(2)
        picture("\(title) \(text)")
        return tap(ok, "\(button) \(text)", brings: result)
    }

    /// The way of someone who never had a project: a name, two parts on the empty schematic, their footprints,
    /// a wire, the board with its size, the files for the factory, and saved as one file.
    func testNewProject() {
        let out = ["Start screen", "More", "Save", "Finish editing"]
        onTheStartScreen()

        guard tap(button("New project"), "New project", brings: bar("New project")) else { return }

        let name = app.textFields["Project name"].firstMatch
        name.tap()
        name.typeText("Lamp")

        guard tap(bar("New project").buttons["Create"].firstMatch, "Create", brings: app.staticTexts["The schematic is empty"])
        else { return }

        inside("empty schematic", out)

        for part in ["D1", "D2"] {
            if part == "D2" {
                tap(button("Add"), "Add", brings: button("Add symbol"))
            }

            guard tap(button("Add symbol"), "Add symbol for \(part)", brings: bar("Add symbol")),
                  take("Add symbol", search: "Search symbols", "LED", "Place", brings: begins("Undo: Add \(part)")),
                  tap(button("Choose footprint"), "Choose footprint for \(part)", brings: button("Choose from library")),
                  tap(button("Choose from library"), "Choose from library", brings: bar("Choose footprint")),
                  take("Choose footprint", search: "Search footprints", "LED_D5.0mm", "Choose", brings: bar("Symbol fields"))
            else { return }

            bar("Symbol fields").buttons["Apply"].firstMatch.tap()
            sleep(2)
            XCTAssertFalse(button("Choose footprint").exists, "\(part) still has no footprint")
            inside(part, out)
        }

        guard wireBetween() else { return }

        updateToBoard(out)
    }

    /// What is on the screen, four bytes for a pixel, and the pixels of a point.
    private func screenPixels() -> (pixels: [UInt8], width: Int, height: Int, scale: CGFloat) {
        let shot = app.windows.firstMatch.screenshot().image
        let width = Int(shot.size.width * shot.scale), height = Int(shot.size.height * shot.scale)
        var pixels = [UInt8](repeating: 0, count: width * height * 4)

        pixels.withUnsafeMutableBytes { bytes in
            guard let context = CGContext(data: bytes.baseAddress, width: width, height: height, bitsPerComponent: 8,
                                          bytesPerRow: width * 4, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                                          bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return }

            // UIKit draws from the top, and turned the way the screen is
            context.translateBy(x: 0, y: CGFloat(height))
            context.scaleBy(x: shot.scale, y: -shot.scale)
            UIGraphicsPushContext(context)
            shot.draw(at: .zero)
            UIGraphicsPopContext()
        }

        return (pixels, width, height, shot.scale)
    }

    /// The middle of the green socket of the sample board in 3D: the only thing of its colour.
    private func socket() -> CGPoint? {
        let (pixels, width, height, scale) = screenPixels()
        var xs: [Int] = [], ys: [Int] = []

        for y in stride(from: height / 6, to: height * 5 / 6, by: 3) {
            for x in stride(from: 0, to: width, by: 3) {
                let at = (y * width + x) * 4

                if pixels[at] < 60, pixels[at + 1] > 150, pixels[at + 2] < 130 {
                    xs.append(x)
                    ys.append(y)
                }
            }
        }

        guard xs.count > 50 else { return nil }

        xs.sort()
        ys.sort()
        return CGPoint(x: CGFloat(xs[xs.count / 2]) / scale, y: CGFloat(ys[ys.count / 2]) / scale)
    }

    /// Where long level lines in the colour of symbols are on the screen, a LED with its two pins being one:
    /// their left ends in points, from the top.
    private func symbolLines(below top: CGFloat) -> [CGPoint] {
        let (pixels, width, height, scale) = screenPixels()
        var found: [CGPoint] = []
        let shortest = Int(40 * scale)

        for y in stride(from: Int(top * scale), to: height * 9 / 10, by: 2) {
            var run = 0

            for x in 0..<width {
                let at = (y * width + x) * 4
                let isSymbol = (100...175).contains(pixels[at]) && pixels[at + 1] < 40 && pixels[at + 2] < 40
                run = isSymbol ? run + 1 : 0

                if run == shortest {
                    let start = CGPoint(x: CGFloat(x - run + 1) / scale, y: CGFloat(y) / scale)

                    if found.last.map({ start.y - $0.y > 20 }) ?? true {
                        found.append(start)
                    }
                }
            }
        }

        return found
    }

    /// Joins the left pins of the two parts, which lie one below the other, with a finger.
    private func wireBetween() -> Bool {
        let screen = app.windows.firstMatch
        let origin = screen.coordinate(withNormalizedOffset: .zero)

        func at(_ x: CGFloat, _ y: CGFloat) -> XCUICoordinate { origin.withOffset(CGVector(dx: x, dy: y)) }

        if app.buttons["Close"].firstMatch.exists {
            app.buttons["Close"].firstMatch.tap()
            sleep(1)
        }

        // both have to lie below the bars and the hint of the tool
        let bars: CGFloat = 240
        var lines = symbolLines(below: bars)

        for _ in 0..<4 where lines.count != 2 {
            let x = screen.frame.width * 0.85, y = screen.frame.height * 0.6
            at(x, y).press(forDuration: 0.05, thenDragTo: at(x, y + 110))
            sleep(1)
            lines = symbolLines(below: bars)
        }

        note("parts on the sheet: \(lines)")
        picture("two-parts")
        XCTAssertEqual(lines.count, 2, "two parts have to be on the screen")

        guard lines.count == 2, tap(button("Draw wire"), "Draw wire", brings: app.staticTexts["Draw from a pin or wire end"])
        else { return false }

        at(lines[0].x + 1, lines[0].y + 1).press(forDuration: 0.1, thenDragTo: at(lines[1].x + 1, lines[1].y + 1),
                                                 withVelocity: .slow, thenHoldForDuration: 0.2)
        let drawn = begins("Undo: Add wire").waitForExistence(timeout: 8)
        note("a wire from pin to pin: \(drawn ? "works" : "DOES NOTHING")")
        picture("wire")
        XCTAssertTrue(drawn, "no wire from pin to pin")
        button("Draw wire").tap()
        return drawn
    }

    /// "Update PCB from schematic" out of the schematic: the board's size, its parts, and what comes after.
    private func updateToBoard(_ out: [String]) {
        openMenu("Update PCB from schematic")
        let update = bar("Update PCB from schematic")
        XCTAssertTrue(update.buttons["Continue"].firstMatch.waitForExistence(timeout: 20), "it does not ask for the board's size")
        picture("board-start")

        guard tap(update.buttons["Continue"].firstMatch, "Continue", brings: update.buttons["Update PCB"].firstMatch)
        else { return }

        let changes = app.staticTexts.matching(NSPredicate(format: "label BEGINSWITH 'Changes to make'")).firstMatch
        XCTAssertTrue(changes.waitForExistence(timeout: 20), "no changes to make")
        let joined = app.staticTexts.matching(NSPredicate(format: "label CONTAINS 'Net-(D1-K)'")).firstMatch.exists
        note("the two parts are joined: \(joined)")
        XCTAssertTrue(joined, "the two parts are not joined")
        picture("changes")

        guard tap(update.buttons["Update PCB"].firstMatch, "Update PCB", brings: begins("Undo: Update PCB")) else { return }

        inside("new board", out)
        openMenu("Fabrication files")
        XCTAssertTrue(bar("Fabrication files").waitForExistence(timeout: 20), "no files for the factory")
        sleep(4)
        picture("fabrication")
        close("Fabrication files")

        guard tap(button("Save (unsaved changes)"), "Save", brings: button("Save as one file")) else { return }

        button("Save as one file").tap()
        XCTAssertTrue(saveHere("new-project"))
    }

    func testNewBoard() {
        onTheStartScreen()

        guard tap(button("New project"), "New project", brings: bar("New project")) else { return }

        let only = app.switches["Board only, without a schematic"].firstMatch
        XCTAssertTrue(only.waitForExistence(timeout: 5), "no choice for a board alone")
        only.coordinate(withNormalizedOffset: CGVector(dx: 0.93, dy: 0.5)).tap()
        sleep(1)
        picture("board-only")
        button("Create").tap()
        XCTAssertTrue(button("Search").waitForExistence(timeout: 30), "no board")
        sleep(2)

        if !button("Finish editing").exists {
            button("Edit").tap()
        }

        inside("new board", ["Start screen", "More", "Save", "Finish editing"])

        guard tap(button("Add footprint"), "Add footprint", brings: bar("Add footprint")) else { return }

        // the first one of the list is shown and can be placed
        let place = app.navigationBars["Add footprint"].buttons["Place"].firstMatch
        let ready = expectation(for: NSPredicate(format: "enabled == true"), evaluatedWith: place)
        XCTAssertEqual(XCTWaiter().wait(for: [ready], timeout: 20), .completed, "no footprint to place")
        sleep(1)
        picture("library")
        place.tap()
        let placed = begins("Undo:").waitForExistence(timeout: 15)
        note("place: \(placed ? "works" : "DOES NOTHING")")
        XCTAssertTrue(placed)
        sleep(1)
        picture("placed")
        inside("placed", ["Start screen", "More", "Save", "Finish editing"])
    }

    // MARK: The edit bars

    func testBoardTools() {
        launch("pic_programmer", ["-NetloomDemo", "edit"])
        let out = ["Start screen", "More", "Save", "Finish editing"]
        inside("editing", out)

        tap(begins("Undo:"), "Undo", brings: begins("Redo:"))
        tap(begins("Redo:"), "Redo", brings: begins("Undo:"))
        sleep(2)

        if tap(button("Reference and value"), "Reference and value", brings: bar("Reference and value")) {
            close("Reference and value")
        }

        tap(button("Flip to the other side"), "Flip", brings: begins("Undo:"))
        sleep(2)
        tap(begins("Delete:"), "Delete", brings: begins("Undo:"))
        sleep(2)

        for (tool, stop) in [("Draw tracks", "Stop drawing tracks"), ("Draw zone", "Stop drawing zone"),
                             ("Select several items", "Stop selecting several items")] {
            if tap(button(tool), tool, brings: button(stop)) {
                inside(tool, out)

                if tool == "Draw tracks" {
                    for size in ["Track width", "Via diameter and hole"] {
                        if tap(button(size), size, brings: button("From the net class")) {
                            button("From the net class").tap()
                            sleep(1)
                        }
                    }
                }

                tap(button(stop), stop, brings: button(tool))
            }
        }

        if tap(button("Text"), "Text", brings: bar("Add text")) {
            close("Add text")
        }

        if tap(button("Shape"), "Shape", brings: button("Rectangle")) {
            button("Rectangle").tap()
            let cancel = button("Cancel")
            XCTAssertTrue(cancel.waitForExistence(timeout: 5), "no bar for the shape")
            picture("Rectangle")
            inside("Rectangle", out + ["Cancel"])
            cancel.tap()
        }

        if tap(button("Board outline"), "Board outline", brings: bar("Board outline")) {
            close("Board outline")
        }

        tap(button("Finish editing"), "Finish editing", brings: button("Edit"))
    }

    func testSchematicTools() {
        launch("pic_programmer_sch", ["-NetloomDemo", "schedit"])
        let out = ["Start screen", "More", "Save", "Finish editing"]
        XCTAssertTrue(begins("Undo:").waitForExistence(timeout: 30), "no edit was made")
        inside("editing", out)

        tap(begins("Undo:"), "Undo", brings: begins("Redo:"))
        tap(begins("Redo:"), "Redo", brings: begins("Undo:"))
        sleep(2)

        if tap(button("Add"), "Add", brings: button("Add symbol")) {
            button("Add symbol").tap()
            XCTAssertTrue(bar("Add symbol").waitForExistence(timeout: 10), "no symbols")
            sleep(3)
            picture("Add symbol")
            close("Add symbol")
        }

        if tap(button("Add"), "Add again", brings: button("Add label")) {
            button("Add label").tap()
            let stop = button("Close")
            XCTAssertTrue(stop.waitForExistence(timeout: 5), "no hint for the label")
            picture("Add label")
            stop.tap()
        }

        if tap(button("Annotate"), "Annotate", brings: bar("Annotate Schematic")) {
            close("Annotate Schematic")
        }

        button("Draw wire").tap()
        sleep(1)
        picture("Draw wire")
        inside("Draw wire", out)
        button("Draw wire").tap()

        tap(button("Finish editing"), "Finish editing", brings: button("Edit"))
    }

    /// A sub-sheet with a file of its own, placed with a finger, and nets taken out of a bus.
    func testSheetsAndBuses() {
        launch("pic_programmer_sch", ["-NetloomDemo", "schedit"])
        XCTAssertTrue(begins("Undo:").waitForExistence(timeout: 30), "no edit was made")

        if tap(button("Add"), "Add", brings: button("Add sheet")) {
            button("Add sheet").tap()
            XCTAssertTrue(app.staticTexts["Tap where the sheet goes"].waitForExistence(timeout: 5), "no hint for the sheet")
            app.windows.firstMatch.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap()

            let field = app.textFields["Sheet name"].firstMatch
            XCTAssertTrue(field.waitForExistence(timeout: 10), "a tap asks for no name")
            field.tap()
            field.typeText("Amplifier")

            if tap(bar("Add sheet").buttons["Add"].firstMatch, "Add the sheet", brings: button("Open sheet")) {
                tap(button("Rename"), "Rename", brings: bar("Rename"))
                close("Rename")

                // nothing is selected on the sheet that comes
                if tap(button("Open sheet"), "Open sheet", brings: app.staticTexts["Editing: select a symbol, label or wire"]) {
                    // a telephone has the way up among the sheets
                    if button("Parent sheet").exists {
                        button("Parent sheet").tap()
                    } else {
                        button("Sheets").tap()
                        let root = app.collectionViews.buttons.firstMatch
                        XCTAssertTrue(root.waitForExistence(timeout: 5), "no list of the sheets")
                        root.tap()
                    }

                    sleep(3)
                    let new = app.windows.firstMatch.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
                    new.withOffset(CGVector(dx: 15, dy: 10)).tap()
                    let back = button("Open sheet").waitForExistence(timeout: 8)
                    note("up to the parent sheet: \(back ? "works" : "DOES NOTHING")")
                    picture("parent-sheet")
                    XCTAssertTrue(back, "no way back to the parent sheet")
                }
            }
        }

        launch("pic_programmer_sch", ["-NetloomDemo", "schbus"])

        if tap(button("Take nets out"), "Take nets out", brings: bar("Take nets out")) {
            scroll(to: button("D7"))
            button("D7").tap()
            tap(bar("Take nets out").buttons["Add"].firstMatch, "Take D7 out", brings: begins("Undo: Take D7"))
        }

        if tap(button("Add"), "Add again", brings: button("Draw bus")) {
            button("Draw bus").tap()
            XCTAssertTrue(app.staticTexts["Draw where the bus goes"].waitForExistence(timeout: 5), "no hint for the bus")
            picture("Draw bus")
            button("Close").tap()
            inside("buses", ["Start screen", "More", "Save", "Finish editing"])
        }
    }

    // MARK: Looking

    /// What is under the finger gets selected; pinching and measuring work.
    func testBoardByHand() {
        launch()
        let middle = app.windows.firstMatch.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
        middle.tap()
        let selected = button("Focus").waitForExistence(timeout: 6)
        note("tap on the board: \(selected ? "selects" : "SELECTS NOTHING")")
        picture("selected")
        XCTAssertTrue(selected)

        app.windows.firstMatch.pinch(withScale: 2.5, velocity: 2)
        sleep(1)
        picture("pinched")

        openMenu("Measure")
        XCTAssertTrue(button("Close measurement").waitForExistence(timeout: 5), "measuring does not start")
        middle.tap()
        middle.withOffset(CGVector(dx: 90, dy: 60)).tap()
        sleep(1)
        picture("measured")
        inside("measure", ["Start screen", "More", "Close measurement"])
        tap(button("Close measurement"), "Close measurement", brings: button("Search"))

        openMenu("Full screen")
        tap(button("Exit full screen"), "Exit full screen", brings: button("Search"))
    }

    /// The buttons under the 3D view.
    func test3DButtons() {
        launch()
        enter3D()

        for name in ["View from bottom", "View from top", "View at an angle", "Fit"] {
            let element = button(name)
            XCTAssertTrue(element.exists, "\(name) is not there")
            touch(element)
            sleep(2)
            picture(name)
        }

        inside("3D", ["Start screen", "More", "Close the 3D view"])

        guard let part = socket() else {
            picture("no-socket")
            XCTFail("the green socket is not on the screen")
            return
        }

        app.windows.firstMatch.coordinate(withNormalizedOffset: .zero).withOffset(CGVector(dx: part.x, dy: part.y)).tap()
        let selected = button("Focus").waitForExistence(timeout: 6)
        note("tap on a part: \(selected ? "selects" : "SELECTS NOTHING")")
        picture("part")
        XCTAssertTrue(selected, "a tap on a part selects nothing in 3D")
    }

    // MARK: Parts

    func testPartFromDimensions() {
        onTheStartScreen()
        startMenu("From package dimensions")
        let came = bar("New part").waitForExistence(timeout: 10)
        note("new part: \(came ? "opens" : "DOES NOT OPEN")")
        sleep(2)
        picture("new-part")
        XCTAssertTrue(came)
        close("New part")
    }

    /// Draws a pad and a rectangle, takes one back, and leaves without saving.
    func testEmptyFootprint() {
        editPart("Empty footprint", ["Pad", "Rectangle"])
    }

    func testEmptySymbol() {
        editPart("Empty symbol", ["Pin", "Rectangle"])
    }

    private func editPart(_ entry: String, _ tools: [String]) {
        onTheStartScreen()
        startMenu(entry)
        let undo = app.navigationBars.buttons["Undo"].firstMatch
        XCTAssertTrue(undo.waitForExistence(timeout: 15), "\(entry) does not open")
        sleep(1)
        picture("empty")
        inside(entry, ["Close", "Save"])
        let sheet = app.windows.firstMatch

        for (i, tool) in tools.enumerated() {
            let element = button(tool)
            XCTAssertTrue(element.waitForExistence(timeout: 5), "no tool \(tool)")
            element.tap()
            sheet.coordinate(withNormalizedOffset: CGVector(dx: 0.3, dy: 0.25 + 0.06 * Double(i))).tap()

            if tool == "Rectangle" {
                sheet.coordinate(withNormalizedOffset: CGVector(dx: 0.45, dy: 0.42)).tap()
            }

            sleep(1)
            note("\(tool): \(undo.isEnabled ? "drawn" : "DRAWS NOTHING")")
            XCTAssertTrue(undo.isEnabled, "\(tool) draws nothing")

            if element.isSelected {
                element.tap()
            }
        }

        picture("drawn")
        undo.tap()
        sleep(1)
        let redo = app.navigationBars.buttons["Redo"].firstMatch
        note("undo: \(redo.isEnabled ? "works" : "DOES NOTHING")")
        XCTAssertTrue(redo.isEnabled)

        app.navigationBars.buttons["Close"].firstMatch.tap()
        let leave = button("Continue without saving")
        XCTAssertTrue(leave.waitForExistence(timeout: 6), "it does not ask")
        leave.tap()
        let gone = undo.waitForNonExistence(timeout: 8)
        note("leave: \(gone ? "works" : "STAYS")")
        XCTAssertTrue(gone)
    }

    // MARK: Sheets with pages

    func testBoardSetupPages() {
        launch()
        openMenu("Board setup")
        XCTAssertTrue(bar("Board setup").waitForExistence(timeout: 10))

        for page in ["Net classes", "Sizes", "Constraints"] {
            let element = button(page)
            XCTAssertTrue(element.waitForExistence(timeout: 5), "no page \(page)")
            element.tap()
            sleep(1)
            note("\(page): \(element.isSelected ? "opens" : "DOES NOT OPEN")")
            picture(page)
            XCTAssertTrue(element.isSelected)
        }

        close("Board setup")
    }

    /// Another title and paper on every sheet; the form shows them again.
    func testPageSettings() {
        launch("pic_programmer_sch", ["-NetloomDemo", "page"])
        XCTAssertTrue(bar("Page settings").waitForExistence(timeout: 30), "no page settings")

        let title = app.textFields["Title"].firstMatch
        XCTAssertTrue(title.waitForExistence(timeout: 5), "no field for the title")
        let date = app.textFields["Date"].firstMatch
        let before = date.value as? String ?? ""
        title.tap()
        title.typeText(" two")
        touchWhileTyping(button("Today"), "Today") {
            for _ in 0..<8 where (date.value as? String ?? "") == before {
                sleep(1)
            }

            return (date.value as? String ?? "") != before
        }
        picture("page-settings")
        bar("Page settings").buttons["Apply"].firstMatch.tap()
        XCTAssertTrue(begins("Undo:").waitForExistence(timeout: 10), "no edit was made")

        if tap(button("More"), "More", brings: button("Page settings")) {
            button("Page settings").tap()
            XCTAssertTrue(title.waitForExistence(timeout: 10), "the page settings do not open again")
            XCTAssertTrue((title.value as? String ?? "").contains("two"), "the title is \(title.value ?? "nothing")")
            close("Page settings")
        }
    }

    /// A calculator from the start screen: another current, another width.
    func testCalculators() {
        onTheStartScreen()

        guard tap(button("Calculators"), "Calculators", brings: bar("Calculators")),
              tap(button("Track width"), "Track width", brings: bar("Track width")) else { return }

        let current = app.textFields["Current"].firstMatch
        let resistance = app.descendants(matching: .any).matching(NSPredicate(format: "label BEGINSWITH %@", "Resistance")).firstMatch
        XCTAssertTrue(current.waitForExistence(timeout: 5), "no field for the current")
        XCTAssertTrue(resistance.waitForExistence(timeout: 5), "no result")
        let before = resistance.label
        current.tap()
        current.typeText("2")
        picture("calculator")
        note("calculator: \(before) -> \(resistance.label)")
        XCTAssertNotEqual(resistance.label, before, "the result does not follow the current")

        let start = button("Start values")
        scroll(to: start)
        XCTAssertTrue(start.isEnabled, "the typed current is no change")
        // with the start values back there is nothing left for it to do
        touchWhileTyping(start, "Start values") {
            for _ in 0..<8 where start.isEnabled {
                sleep(1)
            }

            return !start.isEnabled
        }

        bar("Track width").buttons.firstMatch.tap()
        XCTAssertTrue(bar("Calculators").waitForExistence(timeout: 8), "no way back to the list")
        close("Calculators")
    }

    /// A logo on the board: another width, the other colour and back, then placed and undone.
    func testPicture() {
        launch("pic_programmer", ["-NetloomPanel", "picture", "-NetloomPictureDemo", "YES"])
        XCTAssertTrue(bar("Picture on the board").waitForExistence(timeout: 30), "no picture sheet")

        let size = app.descendants(matching: .any).matching(NSPredicate(format: "label BEGINSWITH %@", "Size")).firstMatch
        let width = app.textFields["Width"].firstMatch
        XCTAssertTrue(width.waitForExistence(timeout: 5), "no field for the width")
        sleep(3)
        scroll(to: size)
        XCTAssertTrue(size.waitForExistence(timeout: 20), "nothing was drawn")
        let before = size.label

        for _ in 0..<6 where !(width.exists && width.isHittable) {
            app.swipeDown(velocity: .slow)
        }

        width.tap()
        width.typeText("5")
        sleep(2)
        scroll(to: size)
        picture("picture-wider")
        note("picture: \(before) -> \(size.label)")
        XCTAssertNotEqual(size.label, before, "the size does not follow the width")

        let place = button("Place on the board")

        for _ in 0..<4 where !(place.exists && place.isHittable) {
            app.swipeUp()
        }

        XCTAssertTrue(place.waitForExistence(timeout: 8), "no way onto the board")
        touchWhileTyping(place, "Place on the board") { begins("Undo:").waitForExistence(timeout: 12) }

        guard begins("Undo:").exists else { return }

        picture("picture-placed")
        XCTAssertFalse(bar("Picture on the board").exists, "the sheet stays")
        begins("Undo:").tap()
    }

    /// Calculated from the sheet; the map then stands on the board with its bar.
    func testVoltageDrop() {
        launch("ecc83-pp", ["-NetloomPanel", "voltagedrop", "-NetloomFlowDemo", "sheet"])
        XCTAssertTrue(bar("Voltage drop").waitForExistence(timeout: 30), "no voltage drop sheet")
        picture("voltage-drop")

        let largest = app.staticTexts.matching(NSPredicate(format: "label BEGINSWITH %@", "Largest drop")).firstMatch
        guard tap(button("Calculate"), "Calculate", brings: largest) else { return }

        note("voltage drop: \(largest.label)")
        XCTAssertFalse(bar("Voltage drop").exists, "the sheet stays")
        let limit = app.staticTexts.matching(NSPredicate(format: "label BEGINSWITH %@", "≥")).firstMatch
        tap(button("Current density"), "Current density", brings: limit)

        guard tap(button("Change values"), "Change values", brings: bar("Voltage drop")) else { return }

        close("Voltage drop")
        button("Close").tap()
        XCTAssertTrue(largest.waitForNonExistence(timeout: 8), "the map stays")
    }

    // MARK: Held sideways

    func testSideways() {
        XCUIDevice.shared.orientation = .landscapeLeft
        launch("pic_programmer", ["-NetloomDemo", "edit"])
        let out = ["Start screen", "More", "Save", "Finish editing"]
        picture("sideways")
        inside("sideways", out)
        XCUIDevice.shared.orientation = .portrait
        sleep(3)
        picture("upright")
        inside("upright again", out)
    }

    override func tearDown() {
        XCUIDevice.shared.orientation = .portrait
        super.tearDown()
    }
}
