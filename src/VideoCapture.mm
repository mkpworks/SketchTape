#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <CoreMedia/CoreMedia.h>
#import <ImageIO/ImageIO.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include "Features.h"
#include "MusicalMap.h"
#include "VideoCapture.h"
#include <dispatch/dispatch.h>

using sketch::CameraInfo;
using sketch::Feature;
using sketch::Frame;
using sketch::Path;
using sketch::PreviewFrame;
using sketch::VideoCapture;
using sketch::VideoCaptureStatus;
using sketch::VideoManifest;
using sketch::VideoManifestSource;
using sketch::VideoSetup;
using sketch::VideoSourceKind;
using sketch::bootIdentifier;
using sketch::hasFeature;
using sketch::hostNanos;
using sketch::inspect;
using sketch::loadVideoManifest;
using sketch::setupUsesCamera;
using sketch::setupUsesScreen;
using sketch::videoPackage;
using sketch::videoTimeForSample;
using sketch::writeVideoManifest;

namespace {
CMClockRef hostTimeClock() { return CMClockGetHostTimeClock(); }

int cappedDimension(int value, int resolution) {
    if (resolution <= 0)
        return value;
    return std::min(value, resolution);
}

NSDictionary *hevcSettings(int width, int height, double fps) {
    width = std::max(2, width - (width % 2));
    height = std::max(2, height - (height % 2));
    return @{
        AVVideoCodecKey : AVVideoCodecTypeHEVC,
        AVVideoWidthKey : @(width),
        AVVideoHeightKey : @(height),
        AVVideoCompressionPropertiesKey : @{
            AVVideoAverageBitRateKey : @(std::max(1'000'000, width * height * 4)),
            AVVideoExpectedSourceFrameRateKey : @(std::max(1.0, fps)),
            AVVideoMaxKeyFrameIntervalKey : @(std::max(1, int(std::lround(fps * 2))))
        }
    };
}

NSDictionary *h264Settings(int width, int height, double fps) {
    NSMutableDictionary *settings = [hevcSettings(width, height, fps) mutableCopy];
    settings[AVVideoCodecKey] = AVVideoCodecTypeH264;
    return settings;
}
} // namespace

@interface SketchRegionPicker : NSObject <NSWindowDelegate>
@property(nonatomic) NSPanel *panel;
@property(nonatomic) CGDirectDisplayID displayId;
@property(nonatomic) BOOL finished;
@property(nonatomic) BOOL accepted;
@property(nonatomic) NSRect normalized;
@property(nonatomic, copy) void (^completion)(BOOL accepted, NSRect normalized);
- (void)showOnDisplay:(CGDirectDisplayID)display
              initial:(NSRect)normalized
           completion:(void (^)(BOOL accepted, NSRect normalized))completion;
- (void)dismissWithoutSaving;
- (void)storeNormalized;
- (void)finish;
@end

