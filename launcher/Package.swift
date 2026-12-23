// swift-tools-version:5.9
import PackageDescription

let package = Package(
    name: "DawnOfWarLauncher",
    platforms: [.macOS(.v14)],
    targets: [
        .executableTarget(name: "DawnOfWarLauncher"),
        .testTarget(name: "DawnOfWarLauncherTests", dependencies: ["DawnOfWarLauncher"]),
    ]
)
