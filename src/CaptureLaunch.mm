#import <AppKit/AppKit.h>

bool launchSketchCaptureAgent() {
    @autoreleasepool {
        NSWorkspace *workspace = NSWorkspace.sharedWorkspace;
        NSString *identifier = @"local.sketchaudio.sketchtape.capture";
        if ([NSRunningApplication runningApplicationsWithBundleIdentifier:identifier].count)
            return true;
        NSURL *url = nil;
        for (NSString *path in @[@"~/Applications/Sketch Tape Capture.app", @"/Applications/Sketch Tape Capture.app"]) {
            auto expanded = path.stringByExpandingTildeInPath;
            if ([NSFileManager.defaultManager fileExistsAtPath:expanded] &&
                [[[NSBundle bundleWithPath:expanded] bundleIdentifier] isEqualToString:identifier]) {
                url = [NSURL fileURLWithPath:expanded];
                break;
            }
        }
        if (!url) url = [workspace URLForApplicationWithBundleIdentifier:identifier];
        if (!url) return false;
        auto config = [NSWorkspaceOpenConfiguration configuration];
        config.activates = NO;
        [workspace openApplicationAtURL:url configuration:config completionHandler:nil];
        return true;
    }
}