@implementation SketchRegionPicker
- (void)showOnDisplay:(CGDirectDisplayID)display
              initial:(NSRect)normalized
           completion:(void (^)(BOOL accepted, NSRect normalized))completion {
    [self dismissWithoutSaving];
    self.displayId = display;
    self.finished = NO;
    self.accepted = NO;
    self.normalized = normalized;
    self.completion = completion;
    NSScreen *screen = nil;
    for (NSScreen *candidate in NSScreen.screens) {
        NSNumber *number = candidate.deviceDescription[@"NSScreenNumber"];
        if (number.unsignedIntValue == display) {
            screen = candidate;
            break;
        }
    }
    if (!screen)
        screen = NSScreen.mainScreen;
    NSRect bounds = screen.frame;
    NSRect frame = NSMakeRect(bounds.origin.x + normalized.origin.x * bounds.size.width,
                              bounds.origin.y + (1.0 - normalized.origin.y - normalized.size.height) * bounds.size.height,
                              normalized.size.width * bounds.size.width, normalized.size.height * bounds.size.height);
    NSPanel *panel = [[NSPanel alloc] initWithContentRect:frame
                                                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                          NSWindowStyleMaskResizable
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    panel.title = @"SketchTape capture area";
    panel.level = NSFloatingWindowLevel;
    panel.opaque = NO;
    panel.backgroundColor = NSColor.clearColor;
    [panel setReleasedWhenClosed:NO];
    panel.delegate = self;
    panel.minSize = NSMakeSize(160, 120);
    panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
    NSView *content = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, frame.size.width, frame.size.height)];
    content.wantsLayer = YES;
    content.layer.borderWidth = 3;
    content.layer.borderColor = NSColor.orangeColor.CGColor;
    content.layer.backgroundColor = [NSColor.orangeColor colorWithAlphaComponent:0.12].CGColor;
    NSButton *save = [NSButton buttonWithTitle:@"Save & Hide" target:self action:@selector(accept:)];
    save.frame = NSMakeRect(12, 10, 110, 28);
    [content addSubview:save];
    NSButton *cancel = [NSButton buttonWithTitle:@"Cancel" target:self action:@selector(cancel:)];
    cancel.frame = NSMakeRect(130, 10, 90, 28);
    [content addSubview:cancel];
    panel.contentView = content;
    self.panel = panel;
    [panel makeKeyAndOrderFront:nil];
}
- (void)accept:(id)sender {
    (void)sender;
    [self storeNormalized];
    self.accepted = YES;
    [self finish];
}
- (void)cancel:(id)sender {
    (void)sender;
    self.accepted = NO;
    [self finish];
}
- (void)windowWillClose:(NSNotification *)notification {
    (void)notification;
    if (!self.finished) {
        self.accepted = NO;
        [self finish];
    }
}
- (void)dismissWithoutSaving {
    if (self.finished && self.panel == nil) {
        self.completion = nil;
        return;
    }
    self.accepted = NO;
    [self finish];
}
- (void)finish {
    if (self.finished)
        return;
    self.finished = YES;
    void (^done)(BOOL, NSRect) = self.completion;
    self.completion = nil;
    [self.panel orderOut:nil];
    self.panel.delegate = nil;
    self.panel = nil;
    if (done)
        done(self.accepted, self.normalized);
}
- (void)storeNormalized {
    NSScreen *screen = self.panel.screen ?: NSScreen.mainScreen;
    NSRect bounds = screen.frame;
    NSRect frame = self.panel.frame;
    NSRect intersection = NSIntersectionRect(bounds, frame);
    if (NSIsEmptyRect(intersection))
        return;
    self.normalized = NSMakeRect((intersection.origin.x - bounds.origin.x) / bounds.size.width,
                                 (bounds.origin.y + bounds.size.height - NSMaxY(intersection)) / bounds.size.height,
                                 intersection.size.width / bounds.size.width,
                                 intersection.size.height / bounds.size.height);
}
@end

@interface SketchSampleWriter : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate, SCStreamOutput, SCStreamDelegate>
@property(nonatomic) dispatch_queue_t queue;
@property(nonatomic) AVAssetWriter *writer;
@property(nonatomic) AVAssetWriterInput *input;
@property(nonatomic) NSURL *url;
@property(nonatomic) NSString *codec;
@property(nonatomic) BOOL camera;
@property(nonatomic) BOOL paused;
@property(nonatomic) BOOL stopped;
@property(nonatomic) BOOL failed;
@property(nonatomic) NSString *failure;
@property(nonatomic) CMTime firstPTS;
@property(nonatomic) CMTime lastPTS;
@property(nonatomic) double firstHost;
@property(nonatomic) double lastHost;
@property(nonatomic) NSInteger width;
@property(nonatomic) NSInteger height;
@property(nonatomic) NSInteger frames;
@property(nonatomic) double requestedRate;
@property(nonatomic) CMClockRef deviceClock;
@property(nonatomic, copy) void (^onPreview)(NSData *);
@property(nonatomic) CFAbsoluteTime lastPreview;
- (instancetype)initWithURL:(NSURL *)url camera:(BOOL)camera rate:(double)rate;
- (void)finishWithCompletion:(void (^)(VideoManifestSource source))completion;
@end

