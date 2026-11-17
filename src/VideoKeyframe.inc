// Video source discovery, frame preview, and keyframe publication. Included from Library.mm.
namespace videoKeyframe {
using namespace imageAttachments;
static NSMutableDictionary *previewTokens() {
    static NSMutableDictionary *tokens;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ tokens = [NSMutableDictionary dictionary]; });
    return tokens;
}
NSString *ftsQuery(NSString *query) {
    NSMutableArray *terms = [NSMutableArray array];
    for (NSString *term in [query componentsSeparatedByCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet])
        if (term.length)
            [terms addObject:[NSString stringWithFormat:@"\"%@\"",
                                                       [term stringByReplacingOccurrencesOfString:@"\"" withString:@"\"\""]]];
    return [terms componentsJoinedByString:@" AND "];
}
Path tapeForRecording(Catalog &c, const Path &root, NSString *recordingId) {
    return resolve(c, root, recordingId);
}
NSDictionary *legacySidecar(const Path &path) {
    if (!fs::is_regular_file(path) || path.extension() != ".json") return nil;
    auto d = read(path, true);
    if (![d[@"kind"] isKindOfClass:NSString.class]) return nil;
    if ([d[@"kind"] isEqual:@"snapshot"]) return nil;
    return d;
}
NSArray *listSources(const Path &root, Catalog &c, NSDictionary *a) {
    NSString *recordingId = string(a[@"id"]);
    auto tape = tapeForRecording(c, root, recordingId);
    Lock directory(tape, true);
    NSMutableArray *sources = [NSMutableArray array];
    auto media = tape / "Media";
    if (fs::is_directory(media)) {
        for (const auto &entry : fs::directory_iterator(media)) {
            if (entry.is_symlink() || !entry.is_regular_file() || entry.path().extension() != ".json") continue;
            auto sidecar = legacySidecar(entry.path());
            if (!sidecar) continue;
            NSString *file = string(sidecar[@"file"]);
            if (!file.length) continue;
            Path movie = media / utf(file);
            if (!fs::is_regular_file(movie)) continue;
            NSString *session = string(sidecar[@"session"]);
            NSString *recording = string(read(tape / "recording.json")[@"recording"]);
            if (session.length && ![string(sidecar[@"session"]) length]) { /* optional */ }
            (void)recording;
            [sources addObject:@{
                @"id" : string(sidecar[@"id"]).length ? string(sidecar[@"id"]) : ns(entry.path().stem().string()),
                @"label" : string(sidecar[@"source"]).length ? string(sidecar[@"source"]) : @"Legacy video",
                @"kind" : @"legacy",
                @"path" : ns(movie.string()),
                @"duration" : sidecar[@"mediaLast"] ?: @0,
                @"sidecar" : ns(entry.path().string()),
                @"boot" : string(sidecar[@"boot"]),
                @"firstHost" : sidecar[@"firstHost"] ?: [NSNull null],
                @"lastHost" : sidecar[@"lastHost"] ?: [NSNull null],
                @"mediaLast" : sidecar[@"mediaLast"] ?: @0
            }];
        }
    }
    auto managed = media / "VideoSources-v1";
    if (fs::is_directory(managed)) {
        for (const auto &entry : fs::directory_iterator(managed)) {
            if (!entry.is_directory() || entry.is_symlink()) continue;
            auto meta = entry.path() / "source-v1.json";
            if (!fs::is_regular_file(meta)) continue;
            auto d = read(meta);
            if (![string(d[@"recordingId"]) isEqual:recordingId]) continue;
            Path movie = entry.path() / utf(string(d[@"basename"]));
            [sources addObject:@{
                @"id" : string(d[@"id"]),
                @"label" : string(d[@"label"]).length ? string(d[@"label"]) : string(d[@"basename"]),
                @"kind" : @"managed",
                @"path" : ns(movie.string()),
                @"duration" : d[@"duration"] ?: @0,
                @"available" : @(fs::is_regular_file(movie))
            }];
        }
    }
    auto captured = media / "Video";
    auto manifestPath = captured / "manifest.json";
    if (fs::is_regular_file(manifestPath)) {
        auto manifest = read(manifestPath, true);
        NSArray *items = [manifest[@"sources"] isKindOfClass:NSArray.class] ? manifest[@"sources"] : @[];
        for (NSDictionary *item in items) {
            if (![item isKindOfClass:NSDictionary.class]) continue;
            NSString *relative = string(item[@"path"]);
            if (!relative.length) continue;
            Path movie = captured / utf(relative);
            NSString *type = string(item[@"type"]);
            NSString *label = [type isEqual:@"camera"] ? @"Camera capture" : [type isEqual:@"screen"] ? @"Screen capture" : @"Captured video";
            [sources addObject:@{
                @"id" : string(item[@"id"]).length ? string(item[@"id"]) : relative,
                @"label" : label,
                @"kind" : @"capture",
                @"path" : ns(movie.string()),
                @"duration" : item[@"mediaLast"] ?: @0,
                @"available" : @(fs::is_regular_file(movie) && ![item[@"incomplete"] boolValue]),
                @"firstHost" : item[@"firstHost"] ?: [NSNull null],
                @"lastHost" : item[@"lastHost"] ?: [NSNull null],
                @"mediaLast" : item[@"mediaLast"] ?: @0,
                @"boot" : string(manifest[@"clockBoot"])
            }];
        }
    }
    return sources;
}
NSDictionary *sourceById(const Path &root, Catalog &c, NSString *recordingId, NSString *sourceId) {
    for (NSDictionary *source in listSources(root, c, @{@"id" : recordingId}))
        if ([string(source[@"id"]) isEqual:sourceId]) return source;
    throw std::runtime_error("Video source is unavailable");
}
NSDictionary *previewFrame(const Path &root, Catalog &c, NSDictionary *a) {
    NSString *recordingId = string(a[@"recordingId"]).length ? string(a[@"recordingId"]) : string(a[@"id"]);
    NSString *sourceId = string(a[@"sourceId"]);
    auto source = sourceById(root, c, recordingId, sourceId);
    Path movie(utf(string(source[@"path"])));
    require(fs::is_regular_file(movie), "Video file is missing");
    int64_t requested = [a[@"timeValue"] respondsToSelector:@selector(longLongValue)] ? [a[@"timeValue"] longLongValue] : 0;
    int32_t timescale = [a[@"timescale"] respondsToSelector:@selector(intValue)] ? std::max(1, [a[@"timescale"] intValue]) : 1000;
    NSURL *url = [NSURL fileURLWithPath:ns(movie.string())];
    AVAsset *asset = [AVAsset assetWithURL:url];
    AVAssetImageGenerator *generator = [[AVAssetImageGenerator alloc] initWithAsset:asset];
    generator.appliesPreferredTrackTransform = YES;
    generator.requestedTimeToleranceBefore = kCMTimeZero;
    generator.requestedTimeToleranceAfter = kCMTimeZero;
    CMTime requestedTime = CMTimeMake(requested, timescale);
    CMTime actual = kCMTimeInvalid;
    NSError *error = nil;
    CGImageRef image = [generator copyCGImageAtTime:requestedTime actualTime:&actual error:&error];
    if (!image && error) {
        generator.requestedTimeToleranceBefore = CMTimeMake(1, 30);
        generator.requestedTimeToleranceAfter = CMTimeMake(1, 30);
        image = [generator copyCGImageAtTime:requestedTime actualTime:&actual error:&error];
    }
    require(image != nullptr, error.localizedDescription.UTF8String ?: "Could not decode video frame");
    NSMutableData *jpeg = [NSMutableData data];
    CGImageDestinationRef destination = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)jpeg, CFSTR("public.jpeg"), 1, nullptr);
    require(destination, "Could not encode frame preview");
    CGImageDestinationAddImage(destination, image, (__bridge CFDictionaryRef) @{
        (__bridge id)kCGImageDestinationLossyCompressionQuality : @0.82
    });
    bool ok = CGImageDestinationFinalize(destination);
    CFRelease(destination);
    CGImageRelease(image);
    require(ok, "Could not encode frame preview");
    NSString *token = ns(uuid());
    SketchPreviewToken *stored = [SketchPreviewToken new];
    stored.token = token;
    stored.sourceId = sourceId;
    stored.recordingId = recordingId;
    stored.requestedValue = requested;
    stored.actualValue = actual.value;
    stored.timescale = actual.timescale > 0 ? (int32_t)actual.timescale : timescale;
    stored.jpeg = jpeg;
    stored.created = NSDate.date;
    @synchronized(previewTokens()) { previewTokens()[token] = stored; }
    NSString *dataUrl = [@"data:image/jpeg;base64," stringByAppendingString:[jpeg base64EncodedStringWithOptions:0]];
    return @{
        @"previewToken" : token,
        @"requestId" : string(a[@"requestId"]),
        @"sourceId" : sourceId,
        @"requestedTimeValue" : @(requested),
        @"actualTimeValue" : @(stored.actualValue),
        @"timescale" : @(stored.timescale),
        @"previewDataUrl" : dataUrl
    };
}
NSDictionary *publishManagedSource(const Path &tape, NSString *recordingId, NSURL *picked, NSString *label) {
    auto media = tape / "Media" / "VideoSources-v1";
    fs::create_directories(media);
    NSString *identifier = ns(uuid());
    auto folder = media / utf(identifier);
    fs::create_directories(folder);
    NSString *basename = picked.lastPathComponent ?: @"video.mov";
    Path destination = folder / utf(basename);
    NSError *error = nil;
    require([[NSFileManager defaultManager] copyItemAtURL:picked toURL:[NSURL fileURLWithPath:ns(destination.string())] error:&error],
            error.localizedDescription.UTF8String ?: "Could not copy video into the recording");
    NSDictionary *meta = @{
        @"version" : @1,
        @"id" : identifier,
        @"recordingId" : recordingId,
        @"basename" : basename,
        @"mediaType" : @"video",
        @"label" : label ?: basename,
        @"createdUTC" : now()
    };
    durableWrite(folder / "source-v1.json", meta);
    return @{@"id" : identifier, @"path" : ns(destination.string()), @"label" : label ?: basename};
}
NSNumber *tapeFrameForLegacy(const Path &tape, NSDictionary *source, int64_t actualValue, int32_t timescale) {
    auto manifest = read(tape / "recording.json");
    NSString *clockBoot = string(manifest[@"clockBoot"]);
    NSString *boot = string(source[@"boot"]);
    if (!clockBoot.length || !boot.length || ![boot isEqual:clockBoot]) return nil;
    if (![source[@"firstHost"] respondsToSelector:@selector(doubleValue)] ||
        ![source[@"lastHost"] respondsToSelector:@selector(doubleValue)] ||
        ![source[@"mediaLast"] respondsToSelector:@selector(doubleValue)])
        return nil;
    double firstHost = [source[@"firstHost"] doubleValue];
    double lastHost = [source[@"lastHost"] doubleValue];
    double mediaLast = [source[@"mediaLast"] doubleValue];
    if (!(mediaLast > 0) || !(lastHost > firstHost)) return nil;
    double movieSeconds = double(actualValue) / double(std::max(1, timescale));
    if (movieSeconds < 0 || movieSeconds > mediaLast) return nil;
    double host = firstHost + (movieSeconds / mediaLast) * (lastHost - firstHost);
    auto mapPath = tape / "clock.map";
    if (!fs::is_regular_file(mapPath)) return nil;
    // clock.map lines: frame hostNs hostClock discontinuity priorEnd — approximate nearest host span.
    std::ifstream in(mapPath);
    int64_t bestFrame = -1;
    double bestDelta = 1e300;
    int64_t frame = 0;
    uint64_t hostNs = 0;
    int hostClock = 0, discontinuity = 0;
    int64_t prior = 0;
    while (in >> frame >> hostNs >> hostClock >> discontinuity >> prior) {
        double seconds = double(hostNs) / 1e9;
        double delta = std::abs(seconds - host);
        if (delta < bestDelta) {
            bestDelta = delta;
            bestFrame = frame;
        }
    }
    if (bestFrame < 0 || bestDelta > 0.25) return nil;
    return @(bestFrame);
}
NSDictionary *saveKeyframe(const Path &root, Catalog &c, NSDictionary *a) {
    NSString *token = string(a[@"previewToken"]);
    NSString *idempotency = string(a[@"idempotencyId"]);
    require(token.length > 0, "A settled preview token is required");
    SketchPreviewToken *preview = nil;
    @synchronized(previewTokens()) { preview = previewTokens()[token]; }
    require(preview != nil, "Preview expired; scrub again before saving");
    require([[NSDate date] timeIntervalSinceDate:preview.created] < 600, "Preview expired; scrub again before saving");
    auto tape = tapeForRecording(c, root, preview.recordingId);
    Lock lease(tape / ".library.lock");
    if (idempotency.length) {
        auto stamp = tape / "Media" / "KeyframeCommits-v1" / (utf(idempotency) + ".json");
        if (fs::is_regular_file(stamp)) return read(stamp);
    }
    auto source = sourceById(root, c, preview.recordingId, preview.sourceId);
    NSMutableDictionary *args = [@{
        @"target" : @{@"type" : @"recording", @"id" : preview.recordingId},
        @"path" : [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"SketchTape-keyframe-%@.jpg", ns(uuid())]],
        @"source" : @"video keyframe",
        @"originalFilename" : @"Keyframe.jpg",
        @"stripMetadata" : @YES
    } mutableCopy];
    require([preview.jpeg writeToFile:args[@"path"] atomically:YES], "Could not stage keyframe still");
    NSNumber *tapeFrame = nil;
    NSString *provenance = @"none";
    if ([string(source[@"kind"]) isEqual:@"legacy"]) {
        tapeFrame = tapeFrameForLegacy(tape, source, preview.actualValue, preview.timescale);
        provenance = tapeFrame ? @"legacy capture clock map estimated" : @"video timestamp only";
    } else {
        provenance = @"picked video timestamp only";
    }
    args[@"keyframeSource"] = @{
        @"recordingId" : preview.recordingId,
        @"videoAssetId" : preview.sourceId,
        @"requestedTimeValue" : @(preview.requestedValue),
        @"actualTimeValue" : @(preview.actualValue),
        @"timescale" : @(preview.timescale),
        @"tapeFrame" : tapeFrame ?: [NSNull null],
        @"timingProvenance" : provenance
    };
    NSDictionary *image = import(root, c, args);
    if (tapeFrame) {
        auto path = locate(root, c, image[@"id"]);
        NSMutableDictionary *d = [load(path) mutableCopy];
        NSMutableArray *links = [d[@"links"] mutableCopy] ?: [NSMutableArray array];
        if (links.count) {
            NSMutableDictionary *link = [links[0] mutableCopy];
            link[@"tapeFrame"] = tapeFrame;
            link[@"timingProvenance"] = provenance;
            links[0] = link;
            d[@"links"] = links;
            d[@"revision"] = @([d[@"revision"] longLongValue] + 1);
            d[@"updatedUTC"] = now();
            durableWrite(path, d);
            index(root, c, path, d);
            image = present(root, c, path, d);
        }
    }
    [[NSFileManager defaultManager] removeItemAtPath:args[@"path"] error:nil];
    @synchronized(previewTokens()) { [previewTokens() removeObjectForKey:token]; }
    NSDictionary *result = @{@"image" : image, @"indexingPending" : @NO};
    if (idempotency.length) {
        auto folder = tape / "Media" / "KeyframeCommits-v1";
        fs::create_directories(folder);
        durableWrite(folder / (utf(idempotency) + ".json"), result);
    }
    return result;
}
NSDictionary *handle(const Path &root, Catalog &c, NSString *op, NSDictionary *a) {
    if ([op isEqual:@"listVideoSources"]) return @{@"sources" : listSources(root, c, a)};
    if ([op isEqual:@"previewVideoFrame"]) return previewFrame(root, c, a);
    if ([op isEqual:@"saveVideoKeyframe"]) return saveKeyframe(root, c, a);
    if ([op isEqual:@"publishVideoSource"]) {
        NSString *recordingId = string(a[@"id"]);
        auto tape = tapeForRecording(c, root, recordingId);
        Lock lease(tape / ".library.lock");
        NSURL *url = [NSURL fileURLWithPath:string(a[@"path"])];
        require(url.isFileURL && fs::is_regular_file(Path(utf(url.path))), "Choose a readable video file");
        uint64_t size = fs::file_size(Path(utf(url.path)));
        require(size > 0 && size <= (4ull << 30), "Video exceeds the managed copy size limit");
        require(fs::space(tape).available > size + (512ull << 20), "Insufficient space for video copy and recording reserve");
        return publishManagedSource(tape, recordingId, url, string(a[@"label"]));
    }
    return nil;
}
} // namespace videoKeyframe
