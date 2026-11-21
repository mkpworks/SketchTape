import SwiftUI

@main
struct SketchTapeMobileApp: App {
    @StateObject private var store = LocalStore()

    var body: some Scene {
        WindowGroup {
            TabView {
                RecordView()
                    .tabItem { Label("Record", systemImage: "mic.circle") }
                SearchView()
                    .tabItem { Label("Search", systemImage: "magnifyingglass") }
                SettingsView()
                    .tabItem { Label("Settings", systemImage: "gearshape") }
            }
            .environmentObject(store)
            .environment(\.sizeCategory, store.textSizeCategory)
        }
    }
}