@implementation SketchSampleWriter
- (instancetype)initWithURL:(NSURL *)url camera:(BOOL)camera rate:(double)rate {
    if ((self = [super init])) {
        _queue = dispatch_queue_create("local.sketchaudio.video.writer", DISPATCH_QUEUE_SERIAL);
        _url = url;
        _camera = camera;
        _requestedRate = rate;
        _firstPTS = kCMTimeInvalid;
        _lastPTS = kCMTimeInvalid;
        _firstHost = NAN;
        _lastHost = NAN;
    }
    return self;
}
- (double)hostForSample:(CMSampleBufferRef)sample {
    if (self.camera) {
        CMTime pts = CMSampleBufferGetPresentationTimeStamp(sample);
        if (self.deviceClock)
            return CMTimeGetSeconds(CMSyncConvertTime(pts, self.deviceClock, hostTimeClock()));
        return CMTimeGetSeconds(pts);
    }
    CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (attachments && CFArrayGetCount(attachments) > 0) {
        CFDictionaryRef dict = (CFDictionaryRef)CFArrayGetValueAtIndex(attachments, 0);
        const void *value = CFDictionaryGetValue(dict, (__bridge const void *)SCStreamFrameInfoDisplayTime);
        if (value) {
            uint64_t tick = 0;
            CFNumberGetValue((CFNumberRef)value, kCFNumberSInt64Type, &tick);
            if (tick > 0)
                return CMTimeGetSeconds(CMClockMakeHostTimeFromSystemUnits(tick));
        }
    }
    return CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sample));
}
- (BOOL)ensureWriter:(CVImageBufferRef)pixels {
    if (self.writer)
        return YES;
    NSError *error = nil;
    [[NSFileManager defaultManager] removeItemAtURL:self.url error:nil];
    self.writer = [[AVAssetWriter alloc] initWithURL:self.url fileType:AVFileTypeQuickTimeMovie error:&error];
    if (!self.writer) {
        self.failed = YES;
        self.failure = error.localizedDescription ?: @"Could not create video writer";
        return NO;
    }
    self.width = CVPixelBufferGetWidth(pixels);
    self.height = CVPixelBufferGetHeight(pixels);
    NSDictionary *settings = hevcSettings(int(self.width), int(self.height), self.requestedRate);
    if (![self.writer canApplyOutputSettings:settings forMediaType:AVMediaTypeVideo])
        settings = h264Settings(int(self.width), int(self.height), self.requestedRate);
    self.codec = [settings[AVVideoCodecKey] isEqual:AVVideoCodecTypeHEVC] ? @"hevc" : @"h264";
    self.input = [[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeVideo outputSettings:settings];
    self.input.expectsMediaDataInRealTime = YES;
    if (![self.writer canAddInput:self.input]) {
        self.failed = YES;
        self.failure = @"Video encoder unavailable";
        return NO;
    }
    [self.writer addInput:self.input];
    if (![self.writer startWriting]) {
        self.failed = YES;
        self.failure = self.writer.error.localizedDescription ?: @"Could not start video writer";
        return NO;
    }
    return YES;
}
- (void)consume:(CMSampleBufferRef)sample {
    if (self.stopped || self.failed || self.paused || !sample)
        return;
    CVImageBufferRef pixels = CMSampleBufferGetImageBuffer(sample);
    if (!pixels)
        return;
    CMTime pts = CMSampleBufferGetPresentationTimeStamp(sample);
    if (!CMTIME_IS_NUMERIC(pts))
        return;
    double host = [self hostForSample:sample];
    if (!std::isfinite(host))
        return;
    if (self.onPreview && CFAbsoluteTimeGetCurrent() - self.lastPreview > 0.25) {
        self.lastPreview = CFAbsoluteTimeGetCurrent();
        CIImage *image = [CIImage imageWithCVImageBuffer:pixels];
        CGFloat scale = std::min(1.0, 480.0 / image.extent.size.width);
        CIImage *scaled = [image imageByApplyingTransform:CGAffineTransformMakeScale(scale, scale)];
        static CIContext *context;
        static dispatch_once_t once;
        dispatch_once(&once, ^{ context = [CIContext context]; });
        NSData *jpeg = [context JPEGRepresentationOfImage:scaled colorSpace:CGColorSpaceCreateDeviceRGB() options:@{}];
        if (jpeg)
            self.onPreview(jpeg);
    }
    if (![self ensureWriter:pixels])
        return;
    if (!CMTIME_IS_VALID(self.firstPTS)) {
        [self.writer startSessionAtSourceTime:pts];
        self.firstPTS = pts;
        self.firstHost = host;
    }
    if (CMTIME_IS_VALID(self.lastPTS) && CMTIME_COMPARE_INLINE(pts, <=, self.lastPTS))
        return;
    if (!self.input.isReadyForMoreMediaData)
        return;
    if (![self.input appendSampleBuffer:sample]) {
        self.failed = YES;
        self.failure = self.writer.error.localizedDescription ?: @"Could not append video frame";
        return;
    }
    self.lastPTS = pts;
    self.lastHost = host;
    self.frames += 1;
}
- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer ofType:(SCStreamOutputType)type {
    (void)stream;
    if (type != SCStreamOutputTypeScreen)
        return;
    CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, false);
    if (!attachments || CFArrayGetCount(attachments) == 0)
        return;
    CFDictionaryRef dict = (CFDictionaryRef)CFArrayGetValueAtIndex(attachments, 0);
    const void *statusValue = CFDictionaryGetValue(dict, (__bridge const void *)SCStreamFrameInfoStatus);
    int status = 0;
    if (statusValue)
        CFNumberGetValue((CFNumberRef)statusValue, kCFNumberIntType, &status);
    if (status != SCFrameStatusComplete)
        return;
    [self consume:sampleBuffer];
}
- (void)stream:(SCStream *)stream didStopWithError:(NSError *)error {
    (void)stream;
    if (error) {
        self.failed = YES;
        self.failure = error.localizedDescription;
    }
}
- (void)captureOutput:(AVCaptureOutput *)output
    didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
           fromConnection:(AVCaptureConnection *)connection {
    (void)output;
    (void)connection;
    [self consume:sampleBuffer];
}
- (void)finishWithCompletion:(void (^)(VideoManifestSource source))completion {
    dispatch_async(self.queue, ^{
      self.stopped = YES;
      VideoManifestSource source{};
      source.path = self.url.lastPathComponent.UTF8String ?: "";
      source.codec = self.codec.UTF8String ?: "h264";
      source.width = int(self.width);
      source.height = int(self.height);
      source.requestedRate = self.requestedRate;
      source.observedRate = self.frames > 1 && CMTIME_IS_VALID(self.firstPTS) && CMTIME_IS_VALID(self.lastPTS)
                                ? double(self.frames - 1) /
                                      std::max(0.001, CMTimeGetSeconds(CMTimeSubtract(self.lastPTS, self.firstPTS)))
                                : 0;
      source.map.firstHost = self.firstHost;
      source.map.lastHost = self.lastHost;
      source.map.mediaLast = CMTIME_IS_VALID(self.firstPTS) && CMTIME_IS_VALID(self.lastPTS)
                                 ? CMTimeGetSeconds(CMTimeSubtract(self.lastPTS, self.firstPTS))
                                 : 0;
      if (!self.writer || self.frames == 0 || self.failed || !std::isfinite(self.firstHost)) {
          source.incomplete = true;
          source.status = "incomplete";
          if (completion)
              completion(source);
          return;
      }
      [self.input markAsFinished];
      [self.writer finishWritingWithCompletionHandler:^{
        VideoManifestSource finished = source;
        finished.incomplete = self.writer.status != AVAssetWriterStatusCompleted;
        finished.status = finished.incomplete ? "incomplete" : "complete";
        if (completion)
            completion(finished);
      }];
    });
}
@end

