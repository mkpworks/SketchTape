#pragma once
#include <initializer_list>
#include <string>
#include <string_view>
namespace sketch {
struct HostProjectLookup {
    // True when SketchTape is hosted by Logic and a project lookup finished.
    bool available = false;
    std::string name;
};

inline bool equalsAny(std::string_view text, std::initializer_list<std::string_view> names) {
    for (auto name : names)
        if (text == name)
            return true;
    return false;
}

inline std::string_view trimTitle(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        text.remove_suffix(1);
    return text;
}

inline bool isLogicEditorView(std::string_view title) {
    return equalsAny(title, {"Tracks", "Live Loops", "Mixer", "Piano Roll", "Score", "Step Sequencer",
                             "Smart Controls", "Audio Track Editor", "Event List", "Marker List", "Tempo List",
                             "Signature List", "Project Notes", "Loop Browser", "File Browser", "All Files",
                             "Project Audio", "Untagged Loops", "Beat Mapping", "Staff Styles", "Score Sets",
                             "Movie", "Environment", "Editors", "Global Tracks", "Tracks Area"});
}

inline bool isLogicPanel(std::string_view title) {
    return equalsAny(title, {"Preferences", "Settings", "Key Commands", "Plug-in Manager", "Plugin Manager",
                             "Control Surfaces", "Musical Typing", "Step Input Keyboard", "Tempo Operations",
                             "Transform", "Project Settings", "New Tracks", "Audio Units", "Start", "Open", "Save",
                             "Import", "Export", "Colors", "Colour", "Apple Loops", "Library"});
}

// Logic's project window is titled with the project, or "Project - Tracks" and the other editor views.
// Plug-in and panel titles return empty so they are not used as the project name.
inline std::string projectNameFromLogicTitle(std::string_view title) {
    title = trimTitle(title);
    if (!title.empty() && title.back() == '*')
        title = trimTitle(title.substr(0, title.size() - 1));
    if (title.empty())
        return {};
    const std::string separators[] = {" - ", std::string(" \xE2\x80\x93 "), std::string(" \xE2\x80\x94 ")};
    size_t split = std::string_view::npos;
    size_t splitLength = 0;
    for (const auto &separator : separators) {
        const auto found = title.rfind(separator);
        if (found != std::string_view::npos && found > 0 && (split == std::string_view::npos || found >= split)) {
            split = found;
            splitLength = separator.size();
        }
    }
    if (split != std::string_view::npos) {
        const auto suffix = trimTitle(title.substr(split + splitLength));
        const auto prefix = trimTitle(title.substr(0, split));
        if (!prefix.empty() && isLogicEditorView(suffix))
            return std::string(prefix);
    }
    if (title.find("SketchTape") != std::string_view::npos || isLogicEditorView(title) || isLogicPanel(title))
        return {};
    return std::string(title);
}

// The open project package is ".../Song Name.logicx" or a file inside it.
// Factory templates that ship inside Logic are ignored.
inline std::string projectNameFromLogicPackagePath(std::string_view path) {
    constexpr std::string_view extension = ".logicx";
    if (path.find("Logic Pro.app") != std::string_view::npos || path.find("Library.bundle") != std::string_view::npos)
        return {};
    auto marker = path.find(extension);
    while (marker != std::string_view::npos) {
        const auto after = marker + extension.size();
        if (after == path.size() || path[after] == '/')
            break;
        marker = path.find(extension, marker + extension.size());
    }
    if (marker == std::string_view::npos || marker == 0)
        return {};
    const auto package = path.substr(0, marker);
    const auto slash = package.find_last_of('/');
    const auto name = slash == std::string_view::npos ? package : package.substr(slash + 1);
    if (name.empty() || name == "." || name == "..")
        return {};
    return std::string(name);
}

// pluginView is the plug-in NSView to ignore, or null. Empty unless called on Logic's message thread.
HostProjectLookup logicProjectName(void *pluginView);
} // namespace sketch
