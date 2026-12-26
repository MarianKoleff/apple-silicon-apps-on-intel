// Install Apple Silicon Apps on Intel Mac: the window. The work is done by payload/install.sh, whose output lines this reads.
import AppKit
import SwiftUI

enum Page: Int, CaseIterable {
    case introduction, components, installation, summary
    var title: String { ["Introduction", "Components", "Installation", "Summary"][rawValue] }
}

enum PartState { case waiting, working, finished, failed }

struct Part: Identifiable {
    let id: Int
    let title: String, about: String, size: String
    var present = false             // before the installation
    var state = PartState.waiting
    var text = ""
}

@MainActor
final class Installer: ObservableObject {
    static let shared = Installer()
    @Published var page = Page.introduction
    @Published var parts = Installer.allParts
    @Published var bytes = 0.0
    @Published var total = 0.0
    @Published var speed = 0.0      // bytes per second over the last half minute
    @Published var running = false
    @Published var stopping = false
    @Published var blocked: String?  // this Mac cannot be used at all
    @Published var checked = false
    @Published var freeSpace = ""
    @Published var result = ""
    @Published var succeeded = false
    private var process: Process?
    private var pending = ""
    private var samples: [(Date, Double)] = []
    private var awake: NSObjectProtocol?
    private var log: FileHandle?

    static let allParts = [
        Part(id: 1, title: "Apple’s Command Line Tools", about: "Needed to prepare apps. macOS asks you to click Install.", size: "about 1 GB download"),
        Part(id: 2, title: "Apple Silicon App Converter", about: "The app you drag Apple silicon apps into, with the runtime that starts them.", size: "8 MB"),
        Part(id: 3, title: "Apple’s ARM system libraries", about: "Downloaded from Apple. Converted apps need them to run.", size: "5.8 GB"),
        Part(id: 4, title: "Test", about: "Converts and starts a tiny Apple silicon app to see that everything works.", size: ""),
    ]
    static let home = ProcessInfo.processInfo.environment["HOME"] ?? NSHomeDirectory()
    static let logFile = URL(fileURLWithPath: home + "/Library/Logs/HaoApps/install.log")
    /// Where install.sh found or put it ("@C at PATH").
    static var converter = URL(fileURLWithPath: home + "/Applications/Apple Silicon App Converter.app")
    static let version = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? ""

    // MARK: running install.sh

    private func run(_ arguments: [String], line: @escaping (String) -> Void, end: @escaping () -> Void) {
        guard let script = Bundle.main.path(forResource: "install", ofType: "sh", inDirectory: "payload") else {
            line("FAILED: The installer is incomplete. Get a fresh copy."); end(); return
        }
        let p = Process(), pipe = Pipe()
        p.executableURL = URL(fileURLWithPath: "/bin/bash")
        p.arguments = [script] + arguments
        p.standardOutput = pipe; p.standardError = pipe; p.standardInput = FileHandle.nullDevice
        do { try p.run() } catch { line("FAILED: \(error.localizedDescription)"); end(); return }
        process = p; pending = ""
        Task.detached {
            let h = pipe.fileHandleForReading
            while true {
                let d = h.availableData
                if d.isEmpty { break }
                let s = String(decoding: d, as: UTF8.self)
                await MainActor.run {
                    self.pending += s
                    var lines = self.pending.components(separatedBy: "\n")
                    self.pending = lines.removeLast()
                    lines.forEach(line)
                }
            }
            p.waitUntilExit()
            await MainActor.run { self.process = nil; end() }
        }
    }

    func check() {
        checked = false; blocked = nil; parts = Self.allParts
        run(["--check"], line: { l in
            if l.hasPrefix("FAILED: ") { self.blocked = String(l.dropFirst(8)) }
            let w = l.split(separator: " ", maxSplits: 2).map(String.init)
            guard w.count == 3, w[0] == "@C" else { return }
            switch w[1] {
            case "tools": self.parts[0].present = w[2] == "yes"
            case "converter": self.parts[1].text = w[2] == "no" ? "" : w[2]
            case "libraries": self.parts[2].present = w[2] == "yes"
            case "at": Self.converter = URL(fileURLWithPath: w[2])
            case "free": self.freeSpace = w[2] + " GB"
            default: break
            }
        }, end: { self.checked = true })
    }

