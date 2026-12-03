#import "WorkspaceHost.h"
#import <CommonCrypto/CommonDigest.h>
#import <WebKit/WebKit.h>
#include "Library.h"
#include <cstring>
#include <string>

namespace {
NSURL *webRootURL() {
    NSBundle *bundle = [NSBundle bundleForClass:SketchWorkspaceView.class];
    NSURL *resources = bundle.resourceURL;
    if (!resources) resources = NSBundle.mainBundle.resourceURL;
    return [resources URLByAppendingPathComponent:@"Web" isDirectory:YES];
}
NSString *catalogPathForRoot(NSString *root) {
    NSURL *url = [NSURL fileURLWithPath:root isDirectory:YES].URLByStandardizingPath;
    NSData *data = [url.path dataUsingEncoding:NSUTF8StringEncoding];
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(data.bytes, (CC_LONG)data.length, digest);
    NSMutableString *hex = [NSMutableString stringWithCapacity:CC_SHA256_DIGEST_LENGTH * 2];
    for (int i = 0; i < CC_SHA256_DIGEST_LENGTH; ++i)
        [hex appendFormat:@"%02x", digest[i]];
    NSURL *support = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory
                                                          inDomains:NSUserDomainMask].firstObject;
    return [[[support URLByAppendingPathComponent:@"Sketch Tape/Catalogs" isDirectory:YES]
        URLByAppendingPathComponent:[hex stringByAppendingString:@".sqlite"]] path];
}
NSDictionary *decodeJSON(NSString *json) {
    NSData *data = [json dataUsingEncoding:NSUTF8StringEncoding];
    id object = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    return [object isKindOfClass:NSDictionary.class] ? object : nil;
}
NSString *encodeJSON(id object) {
    NSData *data = [NSJSONSerialization dataWithJSONObject:object options:0 error:nil];
    return data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : nil;
}
} // namespace

char *sketch_catalog_path(const char *root) {
    @autoreleasepool {
        if (!root) return nullptr;
        return strdup(catalogPathForRoot(@(root)).UTF8String);
    }
}
void sketch_catalog_path_free(char *s) { free(s); }

@interface SketchWorkspaceView () <WKScriptMessageHandlerWithReply, WKNavigationDelegate, WKURLSchemeHandler>
@property (nonatomic, strong) WKWebView *browser;
@property (nonatomic, copy) NSString *libraryRoot;
@property (nonatomic, copy) NSString *recordingId;
@property (nonatomic, copy) NSString *visualId;
@property (nonatomic, copy) NSDictionary *anchor;
@property (nonatomic, copy) NSDictionary *capabilities;
@property (nonatomic, assign) NSUInteger contextGeneration;
@property (nonatomic, strong) dispatch_queue_t worker;
@property (nonatomic, strong) NSMutableSet<NSValue *> *schemeTasks;
@property (nonatomic, copy) NSURL *indexURL;
@end

