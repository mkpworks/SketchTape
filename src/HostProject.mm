#include "HostProject.h"
#include <juce_audio_processors/juce_audio_processors.h>
#import <AppKit/AppKit.h>
#include <libproc.h>
#include <sys/stat.h>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <vector>
namespace sketch {
namespace {
std::string utf8(NSString *value) {
    if (value.length == 0)
        return {};
    const char *text = value.UTF8String;
    return text ? std::string(text) : std::string();
}

NSString *logicPackageName(NSURL *url) {
    if (url == nil)
        return nil;
    for (NSString *part in url.path.pathComponents.reverseObjectEnumerator) {
        auto extension = part.pathExtension.lowercaseString;
        if ([extension isEqualToString:@"logicx"] || [extension isEqualToString:@"logic"])
            return part.stringByDeletingPathExtension;
    }
    return nil;
}

bool hostedByLogic() {
    if (juce::PluginHostType().isLogic())
        return true;
    const auto reported = juce::PluginHostType::hostIdReportedByWrapper;
    if (reported.containsIgnoreCase("Logic"))
        return true;
    // Logic loads Audio Units in AUHostingService, whose executable path is not Logic.
    // Another host reports its own name; an empty report still means this service may be Logic.
    if (!juce::PluginHostType::getHostPath().containsIgnoreCase("AUHostingService") ||
        (reported.isNotEmpty() && !reported.containsIgnoreCase("Logic")))
        return false;
    @autoreleasepool {
        return [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.logic10"].count > 0;
    }
}

pid_t logicProcess() {
    @autoreleasepool {
        NSArray<NSRunningApplication *> *apps =
            [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.logic10"];
        for (NSRunningApplication *app in apps)
            if (app.isActive)
                return app.processIdentifier;
        return apps.count > 0 ? apps[0].processIdentifier : 0;
    }
}

std::string nameFromLogicWindows(void *pluginView) {
    if (!juce::PluginHostType().isLogic())
        return {};
    @autoreleasepool {
        NSWindow *pluginWindow = nil;
        if (pluginView != nullptr)
            pluginWindow = [(__bridge NSView *)pluginView window];
        struct Candidate {
            std::string name;
            double score = -1;
        };
        Candidate fromFile, fromTitle;
        auto consider = [&](NSWindow *window, std::string name, Candidate &slot) {
            if (name.empty() || window == nil || window == pluginWindow || !window.isVisible)
                return;
            const auto frame = window.frame.size;
            if (frame.width < 240 || frame.height < 80)
                return;
            double score = frame.width * frame.height;
            if (window.isMainWindow)
                score += 1.0e12;
            if (window.isKeyWindow)
                score += 1.0e11;
            if (score > slot.score)
                slot = {std::move(name), score};
        };
        for (NSWindow *window in NSApp.windows) {
            if (window == pluginWindow || !window.isVisible)
                continue;
            if (auto *package = logicPackageName(window.representedURL))
                consider(window, utf8(package), fromFile);
            consider(window, projectNameFromLogicTitle(utf8(window.title)), fromTitle);
        }
        if (!fromFile.name.empty())
            return fromFile.name;
        return fromTitle.name;
    }
}

// nullopt when Logic's file list could not be read. An empty string means Logic is open
// without a saved project package.
std::optional<std::string> projectNameFromLogicFiles(pid_t pid) {
    if (pid <= 0)
        return std::nullopt;
    int needed = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, nullptr, 0);
    if (needed <= 0)
        return std::nullopt;
    std::vector<proc_fdinfo> fds(static_cast<size_t>(needed / sizeof(proc_fdinfo)) + 32);
    int bytes = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, fds.data(), static_cast<int>(fds.size() * sizeof(proc_fdinfo)));
    if (bytes <= 0)
        return std::nullopt;
    struct Hit {
        int count = 0;
        long long modified = 0;
    };
    std::unordered_map<std::string, Hit> hits;
    const int count = bytes / static_cast<int>(sizeof(proc_fdinfo));
    for (int index = 0; index < count; ++index) {
        if (fds[static_cast<size_t>(index)].proc_fdtype != PROX_FDTYPE_VNODE)
            continue;
        vnode_fdinfowithpath info{};
        if (proc_pidfdinfo(pid, fds[static_cast<size_t>(index)].proc_fd, PROC_PIDFDVNODEPATHINFO, &info,
                           sizeof(info)) <= 0)
            continue;
        const std::string path(info.pvip.vip_path);
        const auto name = projectNameFromLogicPackagePath(path);
        if (name.empty())
            continue;
        auto &hit = hits[name];
        ++hit.count;
        const auto marker = path.find(".logicx");
        if (marker == std::string::npos)
            continue;
        struct stat package{};
        if (stat(path.substr(0, marker + std::string(".logicx").size()).c_str(), &package) == 0 &&
            package.st_mtime > hit.modified)
            hit.modified = package.st_mtime;
    }
    std::string best;
    Hit chosen;
    for (const auto &[name, hit] : hits) {
        if (hit.count > chosen.count || (hit.count == chosen.count && hit.modified > chosen.modified)) {
            best = name;
            chosen = hit;
        }
    }
    return best;
}

struct ProjectCache {
    std::mutex mutex;
    bool known = false;
    bool scanning = false;
    std::string name;
    std::chrono::steady_clock::time_point stamp{};
};

std::shared_ptr<ProjectCache> projectCache() {
    static auto state = std::make_shared<ProjectCache>();
    return state;
}
} // namespace

HostProjectLookup logicProjectName(void *pluginView) {
    auto *messages = juce::MessageManager::getInstanceWithoutCreating();
    if (messages == nullptr || !messages->isThisTheMessageThread())
        return {};
    if (!hostedByLogic())
        return {};
    if (const auto windowName = nameFromLogicWindows(pluginView); !windowName.empty())
        return {true, windowName};
    const auto pid = logicProcess();
    if (pid <= 0)
        return {};
    auto state = projectCache();
    const auto now = std::chrono::steady_clock::now();
    std::unique_lock lock(state->mutex);
    if (!state->known) {
        lock.unlock();
        auto found = projectNameFromLogicFiles(pid);
        lock.lock();
        if (!found)
            return {};
        state->name = std::move(*found);
        state->known = true;
        state->stamp = now;
        return {true, state->name};
    }
    if (!state->scanning && now - state->stamp > std::chrono::seconds(1)) {
        state->scanning = true;
        std::thread([state, pid] {
            auto found = projectNameFromLogicFiles(pid);
            std::lock_guard guard(state->mutex);
            if (found) {
                state->name = std::move(*found);
                state->known = true;
                state->stamp = std::chrono::steady_clock::now();
            }
            state->scanning = false;
        }).detach();
    }
    return {true, state->name};
}
} // namespace sketch