struct VideoCapture::Impl {
    SketchSampleWriter *screenWriter = nil;
    SketchSampleWriter *cameraWriter = nil;
    SCStream *screenStream API_AVAILABLE(macos(12.3)) = nil;
    AVCaptureSession *cameraSession = nil;
    SketchRegionPicker *regionPicker = nil;
    Path tape;
    std::string recordingId;
    double sampleRate = 0;
    PreviewFrame live;
    mutable std::mutex previewMutex;
};

VideoCapture::VideoCapture() : impl(std::make_unique<Impl>()) {}
VideoCapture::~VideoCapture() {
    if (impl->regionPicker)
        [impl->regionPicker dismissWithoutSaving];
    impl->regionPicker = nil;
    stop();
}

void VideoCapture::setSetup(VideoSetup value) {
    std::lock_guard lock(mutex);
    setup_ = std::move(value);
    if (!setup_.enabled && status_ == VideoCaptureStatus::Ready)
        setStatus(VideoCaptureStatus::Off);
    else if (setup_.enabled && status_ == VideoCaptureStatus::Off)
        setStatus(VideoCaptureStatus::Ready);
}

VideoSetup VideoCapture::setup() const {
    std::lock_guard lock(mutex);
    return setup_;
}

std::string VideoCapture::statusText() const {
    switch (status_.load()) {
    case VideoCaptureStatus::Ready:
        return "Ready";
    case VideoCaptureStatus::Recording:
        return "Recording";
    case VideoCaptureStatus::Finalizing:
        return "Finalizing";
    case VideoCaptureStatus::Attention:
        return attention();
    case VideoCaptureStatus::Off:
    default:
        return "Off";
    }
}

