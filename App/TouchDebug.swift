// Trial branch only: logs which view and which recognizers get a touch.
import UIKit

enum TouchDebug {
    static let on = UserDefaults.standard.bool(forKey: "NetloomTouchLog")

    static let oldButtons = UserDefaults.standard.bool(forKey: "NetloomOldButtons")

    static func log(_ text: @autoclosure () -> String) {
        if on { NSLog("%@", "TOUCHLOG " + text()) }
    }

    static func start() {
        guard UserDefaults.standard.bool(forKey: "NetloomTouchLog"),
              let a = class_getInstanceMethod(UIWindow.self, #selector(UIWindow.sendEvent(_:))),
              let b = class_getInstanceMethod(UIWindow.self, #selector(UIWindow.nl_sendEvent(_:))) else { return }
        method_exchangeImplementations(a, b)
    }

    static func recognizers(_ touch: UITouch) -> String {
        (touch.gestureRecognizers ?? []).map {
            "\(type(of: $0))@\($0.view.map { String(describing: type(of: $0)).prefix(40) } ?? "-")=\($0.state.rawValue)"
        }.joined(separator: " ")
    }
}

extension UIWindow {
    @objc func nl_sendEvent(_ event: UIEvent) {
        nl_sendEvent(event)

        guard event.type == .touches, let touches = event.allTouches else { return }

        for touch in touches where touch.phase == .began || touch.phase == .ended || touch.phase == .cancelled {
            let p = touch.location(in: self)
            var chain: [String] = []
            var view: UIView? = touch.view

            while let v = view, chain.count < 7 {
                chain.append(String(String(describing: type(of: v)).prefix(60)))
                view = v.superview
            }

            NSLog("%@", "TOUCHLOG phase \(touch.phase.rawValue) at \(Int(p.x)),\(Int(p.y)) window \(type(of: self)) level \(windowLevel.rawValue) view \(chain.joined(separator: " < ")) || \(TouchDebug.recognizers(touch))")
        }
    }
}
