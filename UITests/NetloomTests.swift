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
        // Without the system's log on the console: XCTest writes to it for every element it looks at, inside
        // the app, and on a busy Mac it waited minutes for that (seen in the spindumps of failed tests).
        app.launchEnvironment["OS_ACTIVITY_MODE"] = "disable"
        app.launchEnvironment["OS_ACTIVITY_DT_MODE"] = "NO"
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
        let item = button(entry)

        // an iPad has room for some of them in the bar itself
        if item.exists, item.isHittable {
            item.tap()
            return
        }

        button("More").tap()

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

    /// Answers "Where should it be saved?" and says whether the file was written.
    @discardableResult
    func saveHere(_ what: String) -> Bool {
        let here = app.alerts.buttons["In Netloom's folder"].firstMatch
        let asked = here.waitForExistence(timeout: 15)
        picture("\(what)-asks")
        XCTAssertTrue(asked, "\(what): it does not ask where")

        guard asked else {
            note("\(what): DOES NOT ASK WHERE")
            return false
        }

        let before = saved()
        here.tap()
        var written = false

        for _ in 0..<40 where !written {
            usleep(250_000)
            written = saved().count > before.count
        }

        // over a sheet a message says so, else the board's screen does
        let told = app.descendants(matching: .any).matching(NSPredicate(format: "label BEGINSWITH 'Saved'")).firstMatch
        let seen = told.waitForExistence(timeout: 5)
        picture("\(what)-saved")

        if app.alerts.buttons["OK"].exists {
            app.alerts.buttons["OK"].firstMatch.tap()
        }

        if NetloomTests.documents == nil {
            written = seen
        }

        // the message goes away by itself: on a slow machine it can be gone before the test has looked
        if !seen {
            note("\(what): the message was not seen")
        }

        note("\(what): \(written ? "saved as \(saved().subtracting(before).sorted())" : "NOT SAVED")")
        XCTAssertTrue(written, "\(what) was not saved")
        return written
    }

    /// The names in Netloom's folder. In the simulator the test sees the app's files.
    func saved() -> Set<String> {
        guard let folder = NetloomTests.documents else { return [] }

        return Set((try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? [])
    }

    /// The app's Documents folder, beside the test's own container. It gets another path when the app is installed
    /// again, so it is looked up anew once it is gone.
    static var documents: URL? {
        if let known, FileManager.default.fileExists(atPath: known.path) {
            return known
        }

        known = findDocuments()
        return known
    }

    private static var known: URL?

    private static func findDocuments() -> URL? {
        let containers = URL(fileURLWithPath: NSHomeDirectory()).deletingLastPathComponent()
        let all = (try? FileManager.default.contentsOfDirectory(at: containers, includingPropertiesForKeys: nil)) ?? []

        for container in all {
            let about = container.appendingPathComponent(".com.apple.mobile_container_manager.metadata.plist")

            if NSDictionary(contentsOf: about)?["MCMMetadataIdentifier"] as? String == "io.github.hitaf001.netloom" {
                return container.appendingPathComponent("Documents")
            }
        }

        return nil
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
