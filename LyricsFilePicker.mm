#import <AppKit/AppKit.h>
#include "LyricsFilePicker.h"
#include "UiLanguage.h"
#include <memory>

namespace takes
{
bool prefersEnglish()
{
    return [NSUserDefaults.standardUserDefaults boolForKey:@"TakesLyricsEnglishInterface"];
}

void saveLanguagePreference (bool english)
{
    [NSUserDefaults.standardUserDefaults setBool:english forKey:@"TakesLyricsEnglishInterface"];
}

void chooseLyricsFile (bool english, std::function<void (FilePickerResult, const juce::File&)> onSelection)
{
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    if (panel == nil)
    {
        onSelection (FilePickerResult::unavailable, {});
        return;
    }
    panel.title = english ? @"Import Timed Lyrics" : @"导入带时间戳的歌词";
    panel.canChooseFiles = YES;
    panel.canChooseDirectories = NO;
    panel.allowsMultipleSelection = NO;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    panel.allowedFileTypes = @[ @"lrc", @"srt", @"qrc", @"yrc" ];
#pragma clang diagnostic pop

    // The remote editor must stay responsive even if the host cannot present the panel.
    auto completed = std::make_shared<bool> (false);
    [panel beginWithCompletionHandler:^(NSModalResponse response)
    {
        if (std::exchange (*completed, true))
            return;
        if (response == NSModalResponseOK && panel.URL.path != nil)
            onSelection (FilePickerResult::selected, juce::File (juce::String::fromUTF8 (panel.URL.path.UTF8String)));
        else
            onSelection (FilePickerResult::cancelled, {});
    }];
    [panel orderFrontRegardless];
    dispatch_after (dispatch_time (DISPATCH_TIME_NOW, 3500 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^
    {
        if (*completed || panel.visible)
            return;
        *completed = true;
        [panel cancel:nil];
        onSelection (FilePickerResult::unavailable, {});
    });
}
}
