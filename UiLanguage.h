#pragma once

#include <juce_core/juce_core.h>

namespace takes
{
struct UiText
{
    const char* chinese = "";
    const char* english = "";

    juce::String in (bool useEnglish) const
    {
        return juce::String::fromUTF8 (useEnglish ? english : chinese);
    }
};

bool prefersEnglish();
void saveLanguagePreference (bool english);
}
