import SwiftUI

struct RecordView: View {
    @EnvironmentObject private var store: LocalStore
    @State private var title = ""
    @State private var tag = ""

    var body: some View {
        NavigationStack {
            Form {
                Section("Capture") {
                    Text("Microphone capture uses the iOS audio session when the Xcode target is provisioned. This scaffold records metadata locally so the Record/Search flow can be reviewed offline.")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                    TextField("Title", text: $title)
                    TextField("Tag (text or emoji)", text: $tag)
                    Button("Save local sketch") {
                        store.addRecording(title: title.isEmpty ? "Untitled sketch" : title, tag: tag)
                        title = ""
                        tag = ""
                    }
                }
                Section("Recent on this device") {
                    ForEach(store.assets.prefix(20)) { asset in
                        VStack(alignment: .leading) {
                            Text(asset.title)
                            if !asset.tags.isEmpty {
                                Text(asset.tags.joined(separator: " · "))
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                            }
                        }
                    }
                }
            }
            .navigationTitle("Record")
        }
    }
}
