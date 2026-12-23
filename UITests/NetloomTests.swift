// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import XCTest

/// What the touch tests share: starting the app, touching like a finger does, notes and pictures.
/// The lines beginning with TOUCH come out in the workflow's result.
class NetloomTests: XCTestCase {
    var app: XCUIApplication!

    override func setUp() {
        continueAfterFailure = true
    }

    /// Starts the app new; nothing of an earlier test is kept but its files.
    func start(_ arguments: [String] = []) {
        app = XCUIApplication()
        app.launchArguments = ["-AppleLanguages", "(en)", "-AppleLocale", "en_US"] + arguments
        app.launch()
    }

    /// With a sample board open.
    func launch(_ sample: String = "pic_programmer", _ arguments: [String] = []) {
        start(["-NetloomOpenSample", sample] + arguments)
        XCTAssertTrue(button("Search").waitForExistence(timeout: 60), "the sample did not open")
        sleep(3)
    }

    func button(_ name: String) -> XCUIElement {
        app.buttons[name].firstMatch
    }

    /// Into 3D the way a user goes: More, 3D view.
    func enter3D() {
        button("More").tap()
        let item = button("3D view")
        XCTAssertTrue(item.waitForExistence(timeout: 5), "no 3D view in the More menu")
        item.tap()
        XCTAssertTrue(button("Close the 3D view").waitForExistence(timeout: 20), "the 3D view did not open")
        sleep(6)
    }

    /// A finger stays on the glass for about a tenth of a second.
    func touch(_ element: XCUIElement, _ seconds: Double = 0.1) {
        element.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).press(forDuration: seconds)
    }

    func note(_ text: String) {
        print("TOUCH \(name) \(text)")
    }

    func picture(_ title: String) {
        let shot = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        shot.name = title
        shot.lifetime = .keepAlways
        add(shot)
    }
}