    func install() {
        page = .installation; running = true; stopping = false; result = ""; succeeded = false
        bytes = 0; total = 0; speed = 0; samples = []
        for k in parts.indices { parts[k].state = .waiting; parts[k].text = "" }
        try? FileManager.default.createDirectory(at: Self.logFile.deletingLastPathComponent(), withIntermediateDirectories: true)
        FileManager.default.createFile(atPath: Self.logFile.path, contents: Data("Installer \(Self.version), \(Date())\n".utf8))
        log = try? FileHandle(forWritingTo: Self.logFile); _ = try? log?.seekToEnd()
        awake = ProcessInfo.processInfo.beginActivity(options: [.userInitiated, .idleSystemSleepDisabled], reason: "Installing")
        run([], line: read, end: ended)
    }

    private func read(_ l: String) {
        if !l.hasPrefix("@B ") { try? log?.write(contentsOf: Data((l + "\n").utf8)) }
        let w = l.split(separator: " ", maxSplits: 2).map(String.init)
        if l.hasPrefix("DONE: ") { result = String(l.dropFirst(6)); succeeded = true }
        else if l.hasPrefix("FAILED: ") { result = String(l.dropFirst(8)); succeeded = false }
        else if w.count == 3, w[0] == "@S" || w[0] == "@D", let n = Int(w[1]), parts.indices.contains(n - 1) {
            parts[n - 1].state = w[0] == "@D" ? .finished : .working
            parts[n - 1].text = w[2]
        } else if w.count == 3, w[0] == "@C", w[1] == "at" {
            Self.converter = URL(fileURLWithPath: w[2])
        } else if w.count == 3, w[0] == "@B", let a = Double(w[1]), let b = Double(w[2]) {
            bytes = min(a, b); total = b
            let now = Date()
            samples.append((now, a)); samples.removeAll { now.timeIntervalSince($0.0) > 30 }
            if let first = samples.first, now.timeIntervalSince(first.0) >= 4 { speed = max(0, (a - first.1) / now.timeIntervalSince(first.0)) }
        }
    }

    private func ended() {
        running = false
        if let awake { ProcessInfo.processInfo.endActivity(awake) }; awake = nil
        try? log?.close(); log = nil
        if stopping { stopping = false; page = .components; check(); return }
        if !succeeded {
            if result.isEmpty { result = "The installation stopped unexpectedly." }
            if let k = parts.firstIndex(where: { $0.state == .working }) { parts[k].state = .failed }
        }
        page = .summary
        if !NSApp.isActive { NSApp.requestUserAttention(.criticalRequest) }
    }

    /// Asks first; true when the installation is being stopped.
    func stop(quit: Bool = false) -> Bool {
        let a = NSAlert()
        a.messageText = "Stop the installation?"
        a.informativeText = "Files that are completely downloaded are kept, so the next try is shorter."
        a.addButton(withTitle: "Continue"); a.addButton(withTitle: quit ? "Stop and Quit" : "Stop")
        guard a.runModal() == .alertSecondButtonReturn else { return false }
        if running { stopping = true; process?.terminate() }
        return true
    }

    var downloadText: String {
        let f = ByteCountFormatter(); f.countStyle = .file; f.allowedUnits = [.useMB, .useGB]
        var t = "\(f.string(fromByteCount: Int64(bytes))) of \(f.string(fromByteCount: Int64(total)))"
        guard speed > 1000, bytes < total else { return t }
        t += " · \(f.string(fromByteCount: Int64(speed)))/s"
        let s = (total - bytes) / speed
        return t + (s < 60 ? " · less than a minute left" : s < 5400 ? " · about \(Int((s / 60).rounded(.up))) min left" : " · about \(Int((s / 3600).rounded(.up))) hours left")
    }
}

// MARK: - Views