std::string VideoCapture::attention() const {
    std::lock_guard lock(mutex);
    return attentionMessage;
}

void VideoCapture::setStatus(VideoCaptureStatus status, std::string message) {
    status_.store(status);
    std::lock_guard lock(mutex);
    attentionMessage = std::move(message);
}

void VideoCapture::cancelSelectCaptureArea() {
    auto dismiss = ^{
      if (impl->regionPicker) {
          [impl->regionPicker dismissWithoutSaving];
          impl->regionPicker = nil;
      }
    };
    if ([NSThread isMainThread])
        dismiss();
    else
        dispatch_async(dispatch_get_main_queue(), dismiss);
}

void VideoCapture::beginSelectCaptureArea(std::function<void(bool accepted)> completion) {
    auto current = setup();
    auto finish = [this, completion = std::move(completion)](bool accepted) {
        if (completion)
            completion(accepted);
    };
    auto present = ^{
      @autoreleasepool {
          if (impl->regionPicker)
              [impl->regionPicker dismissWithoutSaving];
          CGDirectDisplayID display = current.displayId ? CGDirectDisplayID(current.displayId) : CGMainDisplayID();
          NSRect normalized = NSMakeRect(current.regionX, current.regionY, current.regionW, current.regionH);
          SketchRegionPicker *picker = [SketchRegionPicker new];
          impl->regionPicker = picker;
          [picker showOnDisplay:display
                        initial:normalized
                     completion:^(BOOL accepted, NSRect rect) {
                       impl->regionPicker = nil;
                       if (accepted) {
                           std::lock_guard lock(mutex);
                           setup_.regionX = rect.origin.x;
                           setup_.regionY = rect.origin.y;
                           setup_.regionW = std::max(0.05, rect.size.width);
                           setup_.regionH = std::max(0.05, rect.size.height);
                           if (!setup_.displayId)
                               setup_.displayId = int64_t(CGMainDisplayID());
                       }
                       finish(accepted);
                     }];
      }
    };
    if ([NSThread isMainThread])
        present();
    else
        dispatch_async(dispatch_get_main_queue(), present);
}

std::vector<CameraInfo> VideoCapture::cameras() const {
    std::vector<CameraInfo> result;
    @autoreleasepool {
        NSArray<AVCaptureDevice *> *devices = nil;
        if (@available(macOS 14.0, *)) {
            AVCaptureDeviceDiscoverySession *session = [AVCaptureDeviceDiscoverySession
                discoverySessionWithDeviceTypes:@[
                    AVCaptureDeviceTypeBuiltInWideAngleCamera, AVCaptureDeviceTypeExternal, AVCaptureDeviceTypeContinuityCamera
                ]
                                      mediaType:AVMediaTypeVideo
                                       position:AVCaptureDevicePositionUnspecified];
            devices = session.devices;
        } else if (@available(macOS 10.15, *)) {
            AVCaptureDeviceDiscoverySession *session =
                [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:@[ AVCaptureDeviceTypeBuiltInWideAngleCamera ]
                                                                       mediaType:AVMediaTypeVideo
                                                                        position:AVCaptureDevicePositionUnspecified];
            devices = session.devices;
        }
        for (AVCaptureDevice *device in devices) {
            CameraInfo info;
            info.id = device.uniqueID.UTF8String ?: "";
            info.name = device.localizedName.UTF8String ?: "Camera";
            result.push_back(info);
        }
    }
    return result;
}

bool VideoCapture::requestPermissions(bool screen, bool camera) {
    __block bool ok = true;
    if (screen) {
        if (!CGPreflightScreenCaptureAccess())
            ok = CGRequestScreenCaptureAccess() && ok;
    }
    if (camera) {
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        __block BOOL granted = NO;
        [AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo
                                 completionHandler:^(BOOL allowed) {
                                   granted = allowed;
                                   dispatch_semaphore_signal(sem);
                                 }];
        dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
        ok = granted && ok;
    }
    return ok;
}

