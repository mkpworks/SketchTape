#include "Library.h"
#include "MusicAutomation.h"
#include "Storage.h"
#include <iostream>
using namespace sketch;
namespace fs = std::filesystem;
void check(bool ok, const char *m) {
    if (!ok)
        throw std::runtime_error(m);
}
int main() {
    @autoreleasepool {
        auto root = fs::temp_directory_path() / ("sketch-music-test-" + uuid());
        fs::create_directories(root);
        auto call = [&](NSString *op, NSDictionary *args) -> NSDictionary * {
            auto input = [NSJSONSerialization dataWithJSONObject:@{
                @"version" : @1,
                @"operation" : op,
                @"arguments" : args
            }
                                                         options:0
                                                           error:nil];
            auto output = libraryRequest(root, root / "catalog" / "test.sqlite",
                                         std::string((const char *)input.bytes, input.length));
            return [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:output.data()
                                                                          length:output.size()]
                                                   options:0
                                                     error:nil];
        };
        try {
            NSMutableArray *ids = [NSMutableArray array];
            for (int i = 0; i < 2; ++i) {
                auto tape = root / std::to_string(i);
                fs::create_directory(tape);
                Settings s;
                {
                    Storage storage(tape, s);
                    float samples[9600]{};
                    storage.append(samples, 4800, {}, false);
                    storage.checkpoint(true);
                }
                [ids addObject:[NSString stringWithUTF8String:inspect(tape).id.c_str()]];
            }
            call(@"refresh", @{});
            auto collections = call(
                @"saveCollection",
                @{@"revision" : @0,
                  @"title" : @"Quoted \\\" Album",
                  @"artist" : @"Artist",
                  @"items" : ids});
            NSString *id = collections[@"collections"][0][@"id"];
            int imports = 0, creates = 0, tags = 0;
            setMusicScriptRunnerForTesting([&](NSString *script) -> NSAppleEventDescriptor * {
                if ([script containsString:@"make new user playlist"]) {
                    ++creates;
                    return [NSAppleEventDescriptor descriptorWithString:@"PLAYLIST"];
                }
                if ([script containsString:@"set added to add"]) {
                    ++imports;
                    return [NSAppleEventDescriptor
                        descriptorWithString:[NSString stringWithFormat:@"TRACK%d", imports]];
                }
                if ([script containsString:@"set track number"]) {
                    ++tags;
                    check([script containsString:@"set album artist"], "Missing album metadata");
                    return [NSAppleEventDescriptor
                        descriptorWithString:[script containsString:@"TRACK1"] ? @"TRACK1" : @"TRACK2"];
                }
                if ([script containsString:@"every track"]) {
                    auto list = [NSAppleEventDescriptor listDescriptor];
                    [list insertDescriptor:[NSAppleEventDescriptor descriptorWithString:@"TRACK1"] atIndex:1];
                    [list insertDescriptor:[NSAppleEventDescriptor descriptorWithString:@"TRACK2"] atIndex:2];
                    return list;
                }
                throw std::runtime_error("Unexpected Music automation");
            });
            auto first = call(@"exportCollectionToMusic", @{@"id" : id, @"album" : @YES});
            check([first[@"errors"] count] == 0 && [first[@"orderVerified"] boolValue],
                  "Simulated Music export failed");
            call(@"exportCollectionToMusic", @{@"id" : id, @"album" : @YES});
            check(imports == 2 && creates == 1 && tags == 4, "Re-export created duplicate tracks");
            setMusicScriptRunnerForTesting([](NSString *) -> NSAppleEventDescriptor * {
                throw std::runtime_error("Automation permission denied");
            });
            auto denied = call(@"exportCollectionToMusic", @{@"id" : id, @"album" : @YES});
            check([denied[@"errors"] count] == 2, "Denied automation reported success");
            setMusicScriptRunnerForTesting({});
            fs::remove_all(root);
            std::cout << "Music test double: import, album metadata, order verification, re-export "
                         "deduplication and denied automation passed. Real Music not exercised.\n";
            return 0;
        } catch (const std::exception &e) {
            setMusicScriptRunnerForTesting({});
            std::cerr << e.what() << "\n";
            fs::remove_all(root);
            return 1;
        }
    }
}
