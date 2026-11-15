#include "Media.h"
#import <Foundation/Foundation.h>
#define ChunkHeader WavpackChunkHeader
#include <wavpack.h>
#undef ChunkHeader
#include <array>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <sys/file.h>
#include <unistd.h>
namespace sketch {
namespace {
namespace fs = std::filesystem;
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
NSString *ns(const Path &p) {
    return [NSString stringWithUTF8String:p.c_str()];
}
NSDictionary *json(const Path &p) {
    auto data = [NSData dataWithContentsOfFile:ns(p)];
    id d = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
    check([d isKindOfClass:NSDictionary.class], "Invalid media manifest");
    return d;
}
struct FD {
    int fd = -1;
    ~FD() {
        if (fd >= 0)
            close(fd);
    }
};
using WV = std::unique_ptr<WavpackContext, decltype(&WavpackCloseFile)>;
WV decoder(const Path &p) {
    char error[128]{};
    WV w(WavpackOpenFileInput(p.c_str(), error, 0, 0), WavpackCloseFile);
    check(bool(w), error);
    return w;
}
int output(void *context, void *data, int32_t size) {
    return fwrite(data, 1, size, (FILE *)context) == size;
}
void syncDirectory(const Path &p) {
    FD d{open(p.c_str(), O_RDONLY | O_DIRECTORY)};
    check(d.fd >= 0 && fsync(d.fd) == 0, "Cannot flush archive directory");
}
void publish(const Path &path, NSDictionary *object) {
    auto data = [NSJSONSerialization dataWithJSONObject:object options:0 error:nil];
    check(data != nil, "Invalid asset manifest");
    auto temp = path.string() + "." + uuid() + ".part";
    FD f{open(temp.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600)};
    check(f.fd >= 0, "Cannot create asset manifest");
    try {
        size_t offset = 0;
        while (offset < data.length) {
            auto n = write(f.fd, (const char *)data.bytes + offset, data.length - offset);
            check(n > 0, "Asset manifest write failed");
            offset += n;
        }
        check(fsync(f.fd) == 0, "Asset manifest flush failed");
        check(rename(temp.c_str(), path.c_str()) == 0, "Asset publication failed");
        syncDirectory(path.parent_path());
    } catch (...) {
        fs::remove(temp);
        throw;
    }
}
} // namespace
Path currentMedia(const Path &folder) {
    @autoreleasepool {
        auto path = folder / "media-v1.json";
        if (!fs::exists(path)) {
            check(!fs::is_symlink(folder / "audio.caf"), "Media may not be a symbolic link");
            return folder / "audio.caf";
        }
        check(!fs::is_symlink(path), "Media manifest may not be a symbolic link");
        auto d = json(path);
        check([d[@"version"] isKindOfClass:NSNumber.class] && [d[@"version"] intValue] == 1,
              "Unsupported media manifest version");
        auto capture = json(folder / "recording.json");
        check([d[@"recordingId"] isEqual:capture[@"recording"]], "Media belongs to a different recording");
        NSString *name = d[@"path"];
        check([name isKindOfClass:NSString.class], "Invalid media path");
        Path relative(name.UTF8String);
        check(relative == relative.filename() && !relative.empty() && relative != "." && relative != "..",
              "Unsafe media path");
        auto media = folder / relative;
        check(!fs::is_symlink(media), "Media may not be a symbolic link");
        check([d[@"codec"] isEqual:@"wavpack"] && relative.extension() == ".wv", "Unsupported media codec");
        return media;
    }
}
struct MediaReader::Impl {
    FD lease;
    FILE *caf = nullptr;
    WV wv{nullptr, WavpackCloseFile};
    Info info;
    Frame length = 0;
    ~Impl() {
        if (caf)
            fclose(caf);
    }
};
MediaReader::MediaReader(const Path &folder, const Info &info, bool acquireLease)
    : impl(std::make_unique<Impl>()) {
    impl->info = info;
    check(info.channels >= 1 && info.channels <= 2 && info.frames >= 0, "Invalid reader format");
    if (acquireLease) {
        impl->lease.fd = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
        check(impl->lease.fd >= 0 && flock(impl->lease.fd, LOCK_SH | LOCK_NB) == 0,
              "Recording is being managed; try again");
    }
    auto media = currentMedia(folder);
    if (media.extension() == ".caf") {
        auto bytes = fs::file_size(media);
        check(bytes >= 68, "Truncated CAF header");
        impl->length = std::min<Frame>(info.frames, (bytes - 68) / (4 * info.channels));
        impl->caf = fopen(media.c_str(), "rb");
        check(impl->caf != nullptr, "Cannot open CAF audio");
    } else {
        impl->wv = decoder(media);
        auto *w = impl->wv.get();
        check((WavpackGetMode(w) & MODE_FLOAT) && (WavpackGetMode(w) & MODE_LOSSLESS) &&
                  WavpackGetFloatNormExp(w) == 127,
              "Archive is not lossless float32 audio");
        check(WavpackGetNumChannels(w) == info.channels && WavpackGetSampleRate(w) == info.rate &&
                  WavpackGetNumSamples64(w) == info.frames,
              "Archive format differs from recording");
        impl->length = info.frames;
    }
}
MediaReader::~MediaReader() = default;
Frame MediaReader::frames() const {
    return impl->length;
}
int MediaReader::read(Frame first, int count, float *samples) {
    check(first >= 0 && first <= impl->length && count >= 0, "Invalid audio read range");
    count = int(std::min<Frame>(count, impl->length - first));
    if (!count)
        return 0;
    if (impl->caf) {
        check(fseeko(impl->caf, 68 + first * 4 * impl->info.channels, SEEK_SET) == 0, "CAF seek failed");
        check(fread(samples, 4 * impl->info.channels, count, impl->caf) == size_t(count), "CAF read failed");
    } else {
        auto *w = impl->wv.get();
        if (WavpackGetSampleIndex64(w) != first)
            check(WavpackSeekSample64(w, first), "Archive seek failed");
        // WavPack exposes IEEE bit patterns through int32_t, never numeric conversion.
        std::vector<int32_t> bits(size_t(count) * impl->info.channels);
        check(WavpackUnpackSamples(w, bits.data(), count) == count && WavpackGetNumErrors(w) == 0,
              "Archive decode failed");
        std::memcpy(samples, bits.data(), bits.size() * 4);
    }
    return count;
}
void archiveLossless(const Path &folder, bool removeOriginal, const std::function<bool()> &cancelled,
                     const std::function<void(double)> &progress) {
    @autoreleasepool {
        auto info = inspect(folder);
        FD directory{open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW)};
        check(directory.fd >= 0 && flock(directory.fd, LOCK_EX | LOCK_NB) == 0,
              "Recording is in use; stop preview before archiving");
        FD writer{openat(directory.fd, "active-v1.lock", O_CREAT | O_RDWR | O_NOFOLLOW, 0600)};
        check(writer.fd >= 0 && flock(writer.fd, LOCK_EX | LOCK_NB) == 0,
              "Cannot archive an active or paused recording");
        auto manifest = json(folder / "recording.json");
        check([manifest[@"final"] boolValue] && [manifest[@"frames"] longLongValue] == info.frames,
              "Only complete finalized recordings can be archived");
        check(currentMedia(folder).filename() == "audio.caf", "Recording already has an archived master");
        check(info.frames > 0 && info.rate == std::floor(info.rate) && info.rate <= INT32_MAX,
              "Unsupported archive audio format");
        const uint64_t original = fs::file_size(folder / "audio.caf");
        check(fs::space(folder).available > original + original / 4 + (512ull << 20),
              "Insufficient temporary archive space and recording reserve");
        auto destination = folder / ("audio-" + uuid() + ".wv");
        auto temp = destination.string() + ".part";
        bool published = false;
        auto cancel = [&] {
            if (cancelled && cancelled())
                throw std::runtime_error("Archive cancelled; original master retained");
        };
        try {
            MediaReader source(folder, info, false);
            std::unique_ptr<FILE, decltype(&fclose)> file(fopen(temp.c_str(), "wb"), fclose);
            check(bool(file), "Cannot create archive");
            WV encoder(WavpackOpenFileOutput(output, file.get(), nullptr), WavpackCloseFile);
            check(bool(encoder), "Cannot initialize WavPack encoder");
            WavpackConfig config{};
            config.bits_per_sample = 32;
            config.bytes_per_sample = 4;
            config.num_channels = info.channels;
            config.sample_rate = int(info.rate);
            config.float_norm_exp = 127;
            config.channel_mask = info.channels == 1 ? 4 : 3;
            check(WavpackSetConfiguration64(encoder.get(), &config, info.frames, nullptr) &&
                      WavpackPackInit(encoder.get()),
                  "Cannot configure lossless float archive");
            std::array<float, 16384> samples;
            std::array<int32_t, 16384> bits;
            for (Frame pos = 0; pos < info.frames;) {
                cancel();
                int n = source.read(pos, int(std::min<Frame>(8192, info.frames - pos)), samples.data());
                std::memcpy(bits.data(), samples.data(), n * info.channels * 4);
                check(WavpackPackSamples(encoder.get(), bits.data(), n), "WavPack encoding failed");
                pos += n;
                if (progress)
                    progress(.5 * pos / info.frames);
            }
            check(WavpackFlushSamples(encoder.get()), "WavPack finalization failed");
            encoder.reset();
            check(fflush(file.get()) == 0 && fsync(fileno(file.get())) == 0, "Archive flush failed");
            file.reset();
            auto verify = decoder(temp);
            check(WavpackGetNumSamples64(verify.get()) == info.frames &&
                      WavpackGetNumChannels(verify.get()) == info.channels &&
                      WavpackGetSampleRate(verify.get()) == info.rate,
                  "Archive verification format mismatch");
            for (Frame pos = 0; pos < info.frames;) {
                cancel();
                int n = source.read(pos, int(std::min<Frame>(8192, info.frames - pos)), samples.data());
                check(WavpackUnpackSamples(verify.get(), bits.data(), n) == n &&
                          std::memcmp(samples.data(), bits.data(), n * info.channels * 4) == 0,
                      "Lossless archive verification failed: samples differ");
                pos += n;
                if (progress)
                    progress(.5 + .5 * pos / info.frames);
            }
            check(WavpackGetNumErrors(verify.get()) == 0, "Archive checksum verification failed");
            verify.reset();
            cancel();
            fs::rename(temp, destination);
            syncDirectory(folder);
            publish(
                folder / "media-v1.json", @{
                    @"version" : @1,
                    @"recordingId" : manifest[@"recording"],
                    @"path" : ns(destination.filename()),
                    @"codec" : @"wavpack",
                    @"verification" : @"bit-exact",
                    @"originalBytes" : @(original),
                    @"frames" : @(info.frames),
                    @"sampleRate" : @(info.rate),
                    @"channels" : @(info.channels)
                });
            published = true;
            if (removeOriginal) {
                fs::remove(folder / "audio.caf");
                syncDirectory(folder);
            }
        } catch (...) {
            std::error_code ec;
            fs::remove(temp, ec);
            if (!published && !fs::exists(folder / "media-v1.json"))
                fs::remove(destination, ec);
            throw;
        }
    }
}
} // namespace sketch

