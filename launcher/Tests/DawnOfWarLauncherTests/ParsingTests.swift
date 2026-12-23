import XCTest
@testable import DawnOfWarLauncher

final class ParsingTests: XCTestCase {
    private var root: URL!

    override func setUpWithError() throws {
        root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
    }
    override func tearDownWithError() throws { try FileManager.default.removeItem(at: root) }

    private func makeGame(_ path: String, _ title: Game = .dow) throws -> URL {
        let folder = root.appendingPathComponent(path)
        try FileManager.default.createDirectory(at: folder.appendingPathComponent(title.program).deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data().write(to: folder.appendingPathComponent(title.program))
        return folder
    }

    func testFindsTheGameInALibrary() throws {
        let game = try makeGame("SteamLibrary/steamapps/common/Tiberium")
        XCTAssertEqual(GameFolder.find(.dow, in: root)?.standardizedFileURL.path, game.standardizedFileURL.path)
        XCTAssertEqual(GameFolder.find(.dow, in: game)?.standardizedFileURL.path, game.standardizedFileURL.path)
    }

    func testFindsNothingInAnEmptyFolder() { XCTAssertNil(GameFolder.find(.dow, in: root)) }

    func testFindsEachGameInOneLibrary() throws {
        let first = try makeGame("Library/common/A"), second = try makeGame("Library/common/B", .crusade)
        XCTAssertEqual(GameFolder.find(.dow, in: root)?.standardizedFileURL.path, first.standardizedFileURL.path)
        XCTAssertEqual(GameFolder.find(.crusade, in: root)?.standardizedFileURL.path, second.standardizedFileURL.path)
    }

    func testDawnOfWarAndWinterAssaultShareAFolder() throws {
        let folder = try makeGame("Library/Gold"); _ = try makeGame("Library/Gold", .winter)
        for game in [Game.dow, .winter] { XCTAssertEqual(GameFolder.find(game, in: root)?.standardizedFileURL.path, folder.standardizedFileURL.path) }
    }

    func testListsForSeveralGamesStayApart() {
        let item = Requirement.parse("MISSING|data|Game data|Not found|")[0]
        let all = Game.allCases.map { item.belonging(to: $0) }
        XCTAssertEqual(Set(all.map(\.id)).count, 4)
        XCTAssertEqual(Set(all.map(\.fixID)), ["data"])
        XCTAssertEqual(all[2].name, "Game data (Dark Crusade)")
        XCTAssertEqual(Requirement.parse("OK|game|Dark Crusade|x|")[0].belonging(to: .crusade).name, "Dark Crusade")
    }

    func testAppIDs() {
        XCTAssertEqual(Game.allCases.map { $0.appID(from: "a.b") }, ["a.b", "a.b.winter", "a.b.crusade", "a.b.soulstorm"])
        XCTAssertEqual(Game.allCases.map { $0.appID(from: "a.b.dow") }, ["a.b.dow", "a.b.winter", "a.b.crusade", "a.b.soulstorm"])
        XCTAssertEqual(Game.soulstorm.appID(from: ""), "")
    }

    func testChoiceOfGamesIsKept() {
        XCTAssertEqual(Game.chosen(Game.stored([.soulstorm, .dow])), [.dow, .soulstorm])
        XCTAssertEqual(Game.chosen(""), [])
        XCTAssertEqual(Game.chosen(Game.stored(Game.allCases)), Game.allCases)
    }

    func testRequirements() {
        let found = Requirement.parse("OK|rust|Rust|1.98|\nnoise\nMISSING|xcode|Xcode|Not found|https://example.com\nMISSING|java|Java|Not found|auto\n")
        XCTAssertEqual(found.map(\.id), ["rust", "xcode", "java"])
        XCTAssertEqual(found.map(\.isInstalled), [true, false, false])
        XCTAssertNil(found[0].link)
        XCTAssertEqual(found[1].link?.host, "example.com")
        XCTAssertNil(found[2].link)
    }

    func testDevices() {
        XCTAssertEqual(Choice.parse("a1|My phone\n\nbad\n"), [Choice(id: "a1", name: "My phone")])
    }
}
