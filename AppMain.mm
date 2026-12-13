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
        alert.informativeText = @"In Logic Pro, choose Keven Studio → Takes Lyrics from the Audio FX menu.\n\n在 Logic Pro 的音频效果列表中选择 Keven Studio → Takes Lyrics。";
        [alert addButtonWithTitle:@"OK"];
        [alert runModal];
        [alert release];
    }
    return 0;
}