@implementation SketchWorkspaceView
- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    if (!self) return self;
    _worker = dispatch_queue_create("local.sketchaudio.workspace", DISPATCH_QUEUE_SERIAL);
    _schemeTasks = [NSMutableSet set];
    _capabilities = @{};
    _contextGeneration = 1;
    WKWebViewConfiguration *configuration = [[WKWebViewConfiguration alloc] init];
    [configuration.userContentController addScriptMessageHandlerWithReply:self contentWorld:WKContentWorld.pageWorld
                                                                     name:@"library"];
    [configuration setURLSchemeHandler:self forURLScheme:@"sketch-image"];
    _browser = [[WKWebView alloc] initWithFrame:self.bounds configuration:configuration];
    _browser.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    _browser.navigationDelegate = self;
    [self addSubview:_browser];
    return self;
}
- (void)dealloc {
    [_browser.configuration.userContentController removeScriptMessageHandlerForName:@"library"];
    [_schemeTasks removeAllObjects];
}
- (NSView *)webView { return _browser; }
- (void)loadWorkspace {
    NSURL *root = webRootURL();
    _indexURL = [root URLByAppendingPathComponent:@"index.html"];
    [_browser loadFileURL:_indexURL allowingReadAccessToURL:root];
}
- (void)setLibraryRoot:(NSString *)root
           recordingId:(NSString *)recordingId
             visualId:(NSString *)visualId
               anchor:(NSDictionary *)anchor
          capabilities:(NSDictionary *)capabilities {
    NSString *nextRoot = root ?: @"";
    NSString *nextRecording = recordingId ?: @"";
    NSString *nextVisual = visualId ?: @"";
    const BOOL changed = ![(_libraryRoot ?: @"") isEqualToString:nextRoot] ||
                         ![(_recordingId ?: @"") isEqualToString:nextRecording] ||
                         ![(_visualId ?: @"") isEqualToString:nextVisual];
    _libraryRoot = [nextRoot copy];
    _recordingId = [nextRecording copy];
    _visualId = [nextVisual copy];
    _anchor = [anchor copy] ?: @{};
    _capabilities = [capabilities copy] ?: @{};
    if (changed)
        _contextGeneration += 1;
    [self pushEditorContext];
}
- (void)pushEditorContext {
    NSString *script = [NSString stringWithFormat:
        @"window.applyEditorContext && window.applyEditorContext(%@)",
        encodeJSON([self editorContextDictionary]) ?: @"{}"];
    [_browser evaluateJavaScript:script completionHandler:nil];
}
- (void)clearContext {
    [self setLibraryRoot:_libraryRoot recordingId:@"" visualId:@"" anchor:@{} capabilities:_capabilities];
}
- (NSDictionary *)editorContextDictionary {
    return @{
        @"generation" : @(_contextGeneration),
        @"root" : _libraryRoot ?: @"",
        @"recordingId" : _recordingId ?: @"",
        @"visualId" : _visualId ?: @"",
        @"anchor" : _anchor ?: @{},
        @"capabilities" : _capabilities ?: @{},
        @"route" : @"editor"
    };
}
- (BOOL)flushPendingEdits:(NSError *__autoreleasing *)error {
    __block BOOL ok = YES;
    __block NSError *flushError = nil;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [_browser callAsyncJavaScript:@"await (window.flushAnnotations ? window.flushAnnotations() : Promise.resolve())"
                        arguments:@{}
                            inFrame:nil
                    inContentWorld:WKContentWorld.pageWorld
                 completionHandler:^(id, NSError *jsError) {
                     if (jsError) {
                         ok = NO;
                         flushError = jsError;
                     }
                     dispatch_semaphore_signal(done);
                 }];
    dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, (int64_t)5 * NSEC_PER_SEC));
    if (!ok && error) *error = flushError;
    return ok;
}
- (NSDictionary *)nativeRequest:(NSString *)operation arguments:(NSDictionary *)arguments error:(NSError **)error {
    if (!_libraryRoot.length) {
        if (error)
            *error = [NSError errorWithDomain:@"SketchWorkspace" code:1
                                    userInfo:@{NSLocalizedDescriptionKey : @"Library root is not set"}];
        return nil;
    }
    NSString *catalog = catalogPathForRoot(_libraryRoot);
    NSDictionary *body = @{@"version" : @1, @"operation" : operation, @"arguments" : arguments ?: @{}};
    NSString *json = encodeJSON(body);
    char *result = sketch_library_request(_libraryRoot.UTF8String, catalog.UTF8String, json.UTF8String);
    if (!result) {
        if (error)
            *error = [NSError errorWithDomain:@"SketchWorkspace" code:2
                                    userInfo:@{NSLocalizedDescriptionKey : @"Library service unavailable"}];
        return nil;
    }
    NSString *response = @(result);
    sketch_library_free(result);
    NSDictionary *parsed = decodeJSON(response);
    if (!parsed) {
        if (error)
            *error = [NSError errorWithDomain:@"SketchWorkspace" code:3
                                    userInfo:@{NSLocalizedDescriptionKey : @"Invalid library response"}];
        return nil;
    }
    if ([parsed[@"error"] isKindOfClass:NSString.class]) {
        if (error)
            *error = [NSError errorWithDomain:@"SketchWorkspace" code:4
                                    userInfo:@{NSLocalizedDescriptionKey : parsed[@"error"]}];
        return nil;
    }
    return parsed;
}
- (void)webView:(WKWebView *)webView didFinishNavigation:(WKNavigation *)navigation {
    (void)webView;
    (void)navigation;
    if (_libraryRoot.length)
        [self pushEditorContext];
}
- (void)webView:(WKWebView *)webView
    decidePolicyForNavigationAction:(WKNavigationAction *)action
                    decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler {
    NSURL *url = action.request.URL.URLByStandardizingPath;
    decisionHandler([url isEqual:_indexURL.URLByStandardizingPath] ? WKNavigationActionPolicyAllow
                                                                   : WKNavigationActionPolicyCancel);
}
- (void)userContentController:(WKUserContentController *)controller
      didReceiveScriptMessage:(WKScriptMessage *)message
                 replyHandler:(void (^)(id, NSString *))replyHandler {
    if (!message.frameInfo.mainFrame ||
        ![message.frameInfo.request.URL.URLByStandardizingPath isEqual:_indexURL.URLByStandardizingPath] ||
        ![message.body isKindOfClass:NSDictionary.class]) {
        replyHandler(nil, @"Invalid library request");
        return;
    }
    NSDictionary *body = message.body;
    if ([body[@"version"] intValue] != 1 || ![body[@"operation"] isKindOfClass:NSString.class]) {
        replyHandler(nil, @"Invalid library request");
        return;
    }
    NSString *operation = body[@"operation"];
    NSDictionary *arguments = [body[@"arguments"] isKindOfClass:NSDictionary.class] ? body[@"arguments"] : @{};
    if ([operation isEqual:@"editorContext"]) {
        replyHandler([self editorContextDictionary], nil);
        return;
    }
    if ([operation isEqual:@"editorClose"]) {
        if (self.closeHandler) self.closeHandler();
        replyHandler(@{@"closed" : @YES}, nil);
        return;
    }
    if ([operation isEqual:@"editorHostAction"]) {
        NSString *action = [arguments[@"action"] isKindOfClass:NSString.class] ? arguments[@"action"] : @"";
        if (self.hostActionHandler)
            self.hostActionHandler(action, arguments, replyHandler);
        else
            replyHandler(nil, @"Host action unavailable");
        return;
    }
    static NSSet *allowed = [NSSet setWithArray:@[
        @"loadEditor", @"saveRecordingFields", @"saveVisualFields", @"listVideoSources", @"previewVideoFrame",
        @"saveVideoKeyframe", @"searchLibrary", @"listImages", @"getImage", @"updateImageMetadata", @"linkImage",
        @"unlinkImage", @"deleteImage", @"imageStorageStatistics", @"listMusicPlaylists", @"exportCollectionToMusic",
        @"createJob", @"getJobs", @"cancelJob", @"executeJob", @"refresh", @"rebuild", @"listRecordings",
        @"getRecording", @"getWaveform", @"updateRecordingMetadata", @"getMarkers", @"placeMarker", @"stepMarker",
        @"listProjects", @"saveProject",
        @"listCollections", @"saveCollection", @"deleteCollection", @"getStorageStatistics", @"archiveLossless",
        @"exportAAC", @"play", @"revealInFinder", @"exportWave", @"enrollRecording", @"context", @"getImageCanvas",
        @"saveImageCanvas"
    ]];
    if ([operation isEqual:@"context"]) {
        replyHandler(@{
            @"root" : _libraryRoot ?: @"",
            @"projectId" : @"",
            @"recordingId" : _recordingId ?: @"",
            @"attachmentContext" : _anchor ?: @{},
            @"visualId" : _visualId ?: @"",
            @"generation" : @(_contextGeneration),
            @"route" : @"editor"
        }, nil);
        return;
    }
    if (![allowed containsObject:operation]) {
        replyHandler(nil, @"Unsupported operation");
        return;
    }
    if ([arguments[@"generation"] respondsToSelector:@selector(unsignedIntegerValue)] &&
        [arguments[@"generation"] unsignedIntegerValue] != _contextGeneration &&
        [@[ @"saveRecordingFields", @"saveVisualFields", @"saveVideoKeyframe", @"loadEditor" ]
            containsObject:operation]) {
        replyHandler(nil, @"Editor context changed; reload before continuing");
        return;
    }
    NSString *nativeOperation = operation;
    if ([operation isEqual:@"play"]) nativeOperation = @"getPlaybackAsset";
    if ([operation isEqual:@"revealInFinder"]) nativeOperation = @"getRevealAsset";
    if ([operation isEqual:@"saveRecordingFields"]) nativeOperation = @"updateRecordingMetadata";
    if ([operation isEqual:@"saveVisualFields"]) nativeOperation = @"updateImageMetadata";
    NSMutableDictionary *nativeArgs = [arguments mutableCopy] ?: [NSMutableDictionary dictionary];
    if ([operation isEqual:@"saveRecordingFields"] || [operation isEqual:@"loadEditor"] ||
        [operation isEqual:@"getRecording"] || [operation isEqual:@"getMarkers"] ||
        [operation isEqual:@"getWaveform"] || [operation isEqual:@"updateRecordingMetadata"] ||
        [operation isEqual:@"placeMarker"] || [operation isEqual:@"stepMarker"]) {
        if (!nativeArgs[@"id"] && _recordingId.length) nativeArgs[@"id"] = _recordingId;
    }
    NSString *op = nativeOperation;
    NSDictionary *args = nativeArgs;
    NSUInteger generation = _contextGeneration;
    dispatch_async(_worker, ^{
        NSError *error = nil;
        NSDictionary *response = nil;
        @try {
            if ([operation isEqual:@"loadEditor"]) {
                NSMutableDictionary *editor = [NSMutableDictionary dictionary];
                NSDictionary *recording = [self nativeRequest:@"getRecording" arguments:@{@"id" : args[@"id"] ?: @""}
                                                        error:&error];
                if (error) {
                    dispatch_async(dispatch_get_main_queue(), ^{ replyHandler(nil, error.localizedDescription); });
                    return;
                }
                editor[@"recording"] = recording[@"recording"];
                NSDictionary *markers = [self nativeRequest:@"getMarkers" arguments:@{@"id" : args[@"id"] ?: @""}
                                                      error:&error];
                if (!error) {
                    editor[@"markers"] = markers[@"markers"] ?: @[];
                    editor[@"ideas"] = markers[@"ideas"] ?: @[];
                }
                NSMutableDictionary *imageArgs = [@{
                    @"recordingId" : args[@"id"] ?: @"",
                    @"relatedRecording" : @YES,
                    @"offset" : args[@"offset"] ?: @0
                } mutableCopy];
                if (args[@"query"]) imageArgs[@"query"] = args[@"query"];
                NSDictionary *images = [self nativeRequest:@"listImages" arguments:imageArgs error:&error];
                editor[@"visuals"] = images[@"images"] ?: @[];
                editor[@"indexingPending"] = @NO;
                if ([args[@"visualId"] isKindOfClass:NSString.class] && [args[@"visualId"] length]) {
                    NSError *visualError = nil;
                    NSDictionary *focused = [self nativeRequest:@"getImage" arguments:@{@"id" : args[@"visualId"]}
                                                          error:&visualError];
                    if (!visualError) editor[@"focusedVisual"] = focused[@"image"];
                }
                editor[@"generation"] = @(generation);
                response = editor;
            } else {
                response = [self nativeRequest:op arguments:args error:&error];
            }
        } @catch (NSException *exception) {
            error = [NSError errorWithDomain:@"SketchWorkspace" code:5
                                    userInfo:@{NSLocalizedDescriptionKey : exception.reason ?: @"Native failure"}];
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            if (generation != self.contextGeneration &&
                [@[ @"saveRecordingFields", @"saveVisualFields", @"saveVideoKeyframe", @"loadEditor" ]
                    containsObject:operation]) {
                replyHandler(nil, @"Editor context changed; reload before continuing");
                return;
            }
            if (error) replyHandler(nil, error.localizedDescription);
            else replyHandler(response, nil);
        });
    });
}
- (void)webView:(WKWebView *)webView startURLSchemeTask:(id<WKURLSchemeTask>)urlSchemeTask {
    NSValue *key = [NSValue valueWithNonretainedObject:urlSchemeTask];
    [_schemeTasks addObject:key];
    NSURL *url = urlSchemeTask.request.URL;
    NSArray *parts = url.pathComponents;
    if (![url.host isEqual:@"image"] || parts.count != 3 ||
        ![[NSUUID alloc] initWithUUIDString:parts[1]] ||
        ![@[ @"thumbnail", @"small", @"display" ] containsObject:parts[2]]) {
        [_schemeTasks removeObject:key];
        [urlSchemeTask didFailWithError:[NSError errorWithDomain:@"SketchWorkspace" code:6
                                                       userInfo:@{NSLocalizedDescriptionKey : @"Invalid image URL"}]];
        return;
    }
    NSString *imageId = parts[1];
    NSString *variant = parts[2];
    dispatch_async(_worker, ^{
        NSError *error = nil;
        NSDictionary *response = [self nativeRequest:@"imageFile"
                                           arguments:@{@"id" : imageId, @"variant" : variant}
                                               error:&error];
        NSData *data = nil;
        NSString *mime = response[@"mime"];
        if (!error && [response[@"path"] isKindOfClass:NSString.class])
            data = [NSData dataWithContentsOfFile:response[@"path"] options:NSDataReadingMappedIfSafe error:&error];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (![self.schemeTasks containsObject:key]) return;
            [self.schemeTasks removeObject:key];
            if (error || !data) {
                [urlSchemeTask didFailWithError:error ?: [NSError errorWithDomain:@"SketchWorkspace" code:7
                    userInfo:@{NSLocalizedDescriptionKey : @"Image unavailable"}]];
                return;
            }
            [urlSchemeTask didReceiveResponse:[[NSURLResponse alloc] initWithURL:url MIMEType:mime
                                                           expectedContentLength:(NSInteger)data.length
                                                                textEncodingName:nil]];
            [urlSchemeTask didReceiveData:data];
            [urlSchemeTask didFinish];
        });
    });
}
- (void)webView:(WKWebView *)webView stopURLSchemeTask:(id<WKURLSchemeTask>)urlSchemeTask {
    [_schemeTasks removeObject:[NSValue valueWithNonretainedObject:urlSchemeTask]];
}
@end

