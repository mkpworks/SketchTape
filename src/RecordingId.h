#pragma once
#include <cctype>
#include <string>

namespace sketch {

// Recording identities are the UUIDs written by NSUUID (8-4-4-4-12 hex).
// Matching is exact after trimming and case-folding. Title search never uses this path.
inline std::string trimRecordingQuery(std::string text) {
    auto space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!text.empty() && space(static_cast<unsigned char>(text.front())))
        text.erase(text.begin());
    while (!text.empty() && space(static_cast<unsigned char>(text.back())))
        text.pop_back();
    return text;
}

inline bool isRecordingId(const std::string &text) {
    if (text.size() != 36)
        return false;
    const int groups[] = {8, 4, 4, 4, 12};
    size_t index = 0;
    for (int group = 0; group < 5; ++group) {
        if (group > 0) {
            if (index >= text.size() || text[index++] != '-')
                return false;
        }
        for (int n = 0; n < groups[group]; ++n) {
            if (index >= text.size() || std::isxdigit(static_cast<unsigned char>(text[index])) == 0)
                return false;
            ++index;
        }
    }
    return index == text.size();
}

// Empty unless the whole trimmed query is one recording ID.
inline std::string recordingIdFromQuery(const std::string &raw) {
    auto text = trimRecordingQuery(raw);
    if (!isRecordingId(text))
        return {};
    for (char &c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

} // namespace sketch