struct Sidebar: View {
    @EnvironmentObject var i: Installer
    var body: some View {
        VStack(alignment: .leading, spacing: 13) {
            ForEach(Page.allCases, id: \.self) { p in
                HStack(spacing: 8) {
                    Circle().fill(p == i.page ? Color.accentColor : p.rawValue < i.page.rawValue ? Color.secondary : Color.secondary.opacity(0.3)).frame(width: 8, height: 8)
                    Text(p.title).fontWeight(p == i.page ? .semibold : .regular).foregroundStyle(p.rawValue <= i.page.rawValue ? .primary : .secondary)
                }.accessibilityElement(children: .combine).accessibilityAddTraits(p == i.page ? .isSelected : [])
            }
            Spacer()
            Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 88, height: 88).frame(maxWidth: .infinity).accessibilityHidden(true)
            Text("Version \(Installer.version)").font(.caption).foregroundStyle(.secondary).frame(maxWidth: .infinity)
        }.padding(18).frame(width: 170)
    }
}

struct IntroductionView: View {
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("This installs everything needed to run apps made only for Apple silicon on this Intel Mac.")
            Text("Afterwards you drag such an app into **Apple Silicon App Converter**. It makes a copy that starts like any other app.")
            Text("Everything goes into your home folder. Only Apple’s Command Line Tools are installed for the whole Mac, by macOS itself.")
            Text("Not every app will work, and converted apps start more slowly than on an Apple silicon Mac.").foregroundStyle(.secondary)
            Spacer()
            Button("Licenses of the included software…") {
                if let u = Bundle.main.url(forResource: "licenses", withExtension: nil, subdirectory: "payload") { NSWorkspace.shared.open(u) }
            }.buttonStyle(.link)
        }.fixedSize(horizontal: false, vertical: false)
    }
}

struct ComponentsView: View {
    @EnvironmentObject var i: Installer
    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            if let b = i.blocked {
                Label(b, systemImage: "exclamationmark.triangle.fill").foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true)
                Button("Check Again") { i.check() }
            } else {
                Text("These parts will be installed:")
                ForEach(i.parts) { p in
                    HStack(alignment: .top, spacing: 10) {
                        Image(systemName: p.present ? "checkmark.circle.fill" : "arrow.down.circle").foregroundStyle(p.present ? Color.green : .accentColor).font(.title3)
                        VStack(alignment: .leading, spacing: 2) {
                            Text(p.title).fontWeight(.medium)
                            Text(p.about).font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                        }
                        Spacer()
                        Text(note(p)).font(.callout).foregroundStyle(.secondary).multilineTextAlignment(.trailing)
                    }.accessibilityElement(children: .combine)
                }
            }
            Spacer()
            if i.blocked == nil, i.checked { Text("Free disk space: \(i.freeSpace)").font(.callout).foregroundStyle(.secondary) }
        }
    }
    private func note(_ p: Part) -> String {
        if !i.checked { return "" }
        if p.present { return "Already installed" }
        if p.id == 2, !p.text.isEmpty { return p.text == Installer.version ? "Reinstall \(p.text)" : "Update \(p.text) to \(Installer.version)" }
        return p.size
    }
}

struct PartRow: View {
    @EnvironmentObject var i: Installer
    let p: Part
    var body: some View {
        HStack(alignment: .top, spacing: 10) {
            Group {
                switch p.state {
                case .waiting: Image(systemName: "circle").foregroundStyle(.tertiary)
                case .working: ProgressView().controlSize(.small)
                case .finished: Image(systemName: "checkmark.circle.fill").foregroundStyle(.green)
                case .failed: Image(systemName: "xmark.circle.fill").foregroundStyle(.red)
                }
            }.font(.title3).frame(width: 22, height: 20)
            VStack(alignment: .leading, spacing: 4) {
                Text(p.title).fontWeight(p.state == .working ? .semibold : .regular).foregroundStyle(p.state == .waiting ? .secondary : .primary)
                if !p.text.isEmpty { Text(p.text).font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true) }
                if p.id == 3, p.state == .working, i.total > 0 {
                    ProgressView(value: i.bytes, total: i.total).accessibilityLabel("Download progress")
                    Text(i.downloadText).font(.callout).monospacedDigit().foregroundStyle(.secondary)
                }
            }
            Spacer(minLength: 0)
        }
    }
}