SketchWorkspaceHandle sketch_workspace_create(void) {
    @autoreleasepool {
        SketchWorkspaceView *view = [[SketchWorkspaceView alloc] initWithFrame:NSMakeRect(0, 0, 800, 600)];
        return (__bridge_retained void *)view;
    }
}
void sketch_workspace_destroy(SketchWorkspaceHandle handle) {
    if (!handle) return;
    @autoreleasepool {
        SketchWorkspaceView *view = (__bridge_transfer SketchWorkspaceView *)handle;
        view.closeHandler = nil;
        view.hostActionHandler = nil;
        (void)view;
    }
}
void sketch_workspace_load(SketchWorkspaceHandle handle) {
    if (!handle) return;
    @autoreleasepool { [(__bridge SketchWorkspaceView *)handle loadWorkspace]; }
}
void sketch_workspace_set_context(SketchWorkspaceHandle handle, const char *root, const char *recordingId,
                                  const char *visualId, const char *capabilitiesJSON) {
    if (!handle) return;
    @autoreleasepool {
        NSDictionary *capabilities = @{};
        if (capabilitiesJSON) {
            NSData *data = [NSData dataWithBytes:capabilitiesJSON length:strlen(capabilitiesJSON)];
            id object = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
            if ([object isKindOfClass:NSDictionary.class]) capabilities = object;
        }
        [(__bridge SketchWorkspaceView *)handle setLibraryRoot:root ? @(root) : @""
                                                   recordingId:recordingId ? @(recordingId) : @""
                                                     visualId:visualId ? @(visualId) : @""
                                                       anchor:@{}
                                                  capabilities:capabilities];
    }
}
int sketch_workspace_flush(SketchWorkspaceHandle handle) {
    if (!handle) return 1;
    @autoreleasepool {
        NSError *error = nil;
        return [(__bridge SketchWorkspaceView *)handle flushPendingEdits:&error] ? 1 : 0;
    }
}
void sketch_workspace_set_close_handler(SketchWorkspaceHandle handle, void (*handler)(void *), void *context) {
    if (!handle) return;
    @autoreleasepool {
        SketchWorkspaceView *view = (__bridge SketchWorkspaceView *)handle;
        if (!handler) {
            view.closeHandler = nil;
            return;
        }
        view.closeHandler = ^{ handler(context); };
    }
}
void sketch_workspace_set_action_handler(SketchWorkspaceHandle handle, SketchWorkspaceActionFn handler, void *context) {
    if (!handle) return;
    @autoreleasepool {
        SketchWorkspaceView *view = (__bridge SketchWorkspaceView *)handle;
        if (!handler) {
            view.hostActionHandler = nil;
            return;
        }
        view.hostActionHandler = ^(NSString *action, NSDictionary *arguments, void (^reply)(id, NSString *)) {
            NSString *json = encodeJSON(arguments) ?: @"{}";
            char *errorOut = nullptr;
            char *response = handler(context, action.UTF8String, json.UTF8String, &errorOut);
            if (errorOut) {
                reply(nil, @(errorOut));
                free(errorOut);
            } else if (response) {
                NSDictionary *parsed = decodeJSON(@(response));
                reply(parsed ?: @{}, nil);
                free(response);
            } else {
                reply(@{}, nil);
            }
        };
    }
}
void *sketch_workspace_nsview(SketchWorkspaceHandle handle) {
    return handle;
}

