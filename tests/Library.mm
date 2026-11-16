#include "Library.h"
#include "Storage.h"
#import <Foundation/Foundation.h>
#include <fstream>
#include <future>
#include <iostream>
using namespace sketch;
namespace fs = std::filesystem;
void check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
int main() {
    @autoreleasepool {
        auto root = fs::temp_directory_path() / ("sketch-library-test-" + uuid());
        fs::create_directories(root);
        auto catalog = root / "catalog" / "test.sqlite";
        auto call = [&](NSString *operation, NSDictionary *args) -> NSDictionary * {
            auto data = [NSJSONSerialization dataWithJSONObject:@{
                @"version" : @1,
                @"operation" : operation,
                @"arguments" : args
            }
                                                        options:0
                                                          error:nil];
            auto result = libraryRequest(root, catalog, std::string((const char *)data.bytes, data.length));
            return [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:result.data()
                                                                          length:result.size()]
                                                   options:0
                                                     error:nil];
        };
        try {
            Settings s;
            s.root = root;
            s.sessionLabel = "Same name";
            s.projectId = uuid();
            s.instanceId = uuid();
            s.sessionId = uuid();
            auto tape = root / "one";
            fs::create_directory(tape);
            {
                Storage storage(tape, s);
                float samples[128]{};
                storage.append(samples, 64, {}, false);
                storage.checkpoint(true);
            }
            auto id = inspect(tape).id;
            NSString *identifier = [NSString stringWithUTF8String:id.c_str()];
            check(recordingProject(tape) == s.projectId, "Project identity not captured");
            auto r = call(@"refresh", @{});
            check([r[@"count"] intValue] == 1, "Index count");
            auto rows = call(@"listRecordings", @{})[@"recordings"];
            check([rows count] == 1, "Missing row");
            auto edit = call(
                @"updateRecordingMetadata", @{
                    @"id" : identifier,
                    @"revision" : @0,
                    @"patch" : @{
                        @"title" : @"Piano café 🎹",
                        @"notes" : @"chorus",
                        @"tags" : @[ @"funk", @"guitar" ],
                        @"favorite" : @YES
                    }
                })[@"recording"];
            check([edit[@"revision"] intValue] == 1, "Revision not incremented");
            bool rejected = false;
            try {
                call(
                    @"updateRecordingMetadata",
                    @{@"id" : identifier,
                      @"revision" : @0,
                      @"patch" : @{@"title" : @"stale"}});
            } catch (...) {
                rejected = true;
            }
            check(rejected, "Stale edit accepted");
            auto search = call(@"listRecordings", @{@"query" : @"chorus"})[@"recordings"];
            check([search count] == 1, "FTS notes search failed");
            auto filtered = call(@"listRecordings", @{@"projectId" : @"other"})[@"recordings"];
            check([filtered count] == 0, "Project filter leaked");
            call(
                @"saveCollection",
                @{@"revision" : @0,
                  @"title" : @"Album",
                  @"artist" : @"Artist",
                  @"items" : @[ identifier ]});
            fs::remove(catalog);
            fs::remove(catalog.string() + "-wal");
            fs::remove(catalog.string() + "-shm");
            call(@"rebuild", @{});
            auto restored = call(@"getRecording", @{@"id" : identifier})[@"recording"];
            check([restored[@"title"] isEqual:@"Piano café 🎹"] && [restored[@"favorite"] boolValue],
                  "Rebuild lost annotations");
            check([call(@"listCollections", @{})[@"collections"] count] == 1, "Rebuild lost collection");
            fs::rename(tape, root / "moved");
            call(@"refresh", @{});
            check([call(@"listRecordings", @{})[@"recordings"] count] == 1, "Relocation duplicated UUID");
            auto exported = call(@"exportWave", @{@"id" : identifier});
            check(fs::file_size([[exported objectForKey:@"path"] UTF8String]) > 64 * 8, "WAV export failed");
            fs::copy(root / "moved", root / "duplicate", fs::copy_options::recursive);
            auto dup = call(@"refresh", @{});
            check([dup[@"errors"] count] == 2, "Duplicate UUID was silently accepted");
            rejected = false;
            try {
                call(
                    @"updateRecordingMetadata",
                    @{@"id" : identifier,
                      @"revision" : @1,
                      @"patch" : @{@"path" : @"/tmp/escape"}});
            } catch (...) {
                rejected = true;
            }
            check(rejected, "Unvalidated metadata accepted");
            fs::remove_all(root / "duplicate");
            auto queued = call(@"createJob", @{@"jobOperation" : @"exportWave", @"ids" : @[ identifier ]});
            auto completed = call(@"executeJob", @{@"id" : queued[@"jobId"]});
            check([completed[@"job"][@"status"] isEqual:@"completed"], "Export job failed");
            auto cancelled = call(
                @"createJob",
                @{@"jobOperation" : @"archiveLossless",
                  @"ids" : @[ identifier ]});
            call(@"cancelJob", @{@"id" : cancelled[@"jobId"]});
            auto stopped = call(@"executeJob", @{@"id" : cancelled[@"jobId"]});
            check([stopped[@"job"][@"status"] isEqual:@"cancelled"], "Queued cancellation failed");
            check(fs::exists(root / "moved" / "audio.caf"), "Cancelled job changed source");
            {
                std::ofstream damaged(catalog, std::ios::binary | std::ios::trunc);
                damaged << "invalid database";
            }
            call(@"rebuild", @{});
            check([call(@"listRecordings", @{})[@"recordings"] count] == 1, "Corrupt catalog rebuild failed");
            auto unified = call(@"searchLibrary", @{@"query" : @"chorus", @"limit" : @20});
            check([unified[@"hits"] count] >= 1, "Unified search missed recording notes");
            auto enrolled = call(@"enrollRecording", @{@"path" : [NSString stringWithUTF8String:(root / "moved").c_str()],
                                                       @"id" : identifier});
            check([enrolled[@"enrolled"] boolValue], "Trusted tape enrollment failed");
            auto sources = call(@"listVideoSources", @{@"id" : identifier});
            check([sources[@"sources"] isKindOfClass:NSArray.class], "Video source listing failed");
            std::cout << "Library persistence, search, revisions, rebuild, relocation, duplicate identity, "
                         "collections, export, unified search and enrollment passed\n";
            fs::remove_all(root);
            return 0;
        } catch (const std::exception &e) {
            std::cerr << e.what() << "\n";
            fs::remove_all(root);
            return 1;
        }
    }
}
