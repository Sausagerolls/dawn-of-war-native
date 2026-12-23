import AppKit
import SwiftUI

@MainActor
final class Model: ObservableObject {
    @AppStorage("games") private var storedGames = "dow"
    @AppStorage("folders") private var storedFolders = ""   // one "game=path" on each line
    @AppStorage("workFolder") var workFolder = NSHomeDirectory() + "/Dawn of War Launcher"
    @AppStorage("team") var team = ""
    @AppStorage("appID") var appID = ""
    @AppStorage("windowed") var windowed = false
    @AppStorage("copyFiles") var copyFiles = true
    @AppStorage("syncSaves") var syncSaves = true
    @AppStorage("films") var films = true
    @AppStorage("renewal") var renewal = true
    @AppStorage("skipIntro") var skipIntro = false
    @AppStorage("target") var target = Target.ios

    @Published var device = ""
    @Published var files: [Requirement] = []
    @Published var isScanning = false
    @Published var requirements: [Requirement] = []
    @Published var devices: [Choice] = []
    @Published var teams: [Choice] = []
    @Published var isChecking = false
    @Published var activity: String?
    @Published var log = ""
    @Published var result: Result?

    struct Result: Equatable { let ok: Bool; let text: String }
    typealias Step = (name: String, arguments: [String], game: Game)

    private var process: Process?
    private var cancelled = false
    private var unshown = "", showing = false      // output that is not in the log yet
    private var checkNumber = 0, scanNumber = 0

    static let applications = "/Applications"
    var missing: [Requirement] { requirements.filter { !$0.isInstalled } }
    var installable: [Requirement] { (requirements + files).filter { !$0.isInstalled && $0.fix == "auto" } }
    var isBusy: Bool { activity != nil }

    /// The games to install.
    var games: [Game] { get { Game.chosen(storedGames) } set { storedGames = Game.stored(newValue) } }
    func choice(_ game: Game) -> Binding<Bool> {
        Binding { self.games.contains(game) } set: { on in
            self.games = on ? self.games + [game] : self.games.filter { $0 != game }
            self.files = []; self.result = nil; self.scan(); self.check()
        }
    }

    func folder(_ game: Game) -> String {
        storedFolders.split(separator: "\n").first { $0.hasPrefix(game.rawValue + "=") }.map { String($0.dropFirst(game.rawValue.count + 1)) } ?? ""
    }
    private func setFolder(_ game: Game, _ path: String) {
        storedFolders = (storedFolders.split(separator: "\n").map(String.init).filter { !$0.hasPrefix(game.rawValue + "=") } + ["\(game.rawValue)=\(path)"]).joined(separator: "\n")
    }

    private func environment(_ game: Game) -> [String: String] {
        var env = ProcessInfo.processInfo.environment
        env["DOW_TITLE"] = game.rawValue
        env["DOW_GAME"] = folder(game)
        env["DOW_WORK"] = workFolder
        env["DOW_TEAM_ID"] = team
        env["DOW_BUNDLE_ID"] = game.appID(from: appID)
        if syncSaves && !appID.isEmpty { env["DOW_ICLOUD_CONTAINER"] = "iCloud." + appID }
        env["DOW_FILMS"] = films ? "1" : "0"
        env["DOW_RENEWAL"] = renewal && target == .ios && Self.hasRenewal ? "1" : "0"
        env["DOW_SKIP_INTRO"] = skipIntro ? "1" : "0"
        if target == .ios { env["DOW_DEVICE"] = device }
        return env
    }

    /// Renewal is a separate tool: github.com/Sausagerolls/renewal
    static var hasRenewal: Bool { FileManager.default.isExecutableFile(atPath: NSHomeDirectory() + "/Library/Application Support/Renewal/renewal.py") }

    // MARK: Checks

    func start() {
        for game in Game.allCases where folder(game).isEmpty { if let found = GameFolder.usual(game) { setFolder(game, found.path) } }
        scan()
        check()
    }

    func choose(_ folder: URL) {
        isScanning = true
        Task {
            // The first read of an external drive waits here until the player answers macOS's question.
            // One choice, such as a Steam library, may hold all four games. A game that is not there keeps its earlier folder.
            let found = await Task.detached { Game.allCases.map { ($0, GameFolder.find($0, in: folder)) } }.value
            for (game, place) in found { if let place { setFolder(game, place.path) } }
            if !found.contains(where: { $0.1 != nil && games.contains($0.0) }) {
                result = Result(ok: false, text: "\(games.map(\.name).joined(separator: " and ")) was not found in \(folder.lastPathComponent).")
            } else { result = nil }
            scan()
        }
    }

