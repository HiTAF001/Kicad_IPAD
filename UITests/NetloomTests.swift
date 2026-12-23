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

    /// Taps an entry of the More menu. The menu is longer than a telephone's screen; what is below
    /// is only there once it is scrolled to.
    func openMenu(_ entry: String) {
        button("More").tap()
        let item = button(entry)

        for _ in 0..<4 where !item.waitForExistence(timeout: 2) {
            app.collectionViews.firstMatch.swipeUp(velocity: .slow)
        }

        XCTAssertTrue(item.exists, "\(entry) is not in the menu")

        if item.exists {
            item.tap()
        }
    }

    /// Into 3D the way a user goes: More, 3D view.
    func enter3D() {
        openMenu("3D view")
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
