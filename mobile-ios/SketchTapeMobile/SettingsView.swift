import SwiftUI

struct SettingsView: View {
    @EnvironmentObject private var store: LocalStore

    var body: some View {
        NavigationStack {
            Form {
                Section("Text size") {
                    Slider(value: $store.textSizePercent, in: 75...200, step: 5)
                    Text("\(Int(store.textSizePercent))%")
                    Text("One control only. Stored on this device; not synced.")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }
                Section("Sync") {
                    Text(store.syncStatus)
                        .font(.footnote)
                }
            }
            .navigationTitle("Settings")
        }
    }
}