struct InstallationView: View {
    @EnvironmentObject var i: Installer
    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            ForEach(i.parts) { PartRow(p: $0) }
            Spacer()
            Text(i.stopping ? "Stopping…" : "You can keep using your Mac. It stays awake until this is finished.").font(.callout).foregroundStyle(.secondary)
        }
    }
}

struct SummaryView: View {
    @EnvironmentObject var i: Installer
    var body: some View {
        VStack(spacing: 14) {
            Spacer()
            Image(systemName: i.succeeded ? "checkmark.circle.fill" : "xmark.circle.fill").font(.system(size: 60)).foregroundStyle(i.succeeded ? .green : .red).accessibilityHidden(true)
            Text(i.succeeded ? "The installation was successful." : "The installation did not finish.").font(.title2.weight(.semibold))
            Text(i.succeeded ? "Open Apple Silicon App Converter and drag an Apple silicon app into its window. Show in Finder shows where it is." : i.result)
                .foregroundStyle(.secondary).multilineTextAlignment(.center).fixedSize(horizontal: false, vertical: true).frame(maxWidth: 380)
            Button(i.succeeded ? "Show in Finder" : "Show Log in Finder") {
                NSWorkspace.shared.activateFileViewerSelecting([i.succeeded ? Installer.converter : Installer.logFile])
            }.buttonStyle(.link)
            Spacer()
        }.frame(maxWidth: .infinity)
    }
}

struct ContentView: View {
    @EnvironmentObject var i: Installer
    var body: some View {
        HStack(spacing: 0) {
            Sidebar().background(Color.primary.opacity(0.04))
            Divider()
            VStack(alignment: .leading, spacing: 14) {
                Text(heading).font(.title2.weight(.bold))
                Group {
                    switch i.page {
                    case .introduction: IntroductionView()
                    case .components: ComponentsView()
                    case .installation: InstallationView()
                    case .summary: SummaryView()
                    }
                }.frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
                Divider()
                HStack { Spacer(); buttons }
            }.padding(20)
        }.frame(width: 680, height: 460)
        .onChange(of: i.running) { _, r in NSApp.windows.forEach { $0.standardWindowButton(.closeButton)?.isEnabled = !r } }   // Stop… or Quit ask first
    }
    private var heading: String {
        switch i.page {
        case .introduction: return "Run Apple silicon apps on this Mac"
        case .components: return "What will be installed"
        case .installation: return "Installing"
        case .summary: return "Summary"
        }
    }
    @ViewBuilder private var buttons: some View {
        switch i.page {
        case .introduction:
            Button("Continue") { i.page = .components; i.check() }.keyboardShortcut(.defaultAction)
        case .components:
            Button("Go Back") { i.page = .introduction }
            Button("Install") { i.install() }.keyboardShortcut(.defaultAction).disabled(!i.checked || i.blocked != nil)
        case .installation:
            Button("Stop…") { _ = i.stop() }.disabled(i.stopping).keyboardShortcut(.cancelAction)
        case .summary:
            if i.succeeded {
                Button("Close") { NSApp.terminate(nil) }
                Button("Open Converter") {
                    NSWorkspace.shared.openApplication(at: Installer.converter, configuration: .init()) { _, _ in Task { @MainActor in NSApp.terminate(nil) } }
                }.keyboardShortcut(.defaultAction)
            } else {
                Button("Close") { NSApp.terminate(nil) }
                Button("Try Again") { i.page = .components; i.check() }.keyboardShortcut(.defaultAction)
            }
        }
    }
}

final class Delegate: NSObject, NSApplicationDelegate {
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        MainActor.assumeIsolated { !Installer.shared.running || Installer.shared.stop(quit: true) ? .terminateNow : .terminateCancel }
    }
}

@main
struct InstallerApp: App {
    @NSApplicationDelegateAdaptor(Delegate.self) var delegate
    var body: some Scene {
        Window("Install Apple Silicon Apps on Intel Mac", id: "main") { ContentView().environmentObject(Installer.shared) }
            .windowResizability(.contentSize)
            .commands { CommandGroup(replacing: .newItem) { }; CommandGroup(replacing: .help) { } }
    }
}
