#include "Library.h"
#include "MarkerEdits.h"
#include "RecordingId.h"
#include "Media.h"
#include "MusicAutomation.h"
#include "MusicalMap.h"
#include "../shared/storage/SchemaMigration.h"
#import <ImageIO/ImageIO.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CommonCrypto/CommonDigest.h>
#import <Foundation/Foundation.h>
#import <AVFoundation/AVFoundation.h>

@interface SketchPreviewToken : NSObject
@property(nonatomic, copy) NSString *token;
@property(nonatomic, copy) NSString *sourceId;
@property(nonatomic, copy) NSString *recordingId;
@property(nonatomic, assign) int64_t requestedValue;
@property(nonatomic, assign) int64_t actualValue;
@property(nonatomic, assign) int32_t timescale;
@property(nonatomic, strong) NSData *jpeg;
@property(nonatomic, strong) NSDate *created;
@end
@implementation SketchPreviewToken
@end
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <set>
#include <sqlite3.h>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace sketch {
static thread_local MusicScriptRunner musicTestRunner;
void setMusicScriptRunnerForTesting(MusicScriptRunner runner) {
    musicTestRunner = std::move(runner);
}
namespace {
namespace fs = std::filesystem;
NSString *ns(const std::string &s) {
    return [NSString stringWithUTF8String:s.c_str()] ?: @"";
}
std::string utf(NSString *s) {
    return s.UTF8String ?: "";
}
void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
NSString *string(id value) {
    return [value isKindOfClass:NSString.class] ? value : @"";
}
NSString *now() {
    return [NSISO8601DateFormatter stringFromDate:NSDate.date
                                         timeZone:[NSTimeZone timeZoneForSecondsFromGMT:0]
                                    formatOptions:NSISO8601DateFormatWithInternetDateTime];
}
NSString *exportBasename(NSString *title, NSString *extension) {
    NSMutableString *name = [NSMutableString string];
    NSString *source = title.length ? title : @"Recording";
    for (NSUInteger i = 0; i < source.length; ++i) {
        unichar c = [source characterAtIndex:i];
        if (c < 32 || std::strchr("/\\:?%*|\"<>", char(c)))
            [name appendString:@"-"];
        else
            [name appendFormat:@"%C", c];
    }
    while ([name hasPrefix:@"."] || [name hasPrefix:@" "])
        [name deleteCharactersInRange:NSMakeRange(0, 1)];
    while ([name hasSuffix:@" "] || [name hasSuffix:@"."])
        [name deleteCharactersInRange:NSMakeRange(name.length - 1, 1)];
    if (!name.length)
        [name setString:@"Recording"];
    if (name.length > 120)
        [name deleteCharactersInRange:NSMakeRange(120, name.length - 120)];
    return [name stringByAppendingPathExtension:extension];
}
Path uniqueExportPath(const Path &directory, NSString *basename) {
    Path candidate = directory / utf(basename);
    if (!fs::exists(candidate))
        return candidate;
    const auto stem = candidate.stem().string();
    const auto extension = candidate.extension().string();
    for (int i = 2; i < 10000; ++i) {
        Path next = directory / (stem + "-" + std::to_string(i) + extension);
        if (!fs::exists(next))
            return next;
    }
    return directory / (stem + "-" + uuid() + extension);
}
NSData *encode(id object) {
    NSError *error = nil;
    auto data = [NSJSONSerialization dataWithJSONObject:object options:NSJSONWritingSortedKeys error:&error];
    require(data != nil, "Cannot serialize library metadata");
    return data;
}
NSDictionary *read(const Path &path, bool optional = false) {
    if (optional && !fs::exists(path))
        return @{};
    require(!fs::is_symlink(path) && fs::file_size(path) <= (16ull << 20),
            "Unsafe or oversized library metadata file");
    auto data = [NSData dataWithContentsOfFile:ns(path.string())];
    auto object = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
    require([object isKindOfClass:NSDictionary.class], "Missing or invalid library metadata");
    return object;
}
struct Lock {
    int fd = -1;
    Lock(const Path &path, bool directory = false, bool shared = false) {
        fd = open(path.c_str(),
                  (directory ? O_RDONLY | O_DIRECTORY : O_CREAT | O_RDWR) | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0 || flock(fd, ((directory || shared) ? LOCK_SH : LOCK_EX) | LOCK_NB)) {
            if (fd >= 0)
                close(fd);
            throw std::runtime_error("Library item is busy or unavailable; retry the operation");
        }
    }
    ~Lock() {
        close(fd);
    }
};
void durableWrite(const Path &path, NSDictionary *object) {
    auto data = encode(object);
    auto temp = path.parent_path() / (".library-" + uuid() + ".tmp");
    int fd = open(temp.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    require(fd >= 0, "Cannot create metadata temporary file");
    bool ok = true;
    size_t offset = 0;
    while (offset < data.length) {
        auto n = write(fd, (const char *)data.bytes + offset, data.length - offset);
        if (n <= 0) {
            ok = false;
            break;
        }
        offset += size_t(n);
    }
    ok = fsync(fd) == 0 && ok;
    ok = close(fd) == 0 && ok;
    if (!ok || rename(temp.c_str(), path.c_str()) != 0) {
        fs::remove(temp);
        throw std::runtime_error("Cannot durably publish library metadata");
    }
    int dir = open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY);
    if (dir < 0)
        throw std::runtime_error("Cannot flush metadata directory");
    ok = fsync(dir) == 0;
    close(dir);
    require(ok, "Cannot flush metadata directory");
}
NSDictionary *metadata(const Path &path) {
    auto d = read(path / "library-v1.json", true);
    if (d.count) {
        require([d[@"version"] isKindOfClass:NSNumber.class] && [d[@"version"] intValue] == 1,
                "Unsupported library metadata version");
        for (NSString *key in @[
                 @"recordingId", @"title", @"notes", @"status", @"projectId", @"projectName", @"artist",
                 @"updatedUTC"
             ])
            require(!d[key] || [d[key] isKindOfClass:NSString.class], "Invalid annotation field");
        require(!d[@"revision"] || [d[@"revision"] isKindOfClass:NSNumber.class],
                "Invalid annotation revision");
        require(!d[@"favorite"] || [d[@"favorite"] isKindOfClass:NSNumber.class], "Invalid favorite");
        if (d[@"tags"]) {
            require([d[@"tags"] isKindOfClass:NSArray.class], "Invalid tags");
            for (id tag in d[@"tags"])
                require([tag isKindOfClass:NSString.class], "Invalid tag");
        }
    }
    return d;
}
struct Statement {
    sqlite3_stmt *stmt = nullptr;
    Statement(sqlite3 *db, const char *sql) {
        require(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK, sqlite3_errmsg(db));
    }
    ~Statement() {
        sqlite3_finalize(stmt);
    }
    void bind(int i, NSString *s) {
        require(sqlite3_bind_text(stmt, i, s.UTF8String, -1, SQLITE_TRANSIENT) == SQLITE_OK,
                "Cannot bind catalog value");
    }
    bool next() {
        auto rc = sqlite3_step(stmt);
        require(rc == SQLITE_ROW || rc == SQLITE_DONE, sqlite3_errmsg(sqlite3_db_handle(stmt)));
        return rc == SQLITE_ROW;
    }
    NSString *text(int i) {
        auto p = sqlite3_column_text(stmt, i);
        return p ? [NSString stringWithUTF8String:(const char *)p] : @"";
    }
};
struct Catalog {
    sqlite3 *db = nullptr;
    explicit Catalog(const Path &path) {
        fs::create_directories(path.parent_path());
        if (sqlite3_open_v2(path.c_str(), &db,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                            nullptr) != SQLITE_OK) {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("Cannot open library catalog");
        }
        try {
            sqlite3_busy_timeout(db, 3000);
            // Phase 2: additive migrations through shared/storage (user_version → 3).
            sketch::storage::migrateCatalog(db);
        } catch (...) {
            sqlite3_close(db);
            db = nullptr;
            throw;
        }
    }
    ~Catalog() {
        if (db)
            sqlite3_close(db);
    }
    void exec(const char *sql) {
        char *error = nullptr;
        auto rc = sqlite3_exec(db, sql, nullptr, nullptr, &error);
        std::string message = error ? error : "Catalog error";
        sqlite3_free(error);
        if (rc != SQLITE_OK)
            throw std::runtime_error(message);
    }
};
NSDictionary *record(const Path &path) {
    auto manifest = read(path / "recording.json");
    auto meta = metadata(path);
    NSString *identifier = string(manifest[@"recording"]);
    require(identifier.length > 0, "Recording has no UUID");
    if (meta.count)
        require([meta[@"recordingId"] isEqual:identifier], "Metadata belongs to another recording");
    auto result = [meta mutableCopy];
    result[@"id"] = identifier;
    result[@"revision"] = meta[@"revision"] ?: @0;
    result[@"projectId"] = meta[@"projectId"] ?: string(manifest[@"projectId"]);
    result[@"projectName"] = meta[@"projectName"] ?: string(manifest[@"sessionLabel"]);
    result[@"track"] = string(manifest[@"label"]);
    result[@"createdUTC"] = string(manifest[@"createdUTC"]);
    result[@"instanceId"] = string(manifest[@"instance"]);
    result[@"sessionId"] = string(manifest[@"session"]);
    result[@"timezone"] = string(manifest[@"timezone"]);
    result[@"sourceApplication"] = string(manifest[@"sourceApplication"]);
    result[@"finalizedUTC"] = string(manifest[@"finalizedUTC"]);
    auto map = readMusicalMap(path);
    if (!map.empty()) {
        const auto &first = map.front();
        bool changed = false;
        for (const auto &segment : map)
            if (segment.bpm != first.bpm || segment.numerator != first.numerator ||
                segment.denominator != first.denominator)
                changed = true;
        result[@"musicalContext"] = @{
            @"initialTempo" : @(first.bpm),
            @"numerator" : @(first.numerator),
            @"denominator" : @(first.denominator),
            @"changed" : @(changed),
            @"source" : first.source == TimingSource::host ? @"host"
            : first.source == TimingSource::retained       ? @"retained"
                                                           : @"fallback"
        };
    }
    result[@"title"] = meta[@"title"] ?: string(manifest[@"label"]);
    result[@"notes"] = meta[@"notes"] ?: @"";
    result[@"tags"] = meta[@"tags"] ?: @[];
    result[@"favorite"] = meta[@"favorite"] ?: @NO;
    result[@"status"] = meta[@"status"] ?: @"Unreviewed";
    result[@"finalized"] = manifest[@"final"] ?: @NO;
    result[@"format"] = fs::exists(path / "media-v1.json") ? @"WavPack float32 lossless" : @"CAF float32";
    result[@"sampleRate"] = manifest[@"rate"] ?: @0;
    result[@"channels"] = manifest[@"channels"] ?: @0;
    result[@"frames"] = manifest[@"frames"] ?: @0;
    result[@"missing"] = @NO;
    try {
        auto info = inspect(path);
        result[@"frames"] = @(info.frames);
        result[@"duration"] = @(info.frames / info.rate);
    } catch (const std::exception &e) {
        result[@"missing"] = @YES;
        result[@"error"] = ns(e.what());
        result[@"duration"] = @0;
    }
    uint64_t total = 0, master = 0, exports = 0, cache = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->is_symlink(ec))
            continue;
        auto size = it->file_size(ec);
        if (ec)
            break;
        total += size;
        if (it->path().filename() == "audio.caf" || it->path().extension() == ".wv")
            master += size;
        else if (it->path().lexically_relative(path).begin()->string() == "Exports")
            exports += size;
        else if (it->path().filename().string().starts_with("waveform."))
            cache += size;
    }
    require(!ec, "Could not measure recording storage");
    result[@"bytes"] = @(total);
    result[@"masterBytes"] = @(master);
    result[@"exportBytes"] = @(exports);
    result[@"cacheBytes"] = @(cache);
    return result;
}
void index(Catalog &catalog, const Path &path, NSDictionary *r) {
    auto json = encode(r);
    Statement q(catalog.db,
                "INSERT INTO recordings(id,path,project,created,title,bytes,seconds,favorite,json,missing) "
                "VALUES(?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
                "path=excluded.path,project=excluded.project,created=excluded.created,title=excluded.title,"
                "bytes=excluded.bytes,seconds=excluded.seconds,favorite=excluded.favorite,json=excluded.json,"
                "missing=excluded.missing");
    q.bind(1, r[@"id"]);
    q.bind(2, ns(path.string()));
    q.bind(3, r[@"projectId"]);
    q.bind(4, r[@"createdUTC"]);
    q.bind(5, r[@"title"]);
    sqlite3_bind_int64(q.stmt, 6, [r[@"bytes"] longLongValue]);
    sqlite3_bind_double(q.stmt, 7, [r[@"duration"] doubleValue]);
    sqlite3_bind_int(q.stmt, 8, [r[@"favorite"] boolValue]);
    q.bind(9, [[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding]);
    sqlite3_bind_int(q.stmt, 10, [r[@"missing"] boolValue]);
    q.next();
    Statement remove(catalog.db, "DELETE FROM search WHERE id=?");
    remove.bind(1, r[@"id"]);
    remove.next();
    Statement search(catalog.db, "INSERT INTO search(id,text) VALUES(?,?)");
    search.bind(1, r[@"id"]);
    NSMutableArray *terms = [NSMutableArray arrayWithArray:@[
        string(r[@"title"]), string(r[@"notes"]), string(r[@"projectName"]), string(r[@"track"]),
        [r[@"tags"] componentsJoinedByString:@" "]
    ]];
    for (const auto &marker : namedMarkers(path, 0, SIZE_MAX)) {
        [terms addObject:ns(marker.name)];
        [terms addObject:ns(marker.notes)];
    }
    for (const auto &idea : readIdeas(path)) {
        [terms addObject:ns(idea.title)];
        [terms addObject:ns(idea.tags)];
    }
    search.bind(2, [terms componentsJoinedByString:@" "]);
    search.next();
}
Path resolve(Catalog &catalog, const Path &root, NSString *id) {
    require(id.length > 0, "A recording ID is required");
    Statement q(catalog.db, "SELECT path FROM recordings WHERE id=?");
    q.bind(1, id);
    require(q.next(), "Recording is not indexed; refresh the library");
    Path path(utf(q.text(0)));
    require(fs::canonical(path).parent_path() == fs::canonical(root) && !fs::is_symlink(path),
            "Recording is outside the selected library");
    require([read(path / "recording.json")[@"recording"] isEqual:id],
            "Recording identity changed; refresh the library");
    return path;
}
void transactionIndex(Catalog &c, const Path &path) {
    auto r = record(path);
    c.exec("BEGIN IMMEDIATE");
    try {
        index(c, path, r);
        sketch::storage::importLegacyRecordings(c.db);
        sketch::storage::appendChangeLog(c.db, "asset", utf(string(r[@"id"])), "updated");
        c.exec("COMMIT");
    } catch (...) {
        c.exec("ROLLBACK");
        throw;
    }
}
NSDictionary *portable(const Path &root, const char *filename) {
    auto d = read(root / filename, true);
    if (d.count)
        require([d[@"version"] intValue] == 1, "Unsupported portable library version");
    return d;
}
#include "ImageAttachments.inc"
#include "VideoKeyframe.inc"

NSString *ftsMatchQuery(NSString *query) {
    return videoKeyframe::ftsQuery(query);
}

NSArray *markerArray(const Path &path) {
    NSMutableArray *markers = [NSMutableArray array];
    for (auto &marker : namedMarkers(path, 0, SIZE_MAX))
        [markers addObject:@{
            @"id" : ns(marker.uuid),
            @"frame" : @(marker.frame),
            @"name" : ns(marker.name),
            @"notes" : ns(marker.notes),
            @"colour" : ns(marker.colour),
            @"kind" : ns(marker.kind)
        }];
    return markers;
}

NSString *appleQuote(NSString *value) {
    auto escaped = [value stringByReplacingOccurrencesOfString:@"\\" withString:@"\\\\"];
    escaped = [escaped stringByReplacingOccurrencesOfString:@"\"" withString:@"\\\""];
    return [NSString stringWithFormat:@"\"%@\"", escaped];
}
NSAppleEventDescriptor *musicScript(NSString *body) {
    if (musicTestRunner)
        return musicTestRunner(body);
    NSString *source = [NSString stringWithFormat:@"with timeout of 120 seconds\ntell application id "
                                                  @"\"com.apple.Music\"\n%@\nend tell\nend timeout",
                                                  body];
    NSDictionary *error = nil;
    NSAppleScript *script = [[NSAppleScript alloc] initWithSource:source];
    auto result = [script executeAndReturnError:&error];
    if (!result)
        throw std::runtime_error("Music automation failed. Allow Sketch Tape Library in System Settings > "
                                 "Privacy & Security > Automation, or export files for manual import. " +
                                 utf(string(error[NSAppleScriptErrorMessage])));
    return result;
}
NSDictionary *perform(const Path &root, Catalog &c, NSDictionary *request) {
    require([request[@"version"] intValue] == 1, "Unsupported bridge version");
    NSString *op = string(request[@"operation"]);
    NSDictionary *a = request[@"arguments"] ?: @{};
    require([a isKindOfClass:NSDictionary.class], "Invalid operation arguments");
    for (NSString *key in
         @[ @"id", @"query", @"projectId", @"sort", @"title", @"name", @"artist", @"description" ])
        require(!a[key] || ([a[key] isKindOfClass:NSString.class] && [a[key] length] <= 100000),
                "Invalid text argument");
    for (NSString *key in @[ @"revision", @"favorites", @"offset", @"limit", @"album" ])
        require(!a[key] || [a[key] isKindOfClass:NSNumber.class], "Invalid numeric argument");
    if (auto result=imageAttachments::handle(root,c,op,a)) return result;
    if (auto result=videoKeyframe::handle(root,c,op,a)) return result;
    if ([op isEqual:@"enrollRecording"]) {
        // Trusted native hosts only. JavaScript never supplies filesystem paths.
        NSString *pathArg = string(a[@"path"]);
        require(pathArg.length > 0, "Recording path is required");
        Path path(utf(pathArg));
        require(fs::is_directory(path) && !fs::is_symlink(path), "Recording folder is unavailable");
        require(fs::canonical(path).parent_path() == fs::canonical(root), "Recording is outside the selected library");
        auto manifest = read(path / "recording.json");
        NSString *identifier = string(manifest[@"recording"]);
        require(identifier.length > 0 && identifier.length <= 128, "Invalid recording identity");
        if (string(a[@"id"]).length)
            require([identifier isEqual:string(a[@"id"])], "Recording identity does not match");
        transactionIndex(c, path);
        return @{@"recording" : record(path), @"enrolled" : @YES};
    }
    if ([op isEqual:@"currentSequence"]) {
        return @{@"sequence" : @(sketch::storage::currentChangeSequence(c.db))};
    }
    if ([op isEqual:@"changesSince"]) {
        int64_t after = [a[@"after"] longLongValue];
        int limit = std::clamp(a[@"limit"] ? [a[@"limit"] intValue] : 500, 1, 5000);
        NSMutableArray *events = [NSMutableArray array];
        Statement q(c.db,
                    "SELECT sequence, entity_kind, entity_id, op, created_at FROM local_change_log "
                    "WHERE sequence > ? ORDER BY sequence ASC LIMIT ?");
        sqlite3_bind_int64(q.stmt, 1, after);
        sqlite3_bind_int(q.stmt, 2, limit);
        while (q.next()) {
            [events addObject:@{
                @"sequence" : @(sqlite3_column_int64(q.stmt, 0)),
                @"entityKind" : q.text(1),
                @"entityId" : q.text(2),
                @"op" : q.text(3),
                @"createdAt" : q.text(4)
            }];
        }
        return @{
            @"events" : events,
            @"sequence" : @(sketch::storage::currentChangeSequence(c.db))
        };
    }
    if ([op isEqual:@"searchLibrary"]) {
        NSString *query = [string(a[@"query"]) stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        NSString *project = string(a[@"projectId"]);
        bool favorites = [a[@"favorites"] boolValue];
        int limit = std::clamp(a[@"limit"] ? [a[@"limit"] intValue] : 50, 1, 200);
        int offset = std::max(0, [a[@"offset"] intValue]);
        NSMutableArray *hits = [NSMutableArray array];
        if (!query.length) return @{@"hits" : @[], @"offset" : @(offset), @"limit" : @(limit)};
        const auto idQuery = sketch::recordingIdFromQuery(utf(query));
        if (!idQuery.empty()) {
            Statement exact(c.db, "SELECT r.json FROM recordings r WHERE lower(r.id)=? LIMIT 1");
            exact.bind(1, ns(idQuery));
            if (exact.next()) {
                auto data = [exact.text(0) dataUsingEncoding:NSUTF8StringEncoding];
                NSDictionary *r = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
                [hits addObject:@{
                    @"kind" : @"recording",
                    @"recordingId" : string(r[@"id"]),
                    @"title" : string(r[@"title"]),
                    @"excerpt" : @"",
                    @"projectName" : string(r[@"projectName"]),
                    @"createdUTC" : string(r[@"createdUTC"])
                }];
            }
            return @{@"hits" : hits, @"offset" : @0, @"limit" : @(limit), @"idQuery" : @YES};
        }
        NSString *match = ftsMatchQuery(query);
        {
            std::string sql = "SELECT r.json FROM recordings r WHERE r.id IN (SELECT id FROM search WHERE search MATCH ?) "
                              "AND (?='' OR r.project=?) AND (?=0 OR r.favorite=1) ORDER BY r.created DESC,r.id LIMIT ? OFFSET ?";
            Statement q(c.db, sql.c_str());
            q.bind(1, match);
            q.bind(2, project);
            q.bind(3, project);
            sqlite3_bind_int(q.stmt, 4, favorites);
            sqlite3_bind_int(q.stmt, 5, limit);
            sqlite3_bind_int(q.stmt, 6, offset);
            while (q.next() && hits.count < (NSUInteger)limit) {
                auto data = [q.text(0) dataUsingEncoding:NSUTF8StringEncoding];
                NSDictionary *r = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
                NSString *excerpt = string(r[@"notes"]);
                if (excerpt.length > 160) excerpt = [[excerpt substringToIndex:160] stringByAppendingString:@"…"];
                [hits addObject:@{
                    @"kind" : @"recording",
                    @"recordingId" : string(r[@"id"]),
                    @"title" : string(r[@"title"]),
                    @"excerpt" : excerpt,
                    @"projectName" : string(r[@"projectName"]),
                    @"createdUTC" : string(r[@"createdUTC"])
                }];
            }
        }
        {
            std::string sql =
                "SELECT DISTINCT i.json,l.recording_id FROM images i "
                "JOIN image_links l ON l.image_id=i.id "
                "JOIN recordings r ON r.id=l.recording_id "
                "WHERE i.id IN (SELECT id FROM image_search WHERE image_search MATCH ?) "
                "AND (?='' OR r.project=?) AND (?=0 OR r.favorite=1) "
                "ORDER BY i.created_at DESC,i.id LIMIT ? OFFSET ?";
            Statement q(c.db, sql.c_str());
            q.bind(1, match);
            q.bind(2, project);
            q.bind(3, project);
            sqlite3_bind_int(q.stmt, 4, favorites);
            sqlite3_bind_int(q.stmt, 5, limit);
            sqlite3_bind_int(q.stmt, 6, offset);
            while (q.next() && hits.count < (NSUInteger)limit * 2) {
                auto data = [q.text(0) dataUsingEncoding:NSUTF8StringEncoding];
                NSDictionary *image = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
                NSString *excerpt = string(image[@"caption"]);
                if (!excerpt.length) excerpt = string(image[@"notes"]);
                if (excerpt.length > 160) excerpt = [[excerpt substringToIndex:160] stringByAppendingString:@"…"];
                [hits addObject:@{
                    @"kind" : @"visual",
                    @"recordingId" : q.text(1),
                    @"visualId" : string(image[@"id"]),
                    @"visualLabel" : string(image[@"title"]),
                    @"title" : string(image[@"title"]),
                    @"excerpt" : excerpt
                }];
            }
        }
        return @{@"hits" : hits, @"offset" : @(offset), @"limit" : @(limit)};
    }
    if ([op isEqual:@"createJob"]) {
        NSString *operation = string(a[@"jobOperation"]);
        require([@[ @"archiveLossless", @"exportWave", @"exportAAC" ] containsObject:operation],
                "Unsupported job operation");
        NSArray *ids = a[@"ids"];
        require([ids isKindOfClass:NSArray.class] && ids.count > 0 && ids.count <= 10000,
                "Select between 1 and 10000 recordings");
        NSMutableArray *items = [NSMutableArray array];
        NSMutableSet *seen = [NSMutableSet set];
        for (id identifier in ids) {
            require([identifier isKindOfClass:NSString.class] && ![seen containsObject:identifier],
                    "Invalid or duplicate job recording");
            resolve(c, root, identifier);
            [seen addObject:identifier];
            [items addObject:@{@"id" : identifier, @"status" : @"queued"}];
        }
        NSString *destinationDirectory = string(a[@"destinationDirectory"]);
        if (destinationDirectory.length) {
            Path destination(utf(destinationDirectory));
            require(destination.is_absolute() && fs::is_directory(destination) && !fs::is_symlink(destination),
                    "Export destination must be an existing folder");
        }
        auto identifier = ns(uuid());
        fs::create_directories(root / "Jobs");
        NSMutableDictionary *job = [@{
            @"version" : @1,
            @"id" : identifier,
            @"operation" : operation,
            @"status" : @"queued",
            @"createdUTC" : now(),
            @"items" : items,
            @"progress" : @0
        } mutableCopy];
        if (destinationDirectory.length)
            job[@"destinationDirectory"] = destinationDirectory;
        durableWrite(root / "Jobs" / (utf(identifier) + ".json"), job);
        return @{@"jobId" : identifier};
    }
    if ([op isEqual:@"getJobs"]) {
        NSMutableArray *jobs = [NSMutableArray array];
        if (fs::exists(root / "Jobs"))
            for (const auto &entry : fs::directory_iterator(root / "Jobs")) {
                if (entry.path().extension() != ".json" || entry.is_symlink())
                    continue;
                try {
                    NSMutableDictionary *job = [read(entry.path()) mutableCopy];
                    if ([job[@"status"] isEqual:@"running"]) {
                        try {
                            Lock lease(entry.path().string() + ".lock");
                            job[@"status"] = @"interrupted";
                            job[@"error"] = @"The application stopped during this job. Inspect the "
                                            @"recordings before retrying; verified masters remain playable.";
                            durableWrite(entry.path(), job);
                        } catch (...) {
                        }
                    }
                    [jobs addObject:job];
                } catch (const std::exception &e) {
                    [jobs addObject:@{@"status" : @"failed", @"error" : ns(e.what())}];
                }
            }
        return @{@"jobs" : jobs};
    }
    if ([op isEqual:@"executeJob"] || [op isEqual:@"cancelJob"]) {
        NSString *identifier = string(a[@"id"]);
        require([[NSUUID alloc] initWithUUIDString:identifier] != nil, "Invalid job ID");
        auto path = root / "Jobs" / (utf(identifier) + ".json");
        auto cancelPath = path.string() + ".cancel";
        if ([op isEqual:@"cancelJob"]) {
            require(fs::exists(path), "Unknown job");
            durableWrite(cancelPath, @{@"cancel" : @YES});
            return @{@"requested" : @YES};
        }
        Lock lease(path.string() + ".lock");
        NSMutableDictionary *job = [read(path) mutableCopy];
        require([job[@"status"] isEqual:@"queued"], "Only queued jobs can start");
        job[@"status"] = @"running";
        job[@"startedUTC"] = now();
        durableWrite(path, job);
        NSMutableArray *items = [job[@"items"] mutableCopy];
        job[@"items"] = items;
        size_t succeeded = 0, failed = 0;
        for (NSUInteger i = 0; i < items.count; ++i) {
            if (fs::exists(cancelPath))
                break;
            NSMutableDictionary *item = [items[i] mutableCopy];
            items[i] = item;
            item[@"status"] = @"running";
            job[@"progress"] = @(double(i) / items.count);
            durableWrite(path, job);
            try {
                auto tape = resolve(c, root, item[@"id"]);
                if ([job[@"operation"] isEqual:@"archiveLossless"]) {
                    auto last = std::chrono::steady_clock::now();
                    archiveLossless(
                        tape, true, [&] { return fs::exists(cancelPath); },
                        [&](double progress) {
                            auto time = std::chrono::steady_clock::now();
                            if (time - last < std::chrono::seconds(1))
                                return;
                            last = time;
                            job[@"progress"] = @((double(i) + progress) / items.count);
                            durableWrite(path, job);
                        });
                    transactionIndex(c, tape);
                } else {
                    const bool aac = [job[@"operation"] isEqual:@"exportAAC"];
                    auto recording = record(tape);
                    NSString *title = string(recording[@"title"]).length ? string(recording[@"title"])
                                                                        : string(recording[@"track"]);
                    NSString *basename = exportBasename(title, aac ? @"m4a" : @"wav");
                    Path destination;
                    NSString *destinationDirectory = string(job[@"destinationDirectory"]);
                    if (destinationDirectory.length) {
                        Path directory(utf(destinationDirectory));
                        require(directory.is_absolute() && fs::is_directory(directory) &&
                                    !fs::is_symlink(directory),
                                "Export destination must be an existing folder");
                        destination = uniqueExportPath(directory, basename);
                    } else {
                        fs::create_directories(tape / "Exports");
                        destination = uniqueExportPath(tape / "Exports", basename);
                    }
                    if (aac)
                        exportAAC(tape, destination);
                    else {
                        auto info = inspect(tape);
                        exportWave(tape, {0, info.frames}, destination);
                    }
                    item[@"exportPath"] = ns(destination.string());
                }
                item[@"status"] = @"completed";
                ++succeeded;
            } catch (const std::exception &e) {
                item[@"status"] = fs::exists(cancelPath) ? @"cancelled" : @"failed";
                item[@"error"] = ns(e.what());
                ++failed;
            }
            durableWrite(path, job);
        }
        job[@"status"] = fs::exists(cancelPath) ? @"cancelled"
                         : failed               ? (succeeded ? @"partially completed" : @"failed")
                                                : @"completed";
        job[@"progress"] = @((double(succeeded) + failed) / items.count);
        job[@"finishedUTC"] = now();
        durableWrite(path, job);
        return @{@"job" : job};
    }
    if ([op isEqual:@"refresh"] || [op isEqual:@"rebuild"]) {
        require(fs::is_directory(root), "Library volume is unavailable; catalog retained");
        NSMutableArray *errors = [NSMutableArray array];
        std::map<std::string, int> occurrences;
        for (const auto &entry : fs::directory_iterator(root)) {
            if (entry.is_symlink() || !entry.is_directory() || !fs::exists(entry.path() / "recording.json"))
                continue;
            try {
                ++occurrences[utf(string(read(entry.path() / "recording.json")[@"recording"]))];
            } catch (...) {
            }
        }
        size_t count = 0;
        // Source inspection happens outside SQL transactions; each recording commits independently.
        for (const auto &entry : fs::directory_iterator(root)) {
            if (entry.is_symlink() || !entry.is_directory() || !fs::exists(entry.path() / "recording.json"))
                continue;
            try {
                Lock directory(entry.path(), true);
                Lock annotation(entry.path() / ".library.lock");
                auto r = record(entry.path());
                require(occurrences[utf(r[@"id"])] == 1,
                        "Duplicate recording UUID; duplicate was not indexed");
                c.exec("BEGIN IMMEDIATE");
                try {
                    index(c, entry.path(), r);
                    c.exec("COMMIT");
                } catch (...) {
                    c.exec("ROLLBACK");
                    throw;
                }
                ++count;
            } catch (const std::exception &e) {
                [errors
                    addObject:@{@"folder" : ns(entry.path().filename().string()), @"error" : ns(e.what())}];
            }
        }
        Statement existing(c.db, "SELECT id,path,json FROM recordings");
        NSMutableArray *missing = [NSMutableArray array];
        while (existing.next()) {
            Path path(utf(existing.text(1)));
            if (!fs::exists(path / "recording.json"))
                [missing addObject:@{@"id" : existing.text(0), @"json" : existing.text(2)}];
        }
        for (NSDictionary *item in missing) {
            NSMutableDictionary *r = [[NSJSONSerialization
                JSONObjectWithData:[item[@"json"] dataUsingEncoding:NSUTF8StringEncoding]
                           options:0
                             error:nil] mutableCopy];
            r[@"missing"] = @YES;
            r[@"error"] = @"Recording folder is unavailable";
            Statement update(c.db, "UPDATE recordings SET missing=1,json=? WHERE id=?");
            update.bind(1, [[NSString alloc] initWithData:encode(r) encoding:NSUTF8StringEncoding]);
            update.bind(2, item[@"id"]);
            update.next();
        }
        [errors addObjectsFromArray:imageAttachments::rebuild(root,c)];
        return @{@"count" : @(count), @"errors" : errors};
    }
    if ([op isEqual:@"listRecordings"]) {
        NSString *sort = string(a[@"sort"]);
        std::string order = [sort isEqual:@"title"]      ? "r.title COLLATE NOCASE"
                            : [sort isEqual:@"bytes"]    ? "r.bytes DESC"
                            : [sort isEqual:@"duration"] ? "r.seconds DESC"
                                                         : "r.created DESC";
        NSString *query = string(a[@"query"]), *project = string(a[@"projectId"]);
        const auto idQuery = sketch::recordingIdFromQuery(utf(query));
        std::string sql;
        if (!idQuery.empty())
            sql = "SELECT r.json FROM recordings r WHERE lower(r.id)=?";
        else {
            sql = "SELECT r.json FROM recordings r WHERE (?='' OR r.project=?) AND (?=0 OR r.favorite=1)";
            if (query.length)
                sql += " AND r.id IN (SELECT id FROM search WHERE search MATCH ?)";
        }
        sql += " ORDER BY " + order + ",r.id LIMIT ? OFFSET ?";
        Statement q(c.db, sql.c_str());
        int n = 1;
        if (!idQuery.empty())
            q.bind(n++, ns(idQuery));
        else {
            q.bind(n++, project);
            q.bind(n++, project);
            sqlite3_bind_int(q.stmt, n++, [a[@"favorites"] boolValue]);
            if (query.length)
                q.bind(n++, ftsMatchQuery(query));
        }
        sqlite3_bind_int(q.stmt, n++, std::clamp(a[@"limit"] ? [a[@"limit"] intValue] : 200, 1, 500));
        sqlite3_bind_int(q.stmt, n, std::max(0, [a[@"offset"] intValue]));
        NSMutableArray *rows = [NSMutableArray array];
        while (q.next()) {
            auto data = [q.text(0) dataUsingEncoding:NSUTF8StringEncoding];
            [rows addObject:[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]];
        }
        return @{@"recordings" : rows};
    }
    if ([op isEqual:@"placeMarker"] || [op isEqual:@"stepMarker"]) {
        auto path = resolve(c, root, string(a[@"id"]));
        size_t count = 0;
        Frame available = 0;
        {
            Lock directory(path, true);
            count = namedMarkers(path, 0, SIZE_MAX).size();
            if ([op isEqual:@"placeMarker"])
                available = inspect(path).frames;
        }
        if (a[@"markerCount"] && [a[@"markerCount"] unsignedLongLongValue] != count)
            throw std::runtime_error("Markers changed in another window; reload before saving");
        if ([op isEqual:@"placeMarker"]) {
            require(available > 0, "This recording has no audio to mark");
            require(a[@"frame"] && [a[@"frame"] isKindOfClass:NSNumber.class], "Missing marker frame");
            auto created = createMarker(path, [a[@"frame"] longLongValue], available);
            require(created.has_value(), "A marker already exists at that position");
        } else {
            const bool redo = [a[@"redo"] boolValue];
            require(stepMarkerHistory(path, redo), redo ? "Nothing to redo" : "Nothing to undo");
        }
        Lock directory(path, true);
        return @{@"recordingId" : string(a[@"id"]), @"markers" : markerArray(path)};
    }
    if ([op isEqual:@"getWaveform"]) {
        auto path = resolve(c, root, string(a[@"id"]));
        Lock directory(path, true);
        auto info = inspect(path);
        NSMutableArray *bins = [NSMutableArray array];
        for (const auto &peak : peaks(path, {0, info.frames}, 512))
            [bins addObject:@[
                @(std::isfinite(peak.low) ? peak.low : 0), @(std::isfinite(peak.high) ? peak.high : 0)
            ]];
        return @{@"peaks" : bins, @"duration" : @(info.frames / info.rate)};
    }
    if ([op isEqual:@"getRecording"] || [op isEqual:@"updateRecordingMetadata"] ||
        [op isEqual:@"getMarkers"]) {
        auto path = resolve(c, root, string(a[@"id"]));
        Lock directory(path, true);
        if ([op isEqual:@"getMarkers"]) {
            NSMutableArray *markers = [NSMutableArray array], *ideas = [NSMutableArray array];
            for (auto &m : namedMarkers(path, 0, SIZE_MAX))
                [markers addObject:@{
                    @"id" : ns(m.uuid),
                    @"frame" : @(m.frame),
                    @"name" : ns(m.name),
                    @"notes" : ns(m.notes)
                }];
            for (auto &i : readIdeas(path))
                [ideas addObject:@{
                    @"id" : ns(i.id),
                    @"title" : ns(i.title),
                    @"first" : @(i.range.first),
                    @"end" : @(i.range.end)
                }];
            return @{@"markers" : markers, @"ideas" : ideas};
        }
        if ([op isEqual:@"updateRecordingMetadata"]) {
            Lock lock(path / ".library.lock");
            auto old = metadata(path);
            require(a[@"revision"] && [a[@"revision"] longLongValue] == [old[@"revision"] longLongValue],
                    "Annotations changed in another window; reload before saving");
            auto d = [old mutableCopy];
            NSDictionary *patch = a[@"patch"];
            require([patch isKindOfClass:NSDictionary.class], "Missing metadata patch");
            NSSet *strings = [NSSet
                setWithArray:@[ @"title", @"notes", @"status", @"projectId", @"projectName", @"artist" ]];
            for (NSString *key in patch) {
                id value = patch[key];
                if ([strings containsObject:key]) {
                    require([value isKindOfClass:NSString.class] && [value length] <= 100000,
                            "Invalid annotation text");
                } else if ([key isEqual:@"tags"]) {
                    require([value isKindOfClass:NSArray.class] && [value count] <= 100, "Invalid tags");
                    for (id tag in value)
                        require([tag isKindOfClass:NSString.class] && [tag length] <= 256, "Invalid tag");
                } else if ([key isEqual:@"favorite"])
                    require([value isKindOfClass:NSNumber.class], "Invalid favorite");
                else
                    throw std::runtime_error("Unsupported annotation field");
                d[key] = value;
            }
            if (d[@"status"])
                require([@[ @"Unreviewed", @"Keep", @"Used", @"Archived" ] containsObject:d[@"status"]],
                        "Invalid recording status");
            d[@"version"] = @1;
            d[@"recordingId"] = a[@"id"];
            d[@"revision"] = @([old[@"revision"] longLongValue] + 1);
            d[@"updatedUTC"] = now();
            durableWrite(path / "library-v1.json", d);
            transactionIndex(c, path);
        }
        return @{@"recording" : record(path)};
    }
    if ([op isEqual:@"listProjects"] || [op isEqual:@"saveProject"]) {
        Lock lock(root / ".projects.lock");
        auto d = [portable(root, "projects-v1.json") mutableCopy];
        NSMutableArray *projects = [d[@"projects"] mutableCopy] ?: [NSMutableArray array];
        if ([op isEqual:@"saveProject"]) {
            NSString *identifier = string(a[@"id"]);
            if (!identifier.length)
                identifier = ns(uuid());
            require(string(a[@"name"]).length > 0, "Project name is required");
            NSUInteger i = [projects indexOfObjectPassingTest:^BOOL(NSDictionary *p, NSUInteger, BOOL *) {
              return [p[@"id"] isEqual:identifier];
            }];
            auto p = i == NSNotFound ? [NSMutableDictionary dictionary] : [projects[i] mutableCopy];
            if(i!=NSNotFound) require(a[@"revision"] && [a[@"revision"] longLongValue]==[p[@"revision"] longLongValue],"Project notes changed; reload before saving");
            p[@"revision"]=@([p[@"revision"] longLongValue]+1);
            if(a[@"description"]) { require([a[@"description"] isKindOfClass:NSString.class] && [a[@"description"] length]<=100000,"Invalid project description"); p[@"description"]=a[@"description"]; }
            p[@"id"] = identifier;
            p[@"name"] = a[@"name"];
            p[@"createdUTC"] = p[@"createdUTC"] ?: now();
            p[@"updatedUTC"] = now();
            if (i == NSNotFound)
                [projects addObject:p];
            else
                projects[i] = p;
            d[@"version"] = @1;
            d[@"projects"] = projects;
            durableWrite(root / "projects-v1.json", d);
            return @{@"project" : p};
        }
        // Embedded project identity lets a moved tape recover its association without the registry.
        Statement q(c.db, "SELECT DISTINCT project,json FROM recordings WHERE project<>'' ORDER BY created");
        while (q.next()) {
            NSString *identifier = q.text(0);
            bool found = false;
            for (NSDictionary *p in projects)
                if ([p[@"id"] isEqual:identifier])
                    found = true;
            if (!found) {
                auto r =
                    [NSJSONSerialization JSONObjectWithData:[q.text(1) dataUsingEncoding:NSUTF8StringEncoding]
                                                    options:0
                                                      error:nil];
                [projects
                    addObject:@{@"id" : identifier, @"name" : r[@"projectName"] ?: @"Untitled Project"}];
            }
        }
        return @{@"projects" : projects};
    }
    if ([op isEqual:@"listCollections"] || [op isEqual:@"saveCollection"] ||
        [op isEqual:@"deleteCollection"]) {
        Lock lock(root / ".collections.lock");
        auto d = [portable(root, "collections-v1.json") mutableCopy];
        NSMutableArray *items = [d[@"collections"] mutableCopy] ?: [NSMutableArray array];
        if (![op isEqual:@"listCollections"]) {
            require(a[@"revision"] && [a[@"revision"] longLongValue] == [d[@"revision"] longLongValue],
                    "Collections changed; refresh before saving");
            NSString *identifier = string(a[@"id"]);
            if (!identifier.length)
                identifier = ns(uuid());
            NSUInteger index = [items indexOfObjectPassingTest:^BOOL(NSDictionary *p, NSUInteger, BOOL *) {
              return [p[@"id"] isEqual:identifier];
            }];
            if ([op isEqual:@"deleteCollection"]) {
                require(index != NSNotFound, "Collection does not exist");
                [items removeObjectAtIndex:index];
            } else {
                require(string(a[@"title"]).length > 0, "Collection title is required");
                NSArray *members = a[@"items"];
                require([members isKindOfClass:NSArray.class] && members.count <= 10000,
                        "Invalid collection members");
                NSMutableSet *seen = [NSMutableSet set];
                for (id member in members) {
                    require([member isKindOfClass:NSString.class] && [member length] > 0 &&
                                ![seen containsObject:member],
                            "Duplicate or invalid collection member");
                    [seen addObject:member];
                }
                NSDictionary *item = @{
                    @"id" : identifier,
                    @"title" : a[@"title"],
                    @"artist" : string(a[@"artist"]),
                    @"description" : string(a[@"description"]),
                    @"items" : members,
                    @"updatedUTC" : now()
                };
                if (index == NSNotFound)
                    [items addObject:item];
                else
                    items[index] = item;
            }
            d[@"version"] = @1;
            d[@"revision"] = @([d[@"revision"] longLongValue] + 1);
            d[@"collections"] = items;
            durableWrite(root / "collections-v1.json", d);
        }
        return @{@"collections" : items, @"revision" : d[@"revision"] ?: @0};
    }
    if ([op isEqual:@"listMusicPlaylists"]) {
        auto result = musicScript(@"set output to {}\nrepeat with p in user playlists\nset end of output to "
                                  @"{persistent ID of p, name of p}\nend repeat\nreturn output");
        NSMutableArray *playlists = [NSMutableArray array];
        for (NSInteger i = 1; i <= result.numberOfItems; ++i) {
            auto p = [result descriptorAtIndex:i];
            [playlists addObject:@{
                @"id" : [p descriptorAtIndex:1].stringValue ?: @"",
                @"name" : [p descriptorAtIndex:2].stringValue ?: @""
            }];
        }
        return @{@"playlists" : playlists};
    }
    if ([op isEqual:@"exportCollectionToMusic"]) {
        NSString *identifier = string(a[@"id"]);
        require([[NSUUID alloc] initWithUUIDString:identifier] != nil, "Invalid collection ID");
        NSDictionary *collection = nil;
        for (NSDictionary *candidate in portable(root, "collections-v1.json")[@"collections"])
            if ([candidate[@"id"] isEqual:identifier])
                collection = candidate;
        require(collection != nil && [collection[@"items"] count] > 0, "Select a non-empty collection");
        fs::create_directories(root / "MusicExports");
        auto path = root / "MusicExports" / (utf(identifier) + ".json");
        Lock lease(path.string() + ".lock");
        NSMutableDictionary *history = [read(path, true) mutableCopy];
        require(![history[@"status"] isEqual:@"creating playlist"],
                "A playlist creation was interrupted. Inspect Music before retrying this export.");
        NSMutableDictionary *tracks = [history[@"tracks"] mutableCopy] ?: [NSMutableDictionary dictionary];
        history[@"tracks"] = tracks;
        NSString *playlist = string(history[@"playlistId"]);
        if (!playlist.length) {
            playlist = string(a[@"playlistId"]);
            if (!playlist.length) {
                history[@"status"] = @"creating playlist";
                history[@"version"] = @1;
                history[@"collectionId"] = identifier;
                durableWrite(path, history);
                try {
                    playlist =
                        musicScript(
                            [NSString stringWithFormat:@"set p to make new user playlist with properties "
                                                       @"{name:%@}\nreturn persistent ID of p",
                                                       appleQuote(collection[@"title"])])
                            .stringValue;
                } catch (...) {
                    history[@"status"] = @"playlist creation failed";
                    durableWrite(path, history);
                    throw;
                }
                history[@"createdPlaylist"] = @YES;
            }
            require(playlist.length > 0, "Music did not return a playlist identifier");
            history[@"playlistId"] = playlist;
            history[@"status"] = @"preparing";
            durableWrite(path, history);
        }
        NSString *target = [NSString
            stringWithFormat:@"first user playlist whose persistent ID is %@", appleQuote(playlist)];
        NSMutableArray *errors = [NSMutableArray array], *expected = [NSMutableArray array];
        NSUInteger ordinal = 0;
        for (NSString *recordingId in collection[@"items"]) {
            ++ordinal;
            NSMutableDictionary *item = [tracks[recordingId] mutableCopy] ?: [NSMutableDictionary dictionary];
            tracks[recordingId] = item;
            try {
                require(![item[@"status"] isEqual:@"importing"],
                        "An import was interrupted before its Music ID was saved. Inspect Music to avoid a "
                        "duplicate.");
                auto tape = resolve(c, root, recordingId);
                auto r = record(tape);
                NSString *trackId = string(item[@"trackId"]);
                if (!trackId.length) {
                    auto exportPath = tape / "Exports" / ("Music-" + uuid() + ".m4a");
                    exportAAC(tape, exportPath, 256000);
                    item[@"exportPath"] = ns(exportPath.string());
                    item[@"sourceAsset"] = ns(currentMedia(tape).filename().string());
                    item[@"status"] = @"importing";
                    durableWrite(path, history);
                    auto script = [NSString
                        stringWithFormat:
                            @"set p to %@\nset added to add {POSIX file %@} to p\nif class of added is list "
                            @"then set added to item 1 of added\nreturn persistent ID of added",
                            target, appleQuote(item[@"exportPath"])];
                    trackId = musicScript(script).stringValue;
                    require(trackId.length > 0, "Music did not return a track identifier");
                    item[@"trackId"] = trackId;
                    item[@"status"] = @"imported";
                    durableWrite(path, history);
                }
                NSString *album = [a[@"album"] boolValue] ? string(collection[@"title"]) : @"Sketch Tape";
                NSString *script =
                    [NSString stringWithFormat:
                                  @"set p to %@\nset t to first track of p whose persistent ID is %@\nset "
                                  @"name of t to %@\nset artist of t to %@\nset album artist of t to %@\nset "
                                  @"album of t to %@\nset track number of t to %lu\nset track count of t to "
                                  @"%lu\nset disc number of t to 1\nreturn persistent ID of t",
                                  target, appleQuote(trackId), appleQuote(r[@"title"]),
                                  appleQuote(string(collection[@"artist"])),
                                  appleQuote(string(collection[@"artist"])), appleQuote(album),
                                  (unsigned long)ordinal, (unsigned long)[collection[@"items"] count]];
                require([musicScript(script).stringValue isEqual:trackId], "Music track verification failed");
                item[@"status"] = @"completed";
                [expected addObject:trackId];
            } catch (const std::exception &e) {
                item[@"error"] = ns(e.what());
                [errors addObject:@{@"id" : recordingId, @"error" : ns(e.what())}];
            }
            durableWrite(path, history);
        }
        bool orderVerified = false;
        if (!errors.count) {
            auto actual = musicScript(
                [NSString stringWithFormat:@"set p to %@\nreturn persistent ID of every track of p", target]);
            NSMutableArray *ids = [NSMutableArray array];
            for (NSInteger i = 1; i <= actual.numberOfItems; ++i)
                [ids addObject:[actual descriptorAtIndex:i].stringValue ?: @""];
            if ([history[@"createdPlaylist"] boolValue])
                orderVerified = [ids isEqual:expected];
            else {
                NSUInteger position = 0;
                for (NSString *id in ids)
                    if (position < expected.count && [id isEqual:expected[position]])
                        ++position;
                orderVerified = position == expected.count;
            }
            if (!orderVerified)
                [errors addObject:@{
                    @"error" : @"Tracks imported, but playlist ordering did not match the collection. Check "
                               @"the playlist in Music."
                }];
        }
        history[@"status"] = errors.count ? @"partially completed" : @"completed";
        history[@"orderVerified"] = @(orderVerified);
        history[@"updatedUTC"] = now();
        durableWrite(path, history);
        return @{
            @"playlistId" : playlist,
            @"errors" : errors,
            @"orderVerified" : @(orderVerified),
            @"message" : @"Local Music export only. Cloud and iPhone availability are not verified. Export "
                         @"files are retained because Music may reference them."
        };
    }
    if ([op isEqual:@"exportAAC"]) {
        auto path = resolve(c, root, string(a[@"id"]));
        auto recording = record(path);
        NSString *title = string(recording[@"title"]).length ? string(recording[@"title"])
                                                            : string(recording[@"track"]);
        NSString *basename = exportBasename(title, @"m4a");
        Path destination;
        NSString *destinationDirectory = string(a[@"destinationDirectory"]);
        if (destinationDirectory.length) {
            Path folder(utf(destinationDirectory));
            require(folder.is_absolute() && fs::is_directory(folder) && !fs::is_symlink(folder),
                    "Export destination must be an existing folder");
            destination = uniqueExportPath(folder, basename);
        } else {
            fs::create_directories(path / "Exports");
            destination = uniqueExportPath(path / "Exports", basename);
        }
        require(!a[@"bitrate"] || [a[@"bitrate"] isKindOfClass:NSNumber.class], "Invalid AAC bitrate");
        exportAAC(path, destination, a[@"bitrate"] ? [a[@"bitrate"] intValue] : 256000);
        return @{@"path" : ns(destination.string())};
    }
    if ([op isEqual:@"archiveLossless"]) {
        auto path = resolve(c, root, string(a[@"id"]));
        require([a[@"removeOriginal"] isKindOfClass:NSNumber.class],
                "Specify whether to remove the original after verification");
        archiveLossless(path, [a[@"removeOriginal"] boolValue]);
        transactionIndex(c, path);
        return @{@"recording" : record(path)};
    }
    if ([op isEqual:@"getPlaybackAsset"] || [op isEqual:@"getRevealAsset"] || [op isEqual:@"exportWave"]) {
        auto path = resolve(c, root, string(a[@"id"]));
        Lock directory(path, true);
        if ([op isEqual:@"getRevealAsset"])
            return @{@"path" : ns(path.string())};
        auto info = inspect(path);
        if ([op isEqual:@"exportWave"]) {
            auto recording = record(path);
            NSString *title = string(recording[@"title"]).length ? string(recording[@"title"])
                                                                : string(recording[@"track"]);
            NSString *basename = exportBasename(title, @"wav");
            Path destination;
            NSString *destinationDirectory = string(a[@"destinationDirectory"]);
            if (destinationDirectory.length) {
                Path folder(utf(destinationDirectory));
                require(folder.is_absolute() && fs::is_directory(folder) && !fs::is_symlink(folder),
                        "Export destination must be an existing folder");
                destination = uniqueExportPath(folder, basename);
            } else {
                fs::create_directories(path / "Exports");
                destination = uniqueExportPath(path / "Exports", basename);
            }
            require(fs::space(destination.parent_path()).available >
                        uint64_t(info.frames) * info.channels * 4 + (512ull << 20),
                    "Insufficient space for WAV export and recording reserve");
            exportWave(path, {0, info.frames}, destination);
            return @{@"path" : ns(destination.string())};
        }
        require([read(path / "recording.json")[@"final"] boolValue],
                "Finalize the recording before standalone playback");
        auto asset = currentMedia(path);
        if (asset.extension() == ".wv") {
            fs::create_directories(path / "Exports");
            asset = path / "Exports" / ("Preview-" + asset.stem().string() + ".wav");
            if (!fs::exists(asset))
                exportWave(path, {0, info.frames}, asset);
        }
        return @{@"path" : ns(asset.string()), @"folder" : ns(path.string())};
    }
    if ([op isEqual:@"getStorageStatistics"]) {
        Statement q(c.db, "SELECT count(*),coalesce(sum(bytes),0),coalesce(sum(seconds),0) FROM recordings "
                          "WHERE (?='' OR project=?)");
        q.bind(1, string(a[@"projectId"]));
        q.bind(2, string(a[@"projectId"]));
        q.next();
        auto space = fs::space(root);
        return @{
            @"recordings" : @(sqlite3_column_int64(q.stmt, 0)),
            @"bytes" : @(sqlite3_column_int64(q.stmt, 1)),
            @"duration" : @(sqlite3_column_double(q.stmt, 2)),
            @"availableBytes" : @(space.available),
            @"totalsAreIndexed" : @YES
        };
    }
    if ([op isEqual:@"listLibrarySources"]) {
        NSMutableArray *sources = [NSMutableArray array];
        Statement q(c.db, "SELECT id, display_name, root_path, scan_status, last_scan_at, error FROM "
                          "library_sources ORDER BY display_name COLLATE NOCASE");
        while (q.next()) {
            Path rootPath(utf(q.text(2)));
            bool available = fs::exists(rootPath);
            [sources addObject:@{
                @"id" : q.text(0),
                @"displayName" : q.text(1),
                @"rootPath" : q.text(2),
                @"scanStatus" : q.text(3),
                @"lastScanAt" : q.text(4),
                @"error" : q.text(5),
                @"available" : @(available)
            }];
        }
        return @{@"sources" : sources};
    }
    if ([op isEqual:@"addLibrarySource"]) {
        // Path comes from the trusted native folder picker only.
        NSString *pathArg = string(a[@"path"]);
        require(pathArg.length > 0 && [pathArg hasPrefix:@"/"], "Source path is required");
        Path sourcePath(utf(pathArg));
        require(fs::is_directory(sourcePath) && !fs::is_symlink(sourcePath), "Source folder unavailable");
        NSString *identifier = string(a[@"id"]);
        if (!identifier.length)
            identifier = ns(uuid());
        NSString *name = string(a[@"displayName"]);
        if (!name.length)
            name = ns(sourcePath.filename().string());
        Statement q(c.db,
                    "INSERT INTO library_sources(id, display_name, root_path, scan_status, last_scan_at, error) "
                    "VALUES(?,?,?,?,datetime('now'),'') "
                    "ON CONFLICT(id) DO UPDATE SET display_name=excluded.display_name, "
                    "root_path=excluded.root_path, scan_status='idle', error=''");
        q.bind(1, identifier);
        q.bind(2, name);
        q.bind(3, ns(sourcePath.string()));
        q.bind(4, @"idle");
        q.next();
        sketch::storage::appendChangeLog(c.db, "source", utf(identifier), "created");
        return @{@"id" : identifier, @"displayName" : name, @"rootPath" : ns(sourcePath.string())};
    }
    if ([op isEqual:@"scanLibrarySource"]) {
        NSString *identifier = string(a[@"id"]);
        require(identifier.length, "Source id required");
        Statement find(c.db, "SELECT root_path FROM library_sources WHERE id=?");
        find.bind(1, identifier);
        require(find.next(), "Unknown library source");
        Path sourcePath(utf(find.text(0)));
        require(fs::exists(sourcePath), "Source is offline");
        int indexed = 0;
        const std::set<std::string> exts = {".wav", ".aif", ".aiff", ".caf", ".wv", ".flac", ".mp3", ".m4a"};
        c.exec("BEGIN IMMEDIATE");
        try {
            for (auto &entry : fs::recursive_directory_iterator(
                     sourcePath, fs::directory_options::skip_permission_denied)) {
                if (!entry.is_regular_file())
                    continue;
                auto ext = entry.path().extension().string();
                for (char &ch : ext)
                    ch = (char)tolower((unsigned char)ch);
                if (!exts.count(ext))
                    continue;
                auto assetId = ns(uuid());
                auto title = ns(entry.path().stem().string());
                Statement ins(c.db,
                              "INSERT INTO audio_assets(id, origin, title, media_kind, duration_seconds, "
                              "format, sample_rate, channels, created_at, status, favorite, project_id, revision) "
                              "VALUES(?,'source',?,'audio',0,?,0,0,datetime('now'),'ready',0,'',1)");
                ins.bind(1, assetId);
                ins.bind(2, title);
                ins.bind(3, ns(ext));
                ins.next();
                Statement loc(c.db,
                              "INSERT INTO asset_locations(id, asset_id, kind, root_source_id, absolute_path, "
                              "relative_path, available) VALUES(?,?, 'referenced', ?, ?, ?, 1)");
                loc.bind(1, [assetId stringByAppendingString:@":loc"]);
                loc.bind(2, assetId);
                loc.bind(3, identifier);
                loc.bind(4, ns(entry.path().string()));
                loc.bind(5, ns(entry.path().lexically_relative(sourcePath).string()));
                loc.next();
                sketch::storage::appendChangeLog(c.db, "asset", utf(assetId), "created");
                indexed++;
                if (indexed >= 5000)
                    break; // bounded first pass; resume via jobs later
            }
            Statement upd(c.db, "UPDATE library_sources SET scan_status='idle', last_scan_at=datetime('now'), "
                                "error='' WHERE id=?");
            upd.bind(1, identifier);
            upd.next();
            c.exec("COMMIT");
        } catch (...) {
            c.exec("ROLLBACK");
            throw;
        }
        return @{@"id" : identifier, @"indexed" : @(indexed)};
    }
    if ([op isEqual:@"importAudio"]) {
        NSArray *paths = a[@"paths"];
        require([paths isKindOfClass:NSArray.class], "Import paths required");
        int count = 0;
        for (id item in paths) {
            require([item isKindOfClass:NSString.class], "Invalid import path");
            Path src(utf((NSString *)item));
            require(fs::is_regular_file(src), "Import file missing");
            auto destDir = root / ("Import-" + uuid());
            fs::create_directories(destDir);
            auto dest = destDir / src.filename();
            fs::copy_file(src, dest);
            auto recordingId = ns(uuid());
            auto manifest = [@{
                @"version" : @1,
                @"recording" : recordingId,
                @"createdUTC" : now(),
                @"sampleRate" : @48000,
                @"channels" : @2,
                @"frames" : @0,
                @"status" : @"final",
                @"importedFrom" : ns(src.string()),
                @"originalFileName" : ns(src.filename().string())
            } mutableCopy];
            durableWrite(destDir / "recording.json", manifest);
            transactionIndex(c, destDir);
            count++;
        }
        return @{@"count" : @(count)};
    }
    if ([op isEqual:@"saveClip"]) {
        NSString *assetId = string(a[@"id"]);
        auto path = resolve(c, root, assetId);
        int64_t start = [a[@"startFrame"] longLongValue];
        int64_t end = [a[@"endFrame"] longLongValue];
        require(end > start, "Clip range invalid");
        NSString *name = string(a[@"name"]);
        if (!name.length)
            name = @"Clip";
        NSString *segmentId = ns(uuid());
        Statement q(c.db,
                    "INSERT INTO segments(id, asset_id, start_frame, end_frame, name, kind, revision) "
                    "VALUES(?,?,?,?,?,'clip',1)");
        q.bind(1, segmentId);
        q.bind(2, assetId);
        sqlite3_bind_int64(q.stmt, 3, start);
        sqlite3_bind_int64(q.stmt, 4, end);
        q.bind(5, name);
        q.next();
        sketch::storage::appendChangeLog(c.db, "segment", utf(segmentId), "created");
        (void)path;
        return @{@"segmentId" : segmentId, @"assetId" : assetId, @"startFrame" : @(start), @"endFrame" : @(end)};
    }
    if ([op isEqual:@"exportSelection"]) {
        auto path = resolve(c, root, string(a[@"id"]));
        int64_t start = [a[@"startFrame"] longLongValue];
        int64_t end = [a[@"endFrame"] longLongValue];
        require(end > start, "Selection range invalid");
        Path destination;
        NSString *destArg = string(a[@"destination"]);
        if (destArg.length)
            destination = Path(utf(destArg));
        else {
            destination = uniqueExportPath(path / "Exports", exportBasename(string(a[@"title"]), @"wav"));
        }
        exportWave(path, {start, end}, destination);
        return @{@"path" : ns(destination.string()), @"startFrame" : @(start), @"endFrame" : @(end)};
    }
    throw std::runtime_error("Unsupported library operation");
}
} // namespace
RecordingAnnotations recordingAnnotations(const Path &path) {
    @autoreleasepool {
        auto d = metadata(path);
        auto manifest = read(path / "recording.json");
        require(!d.count || [d[@"recordingId"] isEqual:manifest[@"recording"]],
                "Metadata belongs to another recording");
        return {utf(string(d[@"title"])), utf(string(d[@"projectName"])),
                utf([d[@"tags"] componentsJoinedByString:@", "]), utf(string(d[@"status"])),
                [d[@"favorite"] boolValue]};
    }
}
LibraryStorage measureLibraryStorage(const Path &root, const std::string &projectId, const Path &current) {
    LibraryStorage stats;
    stats.availableBytes = fs::space(root).available;
    std::set<std::pair<uint64_t, uint64_t>> counted;
    for (const auto &entry : fs::directory_iterator(root)) {
        if (entry.is_symlink() || !entry.is_directory())
            continue;
        bool project = false;
        if (fs::exists(entry.path() / "recording.json"))
            try {
                project = recordingProject(entry.path()) == projectId;
            } catch (...) {
            }
        for (const auto &file : fs::recursive_directory_iterator(entry.path())) {
            if (file.is_symlink() || !file.is_regular_file())
                continue;
            struct stat st{};
            if (lstat(file.path().c_str(), &st) != 0)
                throw std::runtime_error("Storage measurement failed");
            if (!counted.insert({uint64_t(st.st_dev), uint64_t(st.st_ino)}).second)
                continue;
            const auto size = uint64_t(st.st_size);
            stats.libraryBytes += size;
            if (project)
                stats.projectBytes += size;
            if (entry.path() == current)
                stats.currentBytes += size;
        }
    }
    return stats;
}
std::string recordingProject(const Path &path) {
    @autoreleasepool {
        auto m = metadata(path);
        auto manifest = read(path / "recording.json");
        require(!m.count || [m[@"recordingId"] isEqual:manifest[@"recording"]],
                "Metadata belongs to another recording");
        return utf(m[@"projectId"] ?: string(manifest[@"projectId"]));
    }
}
std::string libraryRequest(const Path &root, const Path &catalog, const std::string &request) {
    @autoreleasepool {
        auto data = [ns(request) dataUsingEncoding:NSUTF8StringEncoding];
        auto object = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
        require([object isKindOfClass:NSDictionary.class], "Invalid bridge request");
        fs::create_directories(catalog.parent_path());
        bool rebuilding = [object[@"operation"] isEqual:@"rebuild"];
        Lock catalogLease(catalog.string() + ".lock", false, !rebuilding);
        if (rebuilding && fs::exists(catalog)) {
            sqlite3 *probe = nullptr;
            bool healthy = false;
            if (sqlite3_open_v2(catalog.c_str(), &probe, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
                sqlite3_stmt *statement = nullptr;
                if (sqlite3_prepare_v2(probe, "PRAGMA quick_check", -1, &statement, nullptr) == SQLITE_OK &&
                    sqlite3_step(statement) == SQLITE_ROW)
                    healthy = std::strcmp((const char *)sqlite3_column_text(statement, 0), "ok") == 0;
                sqlite3_finalize(statement);
            }
            if (probe)
                sqlite3_close(probe);
            if (!healthy) {
                auto backup = catalog.string() + ".corrupt-" + uuid();
                fs::rename(catalog, backup);
                for (const auto *suffix : {"-wal", "-shm"})
                    if (fs::exists(catalog.string() + suffix))
                        fs::rename(catalog.string() + suffix, backup + suffix);
            }
        }
        Catalog c(catalog);
        auto result = perform(root, c, object);
        auto bytes = encode(result);
        return std::string((const char *)bytes.bytes, bytes.length);
    }
}
} // namespace sketch
char *sketch_library_request(const char *root, const char *catalog, const char *request) {
    @try {
        try {
            return strdup(sketch::libraryRequest(root, catalog, request).c_str());
        } catch (const std::exception &e) {
            @autoreleasepool {
                auto message = [NSString stringWithUTF8String:e.what()] ?: @"Library operation failed";
                auto data = [NSJSONSerialization dataWithJSONObject:@{@"error" : message}
                                                            options:0
                                                              error:nil];
                return strndup((const char *)data.bytes, data.length);
            }
        }
    } @catch (NSException *exception) {
        @autoreleasepool {
            auto data = [NSJSONSerialization
                dataWithJSONObject:@{@"error" : @"Malformed library metadata or native operation failure"}
                           options:0
                             error:nil];
            return strndup((const char *)data.bytes, data.length);
        }
    }
}
void sketch_library_free(char *s) {
    free(s);
}