#import <AudioToolbox/AudioToolbox.h>
namespace sketch {
void exportAAC(const Path &folder, const Path &destination, int bitrate) {
    check(bitrate == 128000 || bitrate == 192000 || bitrate == 256000, "Unsupported AAC bitrate");
    auto info = inspect(folder);
    MediaReader source(folder, info);
    fs::create_directories(destination.parent_path());
    check(!fs::exists(destination), "Export destination already exists");
    check(fs::space(destination.parent_path()).available >
              uint64_t(info.frames / info.rate * bitrate / 8) * 2 + (512ull << 20),
          "Insufficient export space");
    auto temp = destination.string() + "." + uuid() + ".part";
    struct AudioFile {
        ExtAudioFileRef ref = nullptr;
        ~AudioFile() {
            if (ref)
                ExtAudioFileDispose(ref);
        }
    };
    try {
        @autoreleasepool {
            AudioStreamBasicDescription output{};
            output.mSampleRate = info.rate;
            output.mFormatID = kAudioFormatMPEG4AAC;
            output.mChannelsPerFrame = info.channels;
            UInt32 size = sizeof(output);
            check(AudioFormatGetProperty(kAudioFormatProperty_FormatInfo, 0, nullptr, &size, &output) ==
                      noErr,
                  "AAC unavailable for source format");
            AudioFile file;
            auto url = [NSURL fileURLWithPath:ns(temp)];
            check(ExtAudioFileCreateWithURL((__bridge CFURLRef)url, kAudioFileM4AType, &output, nullptr, 0,
                                            &file.ref) == noErr,
                  "Cannot create AAC export");
            AudioStreamBasicDescription input{};
            input.mSampleRate = info.rate;
            input.mFormatID = kAudioFormatLinearPCM;
            input.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
            input.mBytesPerPacket = input.mBytesPerFrame = 4 * info.channels;
            input.mFramesPerPacket = 1;
            input.mChannelsPerFrame = info.channels;
            input.mBitsPerChannel = 32;
            check(ExtAudioFileSetProperty(file.ref, kExtAudioFileProperty_ClientDataFormat, sizeof(input),
                                          &input) == noErr,
                  "Cannot configure AAC input");
            AudioConverterRef converter = nullptr;
            size = sizeof(converter);
            check(ExtAudioFileGetProperty(file.ref, kExtAudioFileProperty_AudioConverter, &size,
                                          &converter) == noErr,
                  "AAC encoder unavailable");
            UInt32 quality = bitrate;
            check(AudioConverterSetProperty(converter, kAudioConverterEncodeBitRate, sizeof(quality),
                                            &quality) == noErr,
                  "Requested AAC bitrate unavailable");
            std::array<float, 16384> samples;
            for (Frame pos = 0; pos < info.frames;) {
                int n = source.read(pos, int(std::min<Frame>(8192, info.frames - pos)), samples.data());
                for (int i = 0; i < n * info.channels; ++i)
                    check(std::isfinite(samples[i]),
                          "AAC cannot represent non-finite samples; use WAV or lossless archive");
                AudioBufferList buffers{
                    1, {{UInt32(info.channels), UInt32(n * info.channels * 4), samples.data()}}};
                check(ExtAudioFileWrite(file.ref, n, &buffers) == noErr, "AAC encoding failed");
                pos += n;
            }
            auto ref = file.ref;
            file.ref = nullptr;
            check(ExtAudioFileDispose(ref) == noErr, "AAC finalization failed");
            AudioFile verify;
            check(ExtAudioFileOpenURL((__bridge CFURLRef)url, &verify.ref) == noErr,
                  "AAC verification open failed");
            AudioStreamBasicDescription decoded{};
            size = sizeof(decoded);
            check(ExtAudioFileGetProperty(verify.ref, kExtAudioFileProperty_FileDataFormat, &size,
                                          &decoded) == noErr &&
                      decoded.mChannelsPerFrame == info.channels && decoded.mSampleRate == info.rate,
                  "AAC verification format mismatch");
            check(ExtAudioFileSetProperty(verify.ref, kExtAudioFileProperty_ClientDataFormat, sizeof(input),
                                          &input) == noErr,
                  "AAC verification decoder failed");
            Frame frames = 0;
            while (true) {
                UInt32 n = 8192;
                AudioBufferList buffers{
                    1, {{UInt32(info.channels), UInt32(samples.size() * 4), samples.data()}}};
                check(ExtAudioFileRead(verify.ref, &n, &buffers) == noErr, "AAC decode verification failed");
                if (!n)
                    break;
                frames += n;
            }
            check(frames == info.frames, "AAC duration differs from source; export withheld");
            FD data{open(temp.c_str(), O_RDONLY)};
            check(data.fd >= 0 && fsync(data.fd) == 0, "AAC flush failed");
            check(link(temp.c_str(), destination.c_str()) == 0,
                  "Cannot publish AAC without overwriting destination");
            fs::remove(temp);
            syncDirectory(destination.parent_path());
        }
    } catch (...) {
        std::error_code error;
        fs::remove(temp, error);
        throw;
    }
}
} // namespace sketch