bool VideoCapture::start(const Path &tape, const std::string &recordingId, double sampleRate) {
    auto setup = this->setup();
    if (!setup.enabled || !hasFeature(Feature::VideoCapture)) {
        setStatus(VideoCaptureStatus::Off);
        return false;
    }
    if (!requestPermissions(setupUsesScreen(setup), setupUsesCamera(setup))) {
        setStatus(VideoCaptureStatus::Attention, "Allow camera or screen recording for Logic, then try again");
        return false;
    }
    stop();
    impl->tape = tape;
    impl->recordingId = recordingId;
    impl->sampleRate = sampleRate;
    const auto folder = videoPackage(tape);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) {
        setStatus(VideoCaptureStatus::Attention, "Could not create video folder");
        return false;
    }

    __block BOOL started = YES;
    __block NSString *errorMessage = nil;
    auto arm = ^{
      @autoreleasepool {
          auto pushPreview = ^(NSData *jpeg) {
            PreviewFrame frame;
            frame.jpeg.assign((const uint8_t *)jpeg.bytes, (const uint8_t *)jpeg.bytes + jpeg.length);
            std::lock_guard lock(impl->previewMutex);
            impl->live = std::move(frame);
          };

          if (setupUsesScreen(setup)) {
              if (@available(macOS 13.0, *)) {
                  dispatch_semaphore_t sem = dispatch_semaphore_create(0);
                  __block SCShareableContent *content = nil;
                  __block NSError *contentError = nil;
                  [SCShareableContent getShareableContentExcludingDesktopWindows:NO
                                                            onScreenWindowsOnly:YES
                                                              completionHandler:^(SCShareableContent *result, NSError *error) {
                                                                content = result;
                                                                contentError = error;
                                                                dispatch_semaphore_signal(sem);
                                                              }];
                  dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
                  if (!content) {
                      started = NO;
                      errorMessage = contentError.localizedDescription ?: @"Screen content unavailable";
                      return;
                  }
                  CGDirectDisplayID displayId = setup.displayId ? CGDirectDisplayID(setup.displayId) : CGMainDisplayID();
                  SCDisplay *display = nil;
                  for (SCDisplay *candidate in content.displays) {
                      if (candidate.displayID == displayId) {
                          display = candidate;
                          break;
                      }
                  }
                  if (!display)
                      display = content.displays.firstObject;
                  if (!display) {
                      started = NO;
                      errorMessage = @"No display is available for capture";
                      return;
                  }
                  SCContentFilter *filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
                  SCStreamConfiguration *config = [SCStreamConfiguration new];
                  config.queueDepth = 3;
                  config.showsCursor = YES;
                  config.capturesAudio = NO;
                  const double fps = std::max(1, setup.screenFps);
                  config.minimumFrameInterval = CMTimeMake(1, int32_t(fps));
                  int width = display.width;
                  int height = display.height;
                  CGRect sourceRect = CGRectMake(setup.regionX * display.width, setup.regionY * display.height,
                                                 setup.regionW * display.width, setup.regionH * display.height);
                  if (sourceRect.size.width > 2 && sourceRect.size.height > 2) {
                      config.sourceRect = sourceRect;
                      width = int(sourceRect.size.width);
                      height = int(sourceRect.size.height);
                  }
                  const int maxEdge = setup.resolution;
                  if (maxEdge > 0) {
                      const double scale = std::min(1.0, double(maxEdge) / std::max(width, height));
                      width = cappedDimension(int(width * scale), maxEdge);
                      height = cappedDimension(int(height * scale), maxEdge);
                  }
                  config.width = std::max(2u, (unsigned)width);
                  config.height = std::max(2u, (unsigned)height);
                  NSURL *url = [NSURL fileURLWithPath:@( (folder / "screen-1.mov").string().c_str() )];
                  SketchSampleWriter *writer = [[SketchSampleWriter alloc] initWithURL:url camera:NO rate:fps];
                  writer.onPreview = pushPreview;
                  SCStream *stream = [[SCStream alloc] initWithFilter:filter configuration:config delegate:writer];
                  NSError *addError = nil;
                  if (![stream addStreamOutput:writer type:SCStreamOutputTypeScreen sampleHandlerQueue:writer.queue
                                         error:&addError]) {
                      started = NO;
                      errorMessage = addError.localizedDescription ?: @"Could not start screen capture";
                      return;
                  }
                  dispatch_semaphore_t startSem = dispatch_semaphore_create(0);
                  __block NSError *startError = nil;
                  [stream startCaptureWithCompletionHandler:^(NSError *error) {
                    startError = error;
                    dispatch_semaphore_signal(startSem);
                  }];
                  dispatch_semaphore_wait(startSem, DISPATCH_TIME_FOREVER);
                  if (startError) {
                      started = NO;
                      errorMessage = startError.localizedDescription;
                      return;
                  }
                  impl->screenWriter = writer;
                  impl->screenStream = stream;
              } else {
                  started = NO;
                  errorMessage = @"Screen capture requires macOS 13 or later";
                  return;
              }
          }

          if (setupUsesCamera(setup)) {
              AVCaptureDevice *device = nil;
              if (!setup.cameraDeviceId.empty())
                  device = [AVCaptureDevice deviceWithUniqueID:@(setup.cameraDeviceId.c_str())];
              if (!device)
                  device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
              if (!device) {
                  started = NO;
                  errorMessage = @"No camera is available";
                  return;
              }
              NSError *error = nil;
              AVCaptureDeviceInput *input = [AVCaptureDeviceInput deviceInputWithDevice:device error:&error];
              if (!input) {
                  started = NO;
                  errorMessage = error.localizedDescription ?: @"Could not open camera";
                  return;
              }
              AVCaptureSession *session = [AVCaptureSession new];
              if ([session canSetSessionPreset:AVCaptureSessionPresetHigh])
                  session.sessionPreset = AVCaptureSessionPresetHigh;
              if (![session canAddInput:input]) {
                  started = NO;
                  errorMessage = @"Camera input unavailable";
                  return;
              }
              [session addInput:input];
              AVCaptureVideoDataOutput *output = [AVCaptureVideoDataOutput new];
              output.alwaysDiscardsLateVideoFrames = YES;
              NSURL *url = [NSURL fileURLWithPath:@( (folder / "camera-1.mov").string().c_str() )];
              SketchSampleWriter *writer =
                  [[SketchSampleWriter alloc] initWithURL:url camera:YES rate:std::max(1, setup.cameraFps)];
              writer.deviceClock = CMClockGetHostTimeClock();
              writer.onPreview = pushPreview;
              [output setSampleBufferDelegate:writer queue:writer.queue];
              if (![session canAddOutput:output]) {
                  started = NO;
                  errorMessage = @"Camera output unavailable";
                  return;
              }
              [session addOutput:output];
              [session startRunning];
              impl->cameraSession = session;
              impl->cameraWriter = writer;
          }
      }
    };
    if ([NSThread isMainThread])
        arm();
    else
        dispatch_sync(dispatch_get_main_queue(), arm);

    if (!started) {
        setStatus(VideoCaptureStatus::Attention, errorMessage.UTF8String ?: "Video capture failed");
        stop();
        return false;
    }
    setStatus(VideoCaptureStatus::Recording);
    return true;
}