    func scan() {
        scanNumber += 1
        let number = scanNumber, wanted = games.filter { !folder($0).isEmpty }.map { ($0, environment($0)) }
        isScanning = true
        Task {
            var all: [Requirement] = []
            for (game, env) in wanted {
                let found = Requirement.parse(await Self.capture(["files"], env))
                all += found.map { wanted.count > 1 ? $0.belonging(to: game) : $0 }
            }
            guard number == scanNumber else { return }
            files = all
            isScanning = false
        }
    }

    /// Checks tools and devices for the chosen target. A later check replaces an earlier one.
    func check() {
        checkNumber += 1
        let number = checkNumber, target = target, env = environment(games.first ?? .dow)
        isChecking = true
        Task {
            async let tools = Self.capture(["doctor", target.rawValue], env)
            async let found = target == .mac ? "" : Self.capture(["devices", target.rawValue], env)
            async let signers = target == .ios ? Self.capture(["teams"], env) : ""
            let (toolText, deviceText, teamText) = await (tools, found, signers)
            guard number == checkNumber else { return }
            requirements = Requirement.parse(toolText)
            devices = Choice.parse(deviceText)
            if !devices.contains(where: { $0.id == device }) { device = devices.first?.id ?? "" }
            isChecking = false
            if target == .ios {
                teams = Choice.parse(teamText)
                if team.isEmpty, teams.count == 1 { team = teams[0].id; teamChanged() }
            }
        }
    }

    /// App IDs must be unique across Apple, so the suggested one contains the team ID.
    func teamChanged() {
        if appID.isEmpty && !team.isEmpty { appID = "dow.\(team.lowercased()).dawnofwar" }
        check()
    }

    // MARK: Actions

    /// What stops a build and an install.
    var blocker: String? {
        if let buildBlocker { return buildBlocker }
        if target != .mac && device.isEmpty {
            return "Connect and unlock your device, then press Refresh."
        }
        return nil
    }

    /// What stops a build. Saving an .ipa needs no device.
    var buildBlocker: String? {
        if games.isEmpty { return "Choose at least one game." }
        if let game = games.first(where: { folder($0).isEmpty }) { return "Choose your \(game.name) folder." }
        if files.isEmpty { return "Looking at your game files. If macOS asks for access, choose Allow." }
        if let bad = files.first(where: { !$0.isInstalled }) {
            if bad.fix == "auto" { return "\(bad.name) is missing. Press Install Missing Tools." }
            return bad.detail.hasPrefix("Not found") ? "\(bad.name) is not in that folder." : "\(bad.name): \(bad.detail)."
        }
        if requirements.isEmpty { return "Checking tools…" }
        if missing.contains(where: { $0.id == "team" }) { return "Choose your Apple team and an app ID." }
        if !missing.isEmpty { return "Install the missing tools first." }
        return nil
    }

    func installMissing() {
        run(installable.map { ("Installing \($0.name)", ["fix", $0.fixID], $0.game ?? games.first ?? .dow) }, done: "Tools installed.")
    }

    func buildAndInstall() {
        let place = target == .mac ? Self.applications : device
        var steps: [Step] = []
        for game in games {
            steps += [("Building \(game.name)", ["build", target.rawValue], game), ("Installing \(game.name)", ["install", target.rawValue, place], game)]
            if target != .mac && copyFiles { steps.append(copyStep(game)) }
        }
        run(steps, done: target == .mac
            ? "Installed in Applications, with your game files inside."
            : copyFiles ? "Installed. You can play on your device now." : "Installed. Copy your game files before you play.")
    }

    func saveIPA() {
        guard let folder = Self.folderForIPAs(games.map { "\($0.name).ipa" }) else { return }
        run(games.flatMap { [("Building \($0.name)", ["build", "ios"], $0), ("Saving \($0.name).ipa", ["export", "ios", folder.path], $0)] }, done: "Saved in \(folder.lastPathComponent). It installs on the devices registered with your Apple team, and your game files are not inside: copy them to the device as well.")
    }

    /// Asks where to save, and before replacing files.
    private static func folderForIPAs(_ names: [String]) -> URL? {
        let panel = NSOpenPanel()
        panel.canChooseFiles = false
        panel.canChooseDirectories = true
        panel.canCreateDirectories = true
        panel.message = "Where should \(names.joined(separator: " and ")) go?"
        panel.prompt = "Save Here"
        guard panel.runModal() == .OK, let folder = panel.url else { return nil }
        let there = names.filter { FileManager.default.fileExists(atPath: folder.appendingPathComponent($0).path) }
        if there.isEmpty { return folder }
        let alert = NSAlert()
        alert.messageText = "Replace \(there.joined(separator: " and "))?"
        alert.informativeText = "\u{201C}\(folder.lastPathComponent)\u{201D} already has \(there.count == 1 ? "a file with that name" : "files with those names")."
        alert.addButton(withTitle: "Replace")
        alert.addButton(withTitle: "Cancel")
        return alert.runModal() == .alertFirstButtonReturn ? folder : nil
    }

