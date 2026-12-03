#include "MarkerEdits.h"
#import <Foundation/Foundation.h>
#include <algorithm>
#include <fcntl.h>
#include <stdexcept>
#include <sys/file.h>
#include <unistd.h>

namespace sketch {
std::vector<Marker> legacyMarkers(const Path &, size_t, size_t);
namespace {
NSString *str(const std::string &s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
std::string utf(NSString *s) { return s.UTF8String ?: ""; }
NSString *key(size_t id) { return str(std::to_string(id)); }
NSString *stamp() {
    return [NSISO8601DateFormatter stringFromDate:NSDate.date timeZone:[NSTimeZone timeZoneForSecondsFromGMT:0]
                                   formatOptions:NSISO8601DateFormatWithInternetDateTime];
}
void check(bool ok, const char *error) { if (!ok) throw std::runtime_error(error); }
constexpr size_t newMarkerBase = size_t(1) << 52;
Path filename(const Path &path) { return path / "edits-v1.json"; }
struct Lock {
    int fd;
    explicit Lock(const Path &path) : fd(open((path / ".edits.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600)) {
        if (fd < 0 || flock(fd, LOCK_EX) != 0) {
            if (fd >= 0) close(fd);
            throw std::runtime_error("Marker history could not be locked");
        }
    }
    ~Lock() { close(fd); }
};
NSMutableDictionary *read(const Path &path) {
    auto url = [NSURL fileURLWithPath:str(filename(path).string())];
    NSError *error = nil;
    NSData *data = [NSData dataWithContentsOfURL:url options:0 error:&error];
    if (!data && [error.domain isEqualToString:NSCocoaErrorDomain] && error.code == NSFileReadNoSuchFileError)
        return [@{@"version": @1, @"next": @(newMarkerBase), @"items": [NSMutableDictionary dictionary],
                   @"ideas": [NSMutableDictionary dictionary], @"undo": [NSMutableArray array],
                   @"redo": [NSMutableArray array]} mutableCopy];
    check(data != nil, "Marker history could not be read");
    id doc = [NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingMutableContainers error:nil];
    check([doc isKindOfClass:NSMutableDictionary.class] && [doc[@"version"] isEqual:@1] &&
          [doc[@"items"] isKindOfClass:NSMutableDictionary.class] &&
          [doc[@"ideas"] isKindOfClass:NSMutableDictionary.class] &&
          [doc[@"undo"] isKindOfClass:NSMutableArray.class] &&
          [doc[@"redo"] isKindOfClass:NSMutableArray.class], "Unsupported or damaged marker history");
    return doc;
}
void save(const Path &path, NSDictionary *doc) {
    NSData *data = [NSJSONSerialization dataWithJSONObject:doc options:0 error:nil];
    check(data && [data writeToFile:str(filename(path).string()) atomically:YES], "Marker history could not be saved");
}
Marker decode(NSString *k, NSDictionary *m) {
    Marker marker{size_t(k.longLongValue), [m[@"frame"] longLongValue], utf(m[@"name"]), utf(m[@"uuid"]),
                  utf(m[@"notes"]), utf(m[@"colour"])};
    marker.kind = utf(m[@"kind"]);
    return marker;
}
NSDictionary *legacyObject(const Path &path, size_t id) {
    for (const auto &m : legacyMarkers(path, 0, SIZE_MAX))
        if (m.id == id)
            return @{@"frame": @(m.frame), @"origin": @(m.frame), @"name": str(m.name), @"uuid": key(m.id),
                     @"action": @"legacy", @"state": @0};
    return nil;
}
void edit(NSMutableDictionary *doc, NSString *collection, NSString *k, id after) {
    NSMutableDictionary *items = doc[collection];
    id before = items[k] ?: NSNull.null;
    // A null history value means no override; tombstones are dictionaries.
    if (after == NSNull.null) [items removeObjectForKey:k]; else items[k] = after;
    NSMutableArray *undo = doc[@"undo"];
    [undo addObject:@{@"collection": collection, @"id": k, @"before": before, @"after": after,
                      @"event": str(uuid()), @"at": stamp()}];
    [doc[@"redo"] removeAllObjects];
    if (undo.count > 512) [undo removeObjectAtIndex:0];
}
template<class Change> void changeMarker(const Path &path, size_t id, Change change) {
    @autoreleasepool {
        Lock lock(path);
        auto doc = read(path);
        auto k = key(id);
        NSDictionary *before = doc[@"items"][k] ?: legacyObject(path, id);
        check(before && ![before[@"deleted"] boolValue], "Marker no longer exists");
        NSMutableDictionary *after = [before mutableCopy];
        change(after);
        after[@"updated"] = stamp();
        edit(doc, @"items", k, after);
        save(path, doc);
    }
}
NSString *nameValue(const std::string &name, size_t id) {
    auto value = [str(name) stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    check(value.length <= 128, "Marker name must be 128 characters or fewer");
    return value.length ? value : key(id);
}
} // namespace

std::vector<Marker> namedMarkers(const Path &path, size_t skip, size_t count) {
    @autoreleasepool {
        if (!count) return {};
        auto doc = read(path);
        NSDictionary *items = doc[@"items"];
        std::vector<Marker> result;
        for (NSString *k in items) {
            NSDictionary *m = items[k];
            // Older tapes may contain scheduled entries. Only resolved entries are playable.
            if (k.longLongValue >= newMarkerBase && ![m[@"deleted"] boolValue] && [m[@"state"] intValue] == 0) {
                auto marker = decode(k, m);
                if (!isStartMarker(marker))
                    result.push_back(std::move(marker));
            }
        }
        std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) { return a.id > b.id; });
        if (result.size() <= skip || count > result.size() - skip) {
            for (auto m : legacyMarkers(path, 0, SIZE_MAX)) {
                if (NSDictionary *item = items[key(m.id)]) {
                    if ([item[@"deleted"] boolValue]) continue;
                    m = decode(key(m.id), item);
                }
                if (isStartMarker(m))
                    continue;
                if (m.uuid.empty()) m.uuid = std::to_string(m.id);
                result.push_back(std::move(m));
                if (result.size() > skip && result.size() - skip >= count) break;
            }
        }
        auto first = std::min(skip, result.size());
        auto n = std::min(count, result.size() - first);
        return {result.begin() + first, result.begin() + first + n};
    }
}

std::optional<Frame> createMarker(const Path &path, Frame position, Frame available, const std::string &name,
                                  const std::string &kind) {
    (void)kind; // Start-recording markers are retired. New markers are always ordinary marks.
    if (available <= 0) return {};
    @autoreleasepool {
        Lock lock(path);
        auto doc = read(path);
        const auto frame = std::clamp<Frame>(position, 0, available);
        for (const auto &marker : namedMarkers(path, 0, SIZE_MAX))
            if (marker.frame == frame) return {};
        const size_t id = [doc[@"next"] unsignedLongLongValue] + 1;
        check(id > newMarkerBase && id < newMarkerBase * 2, "Marker ID limit reached");
        doc[@"next"] = @(id);
        const auto tape = inspect(path);
        NSString *markerName = name.empty() ? key(id - newMarkerBase) : nameValue(name, id - newMarkerBase);
        edit(doc, @"items", key(id),
             @{@"uuid": str(uuid()), @"session": str(tape.id), @"name": markerName,
               @"kind": @"", @"colour": @"",
               @"frame": @(frame), @"created": stamp(), @"state": @0,
               @"action": @"mark_now"});
        save(path, doc);
        return frame;
    }
}
bool stepMarkerHistory(const Path &path, bool redo) {
    @autoreleasepool {
        Lock lock(path);
        auto doc = read(path);
        NSMutableArray *from = doc[redo ? @"redo" : @"undo"], *to = doc[redo ? @"undo" : @"redo"];
        NSDictionary *command = from.lastObject;
        if (!command) return false;
        NSMutableDictionary *items = doc[command[@"collection"]];
        NSString *k = command[@"id"];
        id value = command[redo ? @"after" : @"before"];
        if (value == NSNull.null) [items removeObjectForKey:k];
        else items[k] = [value mutableCopy];
        [to addObject:command];
        [from removeLastObject];
        save(path, doc);
        return true;
    }
}
std::pair<bool, bool> markerHistory(const Path &path) {
    @autoreleasepool {
        if (path.empty()) return {};
        auto doc = read(path);
        return {[doc[@"undo"] count] > 0, [doc[@"redo"] count] > 0};
    }
}
void renameMarker(const Path &path, size_t id, const std::string &name) {
    changeMarker(path, id, [&](auto m) { m[@"name"] = nameValue(name, id >= newMarkerBase ? id - newMarkerBase : id); });
}
void deleteMarker(const Path &path, size_t id) {
    changeMarker(path, id, [](auto m) { m[@"deleted"] = @YES; });
}
void moveMarker(const Path &path, size_t id, Frame frame) {
    check(frame >= 0 && frame < inspect(path).frames, "Marker is outside the recorded tape");
    changeMarker(path, id, [&](auto m) { check([m[@"state"] intValue] == 0, "Marker is not resolved");
                                        m[@"frame"] = @(frame); });
}
void annotateMarker(const Path &path, size_t id, std::string notes, std::string colour) {
    changeMarker(path, id, [&](auto m) { m[@"notes"] = str(notes); m[@"colour"] = str(colour); });
}
void saveIdea(const Path &path, Range r, const std::string &title, const std::string &tags, bool favorite,
              const std::string &id) {
    auto info = inspect(path);
    check(r.first >= 0 && r.end > r.first && r.end <= info.frames, "Select recorded audio for the Idea");
    const auto marks = namedMarkers(path, 0, SIZE_MAX);
    @autoreleasepool {
        Lock lock(path);
        auto doc = read(path);
        NSString *k = str(id.empty() ? uuid() : id);
        NSDictionary *before = doc[@"ideas"][k];
        check(id.empty() || before, "Idea no longer exists");
        NSMutableArray *related = [NSMutableArray array];
        for (const auto &marker : marks)
            if (marker.frame >= r.first && marker.frame < r.end) [related addObject:str(marker.uuid)];
        edit(doc, @"ideas", k,
             @{@"markers": related, @"assets": before[@"assets"] ?: @[], @"title": str(title.empty() ? "Untitled Idea" : title), @"tags": str(tags),
               @"first": @(r.first), @"end": @(r.end), @"favorite": @(favorite),
               @"session": str(info.id), @"created": before[@"created"] ?: stamp(), @"updated": stamp()});
        save(path, doc);
    }
}
std::vector<Idea> readIdeas(const Path &path) {
    @autoreleasepool {
        auto doc = read(path);
        NSDictionary *items = doc[@"ideas"];
        std::vector<Idea> result;
        for (NSString *k in items) {
            NSDictionary *idea = items[k];
            Idea decoded{utf(k), utf(idea[@"title"]), utf(idea[@"tags"]),
                         {[idea[@"first"] longLongValue], [idea[@"end"] longLongValue]},
                         [idea[@"favorite"] boolValue]};
            for (NSString *asset in idea[@"assets"]) decoded.assets.push_back(utf(asset));
            for (NSString *mark in idea[@"markers"]) decoded.markers.push_back(utf(mark));
            result.push_back(std::move(decoded));
        }
        return result;
    }
}
void linkIdeaAsset(const Path &path, const std::string &ideaId, const std::string &assetId, bool link) {
    @autoreleasepool {
        check([[NSUUID alloc] initWithUUIDString:str(assetId)] != nil, "Invalid media identifier");
        Lock lock(path);
        auto doc = read(path);
        NSString *k = str(ideaId);
        NSMutableDictionary *idea = [doc[@"ideas"][k] mutableCopy];
        check(idea != nil, "Idea no longer exists");
        NSMutableArray *assets = [idea[@"assets"] mutableCopy] ?: [NSMutableArray array];
        [assets removeObject:str(assetId)];
        if (link) [assets addObject:str(assetId)];
        idea[@"assets"] = assets;
        idea[@"updated"] = stamp();
        edit(doc, @"ideas", k, idea);
        save(path, doc);
    }
}
} // namespace sketch
