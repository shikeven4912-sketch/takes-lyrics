#import <AppKit/AppKit.h>

int main()
{
    @autoreleasepool
    {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp activate];
        NSAlert* alert = [[NSAlert alloc] init];
        alert.messageText = @"Takes Lyrics";
        alert.informativeText = @"在 Logic Pro 的音频效果列表里选择 Takes Lyrics。";
        [alert addButtonWithTitle:@"好"];
        [alert runModal];
        [alert release];
    }
    return 0;
}