    func copyOnly() { run(games.map(copyStep), done: "Game files copied.") }
    func showDeviceLog() { run(games.map { ("Reading the log of \($0.name)", ["log", target.rawValue, device], $0) }, done: "Press Show Log to read it.") }
    private func copyStep(_ game: Game) -> Step { ("Copying your \(game.name) files", ["copy", target.rawValue, device], game) }

    func installedApp(_ game: Game) -> URL? {
        let url = URL(fileURLWithPath: Self.applications + "/\(game.name).app")
        return Bundle(url: url)?.bundleIdentifier == game.bundle ? url : nil
    }

    func play(_ game: Game) {
        guard let app = installedApp(game) else { return }
        let options = NSWorkspace.OpenConfiguration()
        if windowed { options.arguments = ["-window"] }
        NSWorkspace.shared.openApplication(at: app, configuration: options) { _, error in
            guard let error else { return }
            Task { @MainActor in self.result = Result(ok: false, text: error.localizedDescription) }
        }
    }

    func cancel() {
        cancelled = true
        if let process, process.isRunning { kill(-process.processIdentifier, SIGTERM) }
    }

    private func run(_ steps: [Step], done: String) {
        guard !isBusy, let first = steps.first else { return }
        activity = first.name
        log = ""
        unshown = ""
        result = nil
        cancelled = false
        let environments = Dictionary(uniqueKeysWithValues: Game.allCases.map { ($0, environment($0)) })
        Task {
            var failed: String?
            for step in steps where failed == nil && !cancelled {
                activity = step.name
                append("\n— \(step.name) —\n")
                if await stream(step.arguments, environments[step.game]!) != 0 { failed = step.name }
            }
            showLog()
            let lines = log.split(separator: "\n")
            if cancelled {
                result = Result(ok: false, text: "Stopped. What is finished stays; you can go on later.")
            } else if let failed {
                let reason = lines.last { $0.hasPrefix("ERROR:") }.map { " " + $0.dropFirst(7) } ?? " Press Show Log for details."
                result = Result(ok: false, text: "\(failed) failed.\(reason)")
            } else {
                result = Result(ok: true, text: ([done] + lines.filter { $0.hasPrefix("NOTE:") }.map { String($0.dropFirst(6)) }).joined(separator: "\n"))
            }
            activity = nil
            scan()
            check()
        }
    }

    private func append(_ text: String) {
        unshown += text
        guard !showing else { return }
        showing = true
        Task {
            try? await Task.sleep(nanoseconds: 200_000_000)
            showLog()
        }
    }

    /// Each change of the log draws the window again, and a build can print thousands of lines a second.
    private func showLog() {
        showing = false
        guard !unshown.isEmpty else { return }
        let all = log + unshown
        unshown = ""
        log = all.utf8.count > 400_000 ? String(all.suffix(300_000)) : all
    }

    private func stream(_ arguments: [String], _ env: [String: String]) async -> Int32 {
        let process = Self.make(arguments, env)
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        do { try process.run() } catch { append("ERROR: \(error.localizedDescription)\n"); return 1 }
        self.process = process
        do {
            for try await line in pipe.fileHandleForReading.bytes.lines { append(line + "\n") }
        } catch { append("ERROR: \(error.localizedDescription)\n") }
        return await Task.detached { process.waitUntilExit(); return process.terminationStatus }.value
    }

    /// Runs dow.sh in its own process group, so Stop also ends the compilers it started.
    private nonisolated static func make(_ arguments: [String], _ env: [String: String]) -> Process {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/usr/bin/perl")
        process.arguments = ["-e", "setpgrp(0, 0); exec @ARGV or die", "/bin/bash", script] + arguments
        process.environment = env
        process.standardInput = FileHandle.nullDevice
        return process
    }

    /// The project's source is inside the app.
    private nonisolated static var script: String {
        Bundle.main.resourceURL!.appendingPathComponent("source/scripts/dow.sh").path
    }

    private nonisolated static func capture(_ arguments: [String], _ env: [String: String]) async -> String {
        await Task.detached {
            let process = make(arguments, env)
            let pipe = Pipe()
            process.standardOutput = pipe
            process.standardError = FileHandle.nullDevice
            guard (try? process.run()) != nil else { return "" }
            let data = pipe.fileHandleForReading.readDataToEndOfFile()
            process.waitUntilExit()
            return String(decoding: data, as: UTF8.self)
        }.value
    }
}
