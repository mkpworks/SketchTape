// Native AUv2 host probe. Run against the installed component after auval.
#import <AudioToolbox/AUCocoaUIView.h>
#import <AudioToolbox/AudioToolbox.h>
#import <Cocoa/Cocoa.h>
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>
static void ok(OSStatus status, const char *action) {
    if (status)
        throw std::runtime_error(std::string(action) + " returned " + std::to_string(status));
}
struct Timeline {
    int beatCalls = 0, transportCalls = 0;
    double sample = 0;
};
static OSStatus tempo(void *data, Float64 *beat, Float64 *bpm) {
    auto &t = *static_cast<Timeline *>(data);
    ++t.beatCalls;
    if (beat)
        *beat = t.sample / 24000;
    if (bpm)
        *bpm = 120;
    return noErr;
}
static OSStatus transport(void *data, Boolean *playing, Boolean *changed, Float64 *sample, Boolean *cycle,
                          Float64 *left, Float64 *right) {
    auto &t = *static_cast<Timeline *>(data);
    ++t.transportCalls;
    if (playing)
        *playing = true;
    if (changed)
        *changed = false;
    if (sample)
        *sample = t.sample;
    if (cycle)
        *cycle = true;
    if (left)
        *left = 0;
    if (right)
        *right = 4;
    return noErr;
}
static OSStatus pull(void *, AudioUnitRenderActionFlags *, const AudioTimeStamp *, UInt32, UInt32 count,
                     AudioBufferList *audio) {
    for (UInt32 c = 0; c < audio->mNumberBuffers; ++c) {
        auto *p = static_cast<float *>(audio->mBuffers[c].mData);
        for (UInt32 i = 0; i < count; ++i)
            p[i] = float(i + 1) / 1000;
    }
    return noErr;
}
int main(int argc, const char **argv) {
    @autoreleasepool {
        try {
            [NSApplication sharedApplication];
            AudioComponentDescription desc{'aufx', 'SkTp', 'SkAu', 0, 0};
            AudioComponent component = nullptr;
            if (argc == 2) {
                auto *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]];
                auto bundle = CFBundleCreate(kCFAllocatorDefault, (__bridge CFURLRef)url);
                if (!bundle || !CFBundleLoadExecutable(bundle))
                    throw std::runtime_error("Could not load the built AU bundle");
                auto factory = reinterpret_cast<AudioComponentFactoryFunction>(
                    CFBundleGetFunctionPointerForName(bundle, CFSTR("Sketch_TapeAUFactory")));
                if (!factory) throw std::runtime_error("AU factory not exported");
                component = AudioComponentRegister(&desc, CFSTR("MKP Works: Sketch Tape (local probe)"), 0x000400, factory);
                // The bundle stays loaded for this process only.
            } else component = AudioComponentFindNext(nullptr, &desc);
            if (!component)
                throw std::runtime_error("AU is not registered");
            AudioUnit unit{};
            ok(AudioComponentInstanceNew(component, &unit), "instantiate");
            Timeline timeline;
            HostCallbackInfo clock{};
            clock.hostUserData = &timeline;
            clock.beatAndTempoProc = tempo;
            clock.transportStateProc = transport;
            ok(AudioUnitSetProperty(unit, kAudioUnitProperty_HostCallbacks, kAudioUnitScope_Global, 0, &clock,
                                    sizeof(clock)),
               "host timing");
            CFStringRef label = CFSTR("Probe bass");
            ok(AudioUnitSetProperty(unit, kAudioUnitProperty_ContextName, kAudioUnitScope_Global, 0, &label,
                                    sizeof(label)),
               "track name");
            AudioStreamBasicDescription format{48000,
                                               kAudioFormatLinearPCM,
                                               UInt32(kAudioFormatFlagsNativeFloatPacked) |
                                                   UInt32(kAudioFormatFlagIsNonInterleaved),
                                               4,
                                               1,
                                               4,
                                               1,
                                               32,
                                               0};
            for (auto scope : {kAudioUnitScope_Input, kAudioUnitScope_Output})
                ok(AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, scope, 0, &format,
                                        sizeof(format)),
                   "mono format");
            AURenderCallbackStruct input{pull, nullptr};
            ok(AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0,
                                    &input, sizeof(input)),
               "input callback");
            ok(AudioUnitInitialize(unit), "initialize");
            @autoreleasepool {
                UInt32 size = 0;
                ok(AudioUnitGetPropertyInfo(unit, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0,
                                            &size, nullptr),
                   "Cocoa UI info");
                std::vector<char> mem(size);
                auto *ui = reinterpret_cast<AudioUnitCocoaViewInfo *>(mem.data());
                ok(AudioUnitGetProperty(unit, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, ui,
                                        &size),
                   "Cocoa UI class");
                NSBundle *bundle = [NSBundle bundleWithURL:(__bridge NSURL *)ui->mCocoaAUViewBundleLocation];
                Class cls = [bundle classNamed:(__bridge NSString *)ui->mCocoaAUViewClass[0]];
                id<AUCocoaUIBase> factory = [[cls alloc] init];
                NSView *view = [factory uiViewForAudioUnit:unit withSize:NSMakeSize(820, 520)];
                if (!view)
                    throw std::runtime_error("AU view missing");
                std::cout << "AU Cocoa view " << view.frame.size.width << " x " << view.frame.size.height
                          << "\n";
                CFRelease(ui->mCocoaAUViewBundleLocation);
                CFRelease(ui->mCocoaAUViewClass[0]);
                label = CFSTR("Renamed bass");
                ok(AudioUnitSetProperty(unit, kAudioUnitProperty_ContextName, kAudioUnitScope_Global, 0,
                                        &label, sizeof(label)),
                   "rename");
                std::array<float, 128> output{};
                AudioBufferList list{1, {{1, 512, output.data()}}};
                for (int i = 0; i < 100; ++i) {
                    timeline.sample = i * 128;
                    AudioTimeStamp ts{};
                    ts.mFlags = kAudioTimeStampSampleTimeValid;
                    ts.mSampleTime = timeline.sample;
                    AudioUnitRenderActionFlags flags = 0;
                    ok(AudioUnitRender(unit, &flags, &ts, 0, 128, &list), "render");
                    for (int j = 0; j < 128; ++j)
                        if (output[j] != float(j + 1) / 1000)
                            throw std::runtime_error("Pass-through mismatch");
                }
                if (!timeline.beatCalls || !timeline.transportCalls)
                    throw std::runtime_error("Host clock was never queried");
                std::cout << "PASS native AU mono rendering, context name and rename accepted, "
                          << timeline.beatCalls << " beat and " << timeline.transportCalls
                          << " transport callbacks\n";
                // The Cocoa view's autorelease pool must drain before the instance disappears.
                [view removeFromSuperview];
                [(NSObject *)factory release];
            }
            ok(AudioUnitUninitialize(unit), "uninitialize");
            AudioComponentInstanceDispose(unit);
            return 0;
        } catch (const std::exception &e) {
            std::cerr << "FAIL: " << e.what() << "\n";
            return 1;
        }
    }
}
