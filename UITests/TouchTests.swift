// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import XCTest

/// Taps the buttons of the floating bars like a finger does, over the 2D board and over the 3D view:
/// a screenshot shows a button, only a tap shows that it does something.
final class TouchTests: NetloomTests {
    private func check(_ title: String, _ result: XCUIElement) {
        let element = button(title)
        XCTAssertTrue(element.exists, "\(title) is not there")
        note("\(title): frame \(element.frame) hittable \(element.isHittable) enabled \(element.isEnabled)")
        touch(element)
        var worked = result.waitForExistence(timeout: 6)
        note("\(title): \(worked ? "works" : "DOES NOTHING")")
        picture("\(title)-after")

        if !worked {
            touch(element, 0.02)
            worked = result.waitForExistence(timeout: 4)
            note("\(title): short tap \(worked ? "works" : "does nothing")")

            if !worked {
                touch(element, 0.8)
                usleep(300_000)
                picture("\(title)-held")
                note("\(title): held")
            }

            XCTFail("\(title) does nothing")
        }
    }

    private func checkAll(in3D: Bool, _ title: String, _ result: @autoclosure () -> XCUIElement) {
        launch()

        if in3D {
            enter3D()
        }

        picture("\(title)-before")
        check(title, result())
    }

    /// This sample has a schematic too, and opens with it.
    private func schematic(in3D: Bool) {
        launch("pic_programmer_sch")
        check("Board", button("Schematic"))
        sleep(2)

        if in3D {
            enter3D()
        }

        picture("Schematic-before")
        check("Schematic", button("Board"))
    }

    func test2DSearch() { checkAll(in3D: false, "Search", app.navigationBars["Search"]) }
    func test2DLayers() { checkAll(in3D: false, "Layers", app.navigationBars["Layers"]) }
    func test2DEdit() { checkAll(in3D: false, "Edit", button("Finish editing")) }
    func test2DSchematic() { schematic(in3D: false) }

    func test3DSearch() { checkAll(in3D: true, "Search", app.navigationBars["Search"]) }
    func test3DLayers() { checkAll(in3D: true, "Layers", app.navigationBars["Layers"]) }
    func test3DEdit() { checkAll(in3D: true, "Edit", button("Finish editing")) }
    func test3DSchematic() { schematic(in3D: true) }
    func test3DStartScreen() { checkAll(in3D: true, "Start screen", button("New project")) }

    /// The menu is longer than the telephone: it is known by an entry it shows without scrolling.
    func test3DMore() { checkAll(in3D: true, "More", button("Project in one file")) }

    /// Touch and hold shows the name and does nothing else.
    func test2DHold() {
        launch()
        touch(button("Search"), 0.9)
        usleep(400_000)
        picture("Search-held")
        let opened = app.navigationBars["Search"].waitForExistence(timeout: 2)
        note("hold: \(opened ? "OPENS SEARCH" : "only the name")")
        XCTAssertFalse(opened)
        check("Search", app.navigationBars["Search"])
    }

    /// Opens an entry of the More menu and waits for its sheet.
    private func open(_ entry: String, _ title: String? = nil) -> Bool {
        openMenu(entry)
        let bar = title.map { app.navigationBars[$0].firstMatch } ?? app.navigationBars.firstMatch
        let came = bar.waitForExistence(timeout: 10)
        note("menu \(entry): \(came ? "opens" : "DOES NOT OPEN")")
        sleep(1)
        picture("menu-\(entry)")
        XCTAssertTrue(came, "\(entry) does not open")
        return came
    }

    private func step() {
        guard open("3D model (STEP)") else { return }

        let save = button("Save")
        let ready = expectation(for: NSPredicate(format: "enabled == true"), evaluatedWith: save)
        let made = XCTWaiter().wait(for: [ready], timeout: 90) == .completed
        note("STEP file: \(made ? "made" : "NOT MADE")")
        picture("step-made")
        XCTAssertTrue(made)

        guard made else { return }

        save.tap()
        saveHere("step")
        XCTAssertTrue(app.navigationBars["3D model (STEP)"].exists, "the sheet is gone")
    }

    func test2DStep() {
        launch()
        step()
    }

    func test3DStep() {
        launch()
        enter3D()
        step()
    }

    private static let views = ["Info", "Design check", "Fabrication files", "PDF output"]
    private static let tools = ["Impedance", "Voltage drop", "Antenna", "Picture", "Board setup", "Help"]

    private func menu(_ entries: [String]) {
        for entry in entries {
            if open(entry) {
                sleep(2)
                let close = ["Done", "Close", "Cancel"].map { button($0) }.first { $0.exists }

                if let close {
                    close.tap()
                } else {
                    app.swipeDown(velocity: .fast)
                }

                sleep(2)
                let gone = !app.navigationBars.firstMatch.exists
                note("menu \(entry): \(gone ? "closes" : "DOES NOT CLOSE")")

                if !gone {
                    picture("menu-\(entry)-stays")
                    return
                }
            } else {
                return
            }
        }
    }

    // in halves: one long run is more than a slow Mac takes
    func test2DMenu() {
        launch()
        menu(Self.views)
    }

    func test2DMenuTools() {
        launch()
        menu(Self.tools)
    }

    func test3DMenu() {
        launch()
        enter3D()
        menu(Self.views)
    }

    func test3DMenuTools() {
        launch()
        enter3D()
        menu(Self.tools)
    }

    /// The buttons at the bottom belong to the 3D view itself.
    func test3DClose() {
        launch()
        enter3D()
        touch(button("Close the 3D view"))
        sleep(2)
        let gone = !button("Close the 3D view").exists
        note("Close the 3D view: \(gone ? "works" : "DOES NOTHING")")
        XCTAssertTrue(gone)
    }
}
