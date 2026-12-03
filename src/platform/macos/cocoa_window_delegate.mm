#include "cocoa_window_delegate.h"

@implementation FnsWindowDelegate

- (BOOL)windowShouldClose:(NSWindow*)window {
    (void)window;
    if (self.force_close) {
        self.force_close = NO;
        return YES;
    }
    if (self.intercept && self.on_close_request != nil) {
        self.on_close_request();
        return NO;
    }
    return YES;
}

- (void)windowDidBecomeKey:(NSWindow*)window {
    (void)window;
    if (self.on_focus != nil) {
        self.on_focus();
    }
}

@end
