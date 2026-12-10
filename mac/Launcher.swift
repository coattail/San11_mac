import AppKit
import Foundation
import UniformTypeIdentifiers

final class Launcher: NSObject, NSApplicationDelegate {
    private let files = FileManager.default
    private let support = FileManager.default.homeDirectoryForCurrentUser
        .appendingPathComponent("Library/Application Support/San11Mac")
    private var task: Process?
    private var progress: NSWindow?
    private var timer: Timer?
    private var quitting = false

    func applicationDidFinishLaunching(_ notification: Notification) {
        let menu = NSMenu()
        let item = NSMenuItem()
        menu.addItem(item)
        let submenu = NSMenu()
        item.submenu = submenu
        submenu.addItem(withTitle: "匯入遊戲資料…", action: #selector(importAndPlay), keyEquivalent: "")
        submenu.addItem(withTitle: "匯入遊戲和繁中對話…", action: #selector(importWithTranslation), keyEquivalent: "")
        submenu.addItem(withTitle: "開啟存檔資料夾", action: #selector(openSaves), keyEquivalent: "")
        submenu.addItem(withTitle: "開啟遊戲日誌", action: #selector(openLogs), keyEquivalent: "")
        submenu.addItem(.separator())
        submenu.addItem(withTitle: "結束三國志11", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        NSApp.mainMenu = menu

        if files.fileExists(atPath: support.appendingPathComponent("Imported/Game/san11pk.exe").path)
            && !NSEvent.modifierFlags.contains(.option) {
            play()
        } else {
            importAndPlay()
        }
    }

    private func choose(_ title: String, message: String, directory: Bool,
                        types: [UTType] = []) -> URL? {
        let dialog = NSOpenPanel()
        dialog.title = title
        dialog.message = message
        dialog.canChooseDirectories = directory
        dialog.canChooseFiles = !directory
        dialog.allowedContentTypes = types
        dialog.allowsMultipleSelection = false
        return dialog.runModal() == .OK ? dialog.url : nil
    }

    @objc private func importAndPlay() { importGame(requireTranslation: false) }
    @objc private func importWithTranslation() { importGame(requireTranslation: true) }

    private func importGame(requireTranslation: Bool) {
        guard task == nil else { return showError("請先退出遊戲，再匯入資料。") }
        guard let pc = choose("選擇 PC 版遊戲資料夾",
                              message: "開啟包含 san11pk.exe 和 Media 的繁中威力加強版安裝資料夾。",
                              directory: true) else {
            if !files.fileExists(atPath: support.appendingPathComponent("Imported").path) {
                NSApp.terminate(nil)
            }
            return
        }
        let dialog = NSAlert()
        dialog.messageText = "要匯入 PS2 的八個任務嗎？"
        dialog.informativeText = "請準備日版威力加強版 SLPM-66701 1.01 的自備 ISO 或 S11PKRES.BIN。"
        dialog.addButton(withTitle: "選擇 PS2 檔案")
        dialog.addButton(withTitle: "只匯入 PC 版")
        dialog.addButton(withTitle: "匯入 PS2 和繁中對話")
        dialog.addButton(withTitle: "取消")
        var disc: URL?
        let selection = requireTranslation ? NSApplication.ModalResponse.alertFirstButtonReturn : dialog.runModal()
        switch selection {
        case .alertFirstButtonReturn, .alertThirdButtonReturn:
            disc = choose("選擇 PS2 原始資料", message: "選擇 ISO 或 S11PKRES.BIN。", directory: false)
            if disc == nil { NSApp.terminate(nil); return }
        case .alertSecondButtonReturn: break
        default: NSApp.terminate(nil); return
        }

        var options = [pc.path, "--support", support.path]
        if let disc = disc { options += ["--ps2", disc.path] }
        if requireTranslation || selection == .alertThirdButtonReturn {
            guard let text = choose("選擇繁中對話 JSON", message: "請使用保留控制符的 225 則對話檔。",
                                    directory: false, types: [.json]) else { NSApp.terminate(nil); return }
            options += ["--translation", text.path]
        }
        showProgress("正在檢查版本並匯入本機遊戲資料…")
        run("Importer/san11-import", options) { status, output in
            if status == 0 { self.play() }
            else {
                self.showError(output.isEmpty ? "匯入失敗。請確認選取了完整的遊戲資料夾。" : output)
                NSApp.terminate(nil)
            }
        }
    }

    private func play() {
        showProgress("正在準備遊戲。首次啟動會解壓縮 Metal 執行環境…")
        run("launch.sh", [support.path], shell: true) { status, _ in
            if status != 0 {
                let text = status == 10 ? "此安裝包需要 Apple 晶片和 macOS 27 或更新版本。"
                    : "請開啟遊戲日誌查看詳細錯誤。"
                self.showError(text)
            }
            NSApp.terminate(nil)
        }
        timer = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { [weak self] _ in
            guard let self = self else { return }
            let url = self.support.appendingPathComponent("run.state")
            if (try? String(contentsOf: url, encoding: .utf8))?.trimmingCharacters(in: .whitespacesAndNewlines) == "ready" {
                self.progress?.orderOut(nil)
                self.timer?.invalidate()
            }
        }
    }

    private func run(_ file: String, _ arguments: [String], shell: Bool = false,
                     completion: @escaping (Int32, String) -> Void) {
        let url = Bundle.main.resourceURL!.appendingPathComponent(file)
        let process = Process()
        process.executableURL = shell ? URL(fileURLWithPath: "/bin/bash") : url
        process.arguments = shell ? [url.path] + arguments : arguments
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        process.terminationHandler = { [weak self] process in
            let bytes = pipe.fileHandleForReading.readDataToEndOfFile()
            let message = String(decoding: bytes.suffix(4096), as: UTF8.self)
            DispatchQueue.main.async {
                guard let self = self else { return }
                self.task = nil
                self.timer?.invalidate()
                self.progress?.orderOut(nil)
                if !self.quitting { completion(process.terminationStatus, message) }
            }
        }
        do { try process.run(); task = process }
        catch { showError(error.localizedDescription) }
    }

    private func showProgress(_ text: String) {
        progress?.orderOut(nil)
        let window = NSWindow(contentRect: CGRect(x: 0, y: 0, width: 435, height: 110),
                              styleMask: [.titled], backing: .buffered, defer: false)
        window.title = "三國志11 Mac"
        let spinner = NSProgressIndicator(frame: CGRect(x: 24, y: 39, width: 28, height: 28))
        spinner.style = .spinning
        spinner.startAnimation(nil)
        let label = NSTextField(wrappingLabelWithString: text)
        label.frame = CGRect(x: 65, y: 28, width: 345, height: 45)
        window.contentView?.addSubview(spinner)
        window.contentView?.addSubview(label)
        window.center()
        window.makeKeyAndOrderFront(nil)
        progress = window
    }

    private func showError(_ message: String) {
        let alert = NSAlert()
        alert.messageText = "三國志11 Mac"
        alert.informativeText = message
        alert.addButton(withTitle: "關閉")
        alert.runModal()
    }

    @objc private func openSaves() {
        NSWorkspace.shared.open(support.appendingPathComponent("Saves/Koei/San11 Tc/SaveData"))
    }

    @objc private func openLogs() {
        NSWorkspace.shared.open(support.appendingPathComponent("Logs/game.log"))
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        quitting = true
        if let task = task, task.isRunning { task.terminate() }
        return .terminateNow
    }
}

let app = NSApplication.shared
let launcher = Launcher()
app.delegate = launcher
app.setActivationPolicy(.regular)
app.run()
