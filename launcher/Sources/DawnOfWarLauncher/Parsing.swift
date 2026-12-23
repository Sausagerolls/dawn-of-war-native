import Foundation

enum Target: String, CaseIterable, Identifiable {
    case ios, mac
    var id: String { rawValue }
    var label: String { self == .ios ? "iPhone or iPad" : "This Mac" }
}

/// The raw values are the names that dow.sh knows.
enum Game: String, CaseIterable, Identifiable {
    case dow, winter, crusade, soulstorm
    var id: String { rawValue }
    /// The name of the installed app
    var name: String {
        switch self {
        case .dow: "Dawn of War"
        case .winter: "Winter Assault"
        case .crusade: "Dark Crusade"
        case .soulstorm: "Soulstorm"
        }
    }
    var program: String {
        switch self {
        case .dow: "W40k.exe"
        case .winter: "W40kWA.exe"
        case .crusade: "darkcrusade.exe"
        case .soulstorm: "Soulstorm.exe"
        }
    }
    var steamFolder: String {
        switch self {
        case .dow, .winter: "Dawn of War Gold"
        case .crusade: "Dawn of War Dark Crusade"
        case .soulstorm: "Dawn of War Soulstorm"
        }
    }
    private var suffix: String { self == .dow ? "" : "." + rawValue }
    var bundle: String { "io.github.sausagerolls.dawnofwar" + suffix }
    /// Each game is an app of its own, so it needs its own app ID: "a.b" gives "a.b.winter", and so does "a.b.dow".
    func appID(from base: String) -> String {
        if base.isEmpty || self == .dow { return base }
        return (base.hasSuffix(".dow") ? String(base.dropLast(4)) : base) + suffix
    }

    /// The player's choice is stored as text, such as "dow,winter".
    static func chosen(_ stored: String) -> [Game] { let names = stored.split(separator: ","); return allCases.filter { names.contains(Substring($0.rawValue)) } }
    static func stored(_ games: [Game]) -> String { allCases.filter(games.contains).map(\.rawValue).joined(separator: ",") }
}

/// One line of `dow.sh doctor` or `dow.sh files`.
struct Requirement: Identifiable, Equatable {
    let id: String
    let name: String
    let detail: String
    let isInstalled: Bool
    /// "auto", "settings", a web address, or nothing
    let fix: String
    /// Set when the list covers several games
    var game: Game? = nil
    var fixID: String { game == nil ? id : String(id.dropFirst(game!.rawValue.count + 1)) }

    func belonging(to game: Game) -> Requirement {
        Requirement(id: game.rawValue + "." + id, name: Game.allCases.contains { $0.name == name } ? name : "\(name) (\(game.name))", detail: detail, isInstalled: isInstalled, fix: fix, game: game)
    }

    var link: URL? { isInstalled ? nil : URL(string: fix).flatMap { $0.scheme == "https" ? $0 : nil } }

    static func parse(_ output: String) -> [Requirement] {
        output.split(separator: "\n").compactMap { line in
            let f = line.split(separator: "|", omittingEmptySubsequences: false).map(String.init)
            guard f.count == 5, f[0] == "OK" || f[0] == "MISSING" else { return nil }
            return Requirement(id: f[1], name: f[2], detail: f[3], isInstalled: f[0] == "OK", fix: f[4])
        }
    }
}

/// An `id|name` line of `dow.sh devices` or `dow.sh teams`.
struct Choice: Identifiable, Hashable {
    let id: String
    let name: String

    static func parse(_ output: String) -> [Choice] {
        output.split(separator: "\n").compactMap { line in
            let f = line.split(separator: "|", maxSplits: 1).map(String.init)
            return f.count == 2 ? Choice(id: f[0], name: f[1]) : nil
        }
    }
}

enum GameFolder {
    /// The folder of a game: the chosen one, or one up to four levels below it, such as a Steam library or a whole drive.
    static func find(_ game: Game, in root: URL) -> URL? {
        let manager = FileManager.default
        var level = [root]
        for _ in 0...4 {
            for folder in level where manager.fileExists(atPath: folder.appendingPathComponent(game.program).path) { return folder }
            level = level.flatMap { folder in
                ((try? manager.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles, .skipsPackageDescendants])) ?? [])
                    .filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true }
            }.sorted { $0.path < $1.path }
        }
        return nil
    }

    /// Where Steam puts a game on a Mac: in a CrossOver bottle, or in a library on another drive.
    static func usual(_ game: Game) -> URL? {
        let manager = FileManager.default
        let name = "steamapps/common/" + game.steamFolder
        func inside(_ path: String) -> [String] { ((try? manager.contentsOfDirectory(atPath: path)) ?? []).map { path + "/" + $0 } }
        let bottles = inside(NSHomeDirectory() + "/Library/Application Support/CrossOver/Bottles").map { $0 + "/drive_c/Program Files (x86)/Steam" }
        let drives = (inside("/Volumes") + [NSHomeDirectory()]).flatMap { [$0 + "/SteamLibrary", $0 + "/Steam"] }
        return (bottles + drives).map { URL(fileURLWithPath: $0 + "/" + name) }.first { manager.fileExists(atPath: $0.appendingPathComponent(game.program).path) }
    }
}
