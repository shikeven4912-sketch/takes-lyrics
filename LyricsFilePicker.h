#pragma once

#include <juce_core/juce_core.h>
#include <functional>

namespace takes
{
enum class FilePickerResult { selected, cancelled, unavailable };
void chooseLyricsFile (bool english, std::function<void (FilePickerResult, const juce::File&)> onSelection);
}
