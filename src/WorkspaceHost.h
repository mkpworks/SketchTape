#pragma once
#ifdef __OBJC__
#import <AppKit/AppKit.h>
@class SketchWorkspaceView;
#endif

#ifdef __cplusplus
extern "C" {
#endif

char *sketch_catalog_path(const char *root);
void sketch_catalog_path_free(char *);

/// Opaque NSView* helpers for the C++ AU editor (JUCE NSViewComponent).
typedef void *SketchWorkspaceHandle;
SketchWorkspaceHandle sketch_workspace_create(void);
void sketch_workspace_destroy(SketchWorkspaceHandle);
void sketch_workspace_load(SketchWorkspaceHandle);
void sketch_workspace_set_context(SketchWorkspaceHandle, const char *root, const char *recordingId,
                                  const char *visualId, const char *capabilitiesJSON);
int sketch_workspace_flush(SketchWorkspaceHandle);
void sketch_workspace_set_close_handler(SketchWorkspaceHandle, void (*handler)(void *), void *context);
/// Called on the main thread. Return a malloc'd JSON object string or NULL and fill errorOut (caller frees both).
typedef char *(*SketchWorkspaceActionFn)(void *context, const char *action, const char *argumentsJSON, char **errorOut);
void sketch_workspace_set_action_handler(SketchWorkspaceHandle, SketchWorkspaceActionFn handler, void *context);
void *sketch_workspace_nsview(SketchWorkspaceHandle);

/// Installs a local key-down monitor so a shortcut recorder can see Return, arrows, and other
/// system keys. The callback runs on the main thread and returns 1 to consume the event.
/// Modifier bits: 1 command, 2 shift, 4 option, 8 control.
typedef int (*SketchKeyCaptureFn)(void *context, int keyCode, int modifiers, unsigned text);
void *sketch_key_capture_begin(SketchKeyCaptureFn function, void *context);
void sketch_key_capture_end(void *token);

#ifdef __OBJC__
/// Shared WKWebView workspace used by the AU and SketchTape Library.
@interface SketchWorkspaceView : NSView
- (instancetype)initWithFrame:(NSRect)frame;
- (void)loadWorkspace;
- (void)setLibraryRoot:(NSString *)root
          recordingId:(NSString *)recordingId
            visualId:(NSString *)visualId
              anchor:(NSDictionary *)anchor
         capabilities:(NSDictionary *)capabilities;
- (void)clearContext;
- (BOOL)flushPendingEdits:(NSError *__autoreleasing *)error;
- (NSView *)webView;
@property (nonatomic, copy) void (^hostActionHandler)(NSString *action, NSDictionary *arguments, void (^reply)(id, NSString *));
@property (nonatomic, copy) void (^closeHandler)(void);
@property (nonatomic, readonly) NSUInteger contextGeneration;
@property (nonatomic, copy, readonly) NSString *libraryRoot;
@property (nonatomic, copy, readonly) NSString *recordingId;
@property (nonatomic, copy, readonly) NSString *visualId;
@end
#endif

#ifdef __cplusplus
}
#endif