void VideoCapture::setPaused(bool value) {
    if (impl->screenWriter)
        impl->screenWriter.paused = value;
    if (impl->cameraWriter)
        impl->cameraWriter.paused = value;
}

void VideoCapture::stop() {
    if (status_ == VideoCaptureStatus::Off && !impl->screenWriter && !impl->cameraWriter && !impl->screenStream &&
        !impl->cameraSession)
        return;
    setStatus(VideoCaptureStatus::Finalizing);
    Path tape = impl->tape;
    std::string recordingId = impl->recordingId;
    double sampleRate = impl->sampleRate;
    auto manifest = std::make_shared<VideoManifest>();
    manifest->version = 1;
    manifest->recordingId = recordingId;
    manifest->clockBoot = bootIdentifier();
    manifest->sampleRate = sampleRate;
    try {
        if (!tape.empty())
            manifest->sampleCount = inspect(tape).frames;
    } catch (...) {
    }
    manifest->status = "finalizing";

    SketchSampleWriter *screen = impl->screenWriter;
    SketchSampleWriter *camera = impl->cameraWriter;
    SCStream *stream = nil;
    if (@available(macOS 13.0, *))
        stream = impl->screenStream;
    AVCaptureSession *session = impl->cameraSession;

    impl->screenWriter = nil;
    impl->cameraWriter = nil;
    impl->screenStream = nil;
    impl->cameraSession = nil;

    dispatch_group_t group = dispatch_group_create();
    auto finishWriter = ^(SketchSampleWriter *writer, NSString *type, NSString *identifier) {
      if (!writer)
          return;
      dispatch_group_enter(group);
      [writer finishWithCompletion:^(VideoManifestSource source) {
        source.type = type.UTF8String ?: "";
        source.id = identifier.UTF8String ?: "";
        if (source.path.empty())
            source.path = writer.url.lastPathComponent.UTF8String ?: "";
        manifest->sources.push_back(source);
        dispatch_group_leave(group);
      }];
    };

    if (@available(macOS 13.0, *)) {
        if (stream) {
            dispatch_group_enter(group);
            [stream stopCaptureWithCompletionHandler:^(NSError *error) {
              (void)error;
              dispatch_group_leave(group);
            }];
        }
    }
    if (session)
        [session stopRunning];

    finishWriter(screen, @"screen", @"screen-1");
    finishWriter(camera, @"camera", @"camera-1");

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
      dispatch_group_wait(group, DISPATCH_TIME_FOREVER);
      bool incomplete = false;
      for (const auto &source : manifest->sources)
          incomplete = incomplete || source.incomplete;
      manifest->status = incomplete ? "incomplete" : "complete";
      if (!tape.empty())
          writeVideoManifest(tape, *manifest);
      setStatus(incomplete ? VideoCaptureStatus::Attention
                           : (this->setup().enabled ? VideoCaptureStatus::Ready : VideoCaptureStatus::Off),
                incomplete ? "Video finished with missing media" : "");
    });
}