@interface SketchKeyCapture : NSObject
@property (nonatomic, strong) id monitor;
@property (nonatomic, assign) SketchKeyCaptureFn function;
@property (nonatomic, assign) void *context;
@end
@implementation SketchKeyCapture
@end

static int sketchCapturedKeyCode(NSEvent *event) {
    NSString *chars = event.charactersIgnoringModifiers;
    if (chars.length == 0)
        return 0;
    unichar key = [chars characterAtIndex:0];
    if (key == 0x19)
        key = '\t';
    else if (key == 0x03)
        key = '\r';
    else if (key >= 'a' && key <= 'z')
        key = (unichar)(key - 'a' + 'A');
    return (int)key;
}

void *sketch_key_capture_begin(SketchKeyCaptureFn function, void *context) {
    SketchKeyCapture *capture = [SketchKeyCapture new];
    capture.function = function;
    capture.context = context;
    __weak SketchKeyCapture *weakCapture = capture;
    capture.monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown
                                                             handler:^NSEvent *(NSEvent *event) {
                                                                 SketchKeyCapture *strong = weakCapture;
                                                                 if (strong == nil || strong.function == nullptr)
                                                                     return event;
                                                                 const int keyCode = sketchCapturedKeyCode(event);
                                                                 if (keyCode == 0)
                                                                     return event;
                                                                 NSEventModifierFlags flags = event.modifierFlags;
                                                                 int modifiers = 0;
                                                                 if (flags & NSEventModifierFlagCommand)
                                                                     modifiers |= 1;
                                                                 if (flags & NSEventModifierFlagShift)
                                                                     modifiers |= 2;
                                                                 if (flags & NSEventModifierFlagOption)
                                                                     modifiers |= 4;
                                                                 if (flags & NSEventModifierFlagControl)
                                                                     modifiers |= 8;
                                                                 NSString *typed = event.characters;
                                                                 unsigned text = typed.length ? [typed characterAtIndex:0] : 0;
                                                                 if (keyCode >= 0xF700)
                                                                     text = 0;
                                                                 return strong.function(strong.context, keyCode, modifiers, text) ? nil : event;
                                                             }];
    return (__bridge_retained void *)capture;
}
void sketch_key_capture_end(void *token) {
    if (!token)
        return;
    SketchKeyCapture *capture = (__bridge_transfer SketchKeyCapture *)token;
    if (capture.monitor)
        [NSEvent removeMonitor:capture.monitor];
    capture.monitor = nil;
    capture.function = nullptr;
    capture.context = nullptr;
}
