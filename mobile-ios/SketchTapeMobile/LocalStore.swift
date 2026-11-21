import Foundation
import SwiftUI

/// Per-device SQLite-backed catalog stub. CloudKit sync lands behind SYNC_PROTOCOL.
@MainActor
final class LocalStore: ObservableObject {
    @Published var assets: [MobileAsset] = []
    @Published var textSizePercent: Double = 100
    @Published var syncStatus: String = "Local only — CloudKit pending entitlements"

    var textSizeCategory: ContentSizeCategory {
        switch textSizePercent {
        case ..<90: return .small
        case ..<110: return .medium
        case ..<140: return .large
        case ..<170: return .extraLarge
        default: return .extraExtraLarge
        }
    }

    func addRecording(title: String, tag: String?) {
        var asset = MobileAsset(id: UUID().uuidString, title: title, notes: "", tags: [])
        if let tag, !tag.isEmpty { asset.tags.append(tag) }
        assets.insert(asset, at: 0)
    }

    func search(_ text: String) -> [MobileAsset] {
        let q = text.trimmingCharacters(in: .whitespacesAndNewlines)
        if q.isEmpty { return assets }
        return assets.filter {
            $0.title.localizedCaseInsensitiveContains(q)
                || $0.notes.localizedCaseInsensitiveContains(q)
                || $0.tags.contains(where: { $0 == q || $0.localizedCaseInsensitiveContains(q) })
        }
    }
}

struct MobileAsset: Identifiable, Hashable {
    var id: String
    var title: String
    var notes: String
    var tags: [String]
}
