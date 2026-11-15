#pragma once
#import <Foundation/Foundation.h>
#include <functional>
namespace sketch {
// Thread-local test seam: no JavaScript/native bridge method exposes this hook.
using MusicScriptRunner = std::function<NSAppleEventDescriptor *(NSString *)>;
void setMusicScriptRunnerForTesting(MusicScriptRunner);
} // namespace sketch
