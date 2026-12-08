/* macOS window for "Melee + Brawl check".
 *   clang -O2 -fobjc-arc -framework Cocoa main_mac.m -o multidisc-check
 */
#import <Cocoa/Cocoa.h>
#include "report.h"

@interface Delegate : NSObject <NSApplicationDelegate>
@end
@implementation Delegate
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return YES; }
@end

int main(int argc, char **argv) {
  @autoreleasepool {
    char report[REPORT_MAX];
    build_report(argc, argv, report, sizeof report);
    fprintf(stderr, "%s", report);
    NSApplication *app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];
    Delegate *delegate = [Delegate new];
    app.delegate = delegate;
    NSRect frame = NSMakeRect(0, 0, 900, 560);
    NSWindow *win = [[NSWindow alloc] initWithContentRect:frame
                                                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    win.title = @"Melee + Brawl check";
    win.backgroundColor = NSColor.blackColor;
    NSTextField *label = [NSTextField wrappingLabelWithString:[NSString stringWithUTF8String:report]];
    label.font = [NSFont systemFontOfSize:20];
    label.textColor = [NSColor colorWithWhite:0.93 alpha:1];
    label.frame = NSInsetRect(frame, 32, 32);
    label.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [win.contentView addSubview:label];
    [win center];
    [win makeKeyAndOrderFront:nil];
    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown
                                          handler:^NSEvent *(NSEvent *e) {
                                            if (e.keyCode == 53) { [app terminate:nil]; return nil; } /* Escape */
                                            return e;
                                          }];
    [app activateIgnoringOtherApps:YES];
    [app run];
  }
  return 0;
}