void VideoCapture::panicStop() { stop(); }

bool VideoCapture::hasPackage(const Path &tape) const {
    VideoManifest manifest;
    return loadVideoManifest(tape, manifest) && !manifest.sources.empty();
}

PreviewFrame VideoCapture::livePreview() const {
    std::lock_guard lock(impl->previewMutex);
    return impl->live;
}

bool VideoCapture::loadPreview(const Path &tape, Frame sample, PreviewFrame &out) const {
    VideoManifest manifest;
    if (!loadVideoManifest(tape, manifest) || manifest.sources.empty())
        return false;
    const VideoManifestSource *source = nullptr;
    for (const auto &candidate : manifest.sources) {
        if (candidate.incomplete)
            continue;
        if (!source || candidate.type == "camera")
            source = &candidate;
    }
    if (!source)
        return false;
    auto media = videoTimeForSample(tape, source->map, sample);
    double seconds = media.value_or(0);
    if (seconds < 0)
        seconds = 0;
    @autoreleasepool {
        NSURL *url = [NSURL fileURLWithPath:@( (videoPackage(tape) / source->path).string().c_str() )];
        if (![[NSFileManager defaultManager] fileExistsAtPath:url.path])
            return false;
        AVAsset *asset = [AVAsset assetWithURL:url];
        AVAssetImageGenerator *generator = [[AVAssetImageGenerator alloc] initWithAsset:asset];
        generator.appliesPreferredTrackTransform = YES;
        generator.requestedTimeToleranceBefore = CMTimeMake(1, 30);
        generator.requestedTimeToleranceAfter = CMTimeMake(1, 30);
        CMTime requested = CMTimeMakeWithSeconds(seconds, 600);
        CMTime actual = kCMTimeInvalid;
        NSError *error = nil;
        CGImageRef image = [generator copyCGImageAtTime:requested actualTime:&actual error:&error];
        if (!image)
            return false;
        NSMutableData *jpeg = [NSMutableData data];
        CGImageDestinationRef destination =
            CGImageDestinationCreateWithData((__bridge CFMutableDataRef)jpeg, CFSTR("public.jpeg"), 1, nullptr);
        if (!destination) {
            CGImageRelease(image);
            return false;
        }
        CGImageDestinationAddImage(destination, image, (__bridge CFDictionaryRef) @{
            (__bridge id)kCGImageDestinationLossyCompressionQuality : @0.82
        });
        bool ok = CGImageDestinationFinalize(destination);
        CFRelease(destination);
        out.width = int(CGImageGetWidth(image));
        out.height = int(CGImageGetHeight(image));
        CGImageRelease(image);
        if (!ok)
            return false;
        out.jpeg.assign((const uint8_t *)jpeg.bytes, (const uint8_t *)jpeg.bytes + jpeg.length);
        out.tapeFrame = sample;
        out.mediaSeconds = CMTimeGetSeconds(actual);
        return true;
    }
}
