import SwiftUI

struct SearchView: View {
    @EnvironmentObject private var store: LocalStore
    @State private var query = ""

    var body: some View {
        NavigationStack {
            List {
                Section {
                    TextField("Search words or emoji tags", text: $query)
                        .textInputAutocapitalization(.never)
                }
                Section("Results") {
                    ForEach(store.search(query)) { asset in
                        VStack(alignment: .leading, spacing: 4) {
                            Text(asset.title)
                            if asset.tags.contains(where: { query.contains($0) || $0 == query }) {
                                Text("Matched tag")
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                            }
                            Text(asset.tags.joined(separator: " "))
                                .font(.caption)
                        }
                    }
                }
            }
            .navigationTitle("Search")
        }
    }
}
