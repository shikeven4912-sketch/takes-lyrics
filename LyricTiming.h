#pragma once

#include <juce_core/juce_core.h>
#include <algorithm>
#include <iterator>
#include <regex>
#include <vector>

namespace takes
{
using namespace juce;

struct Syllable
{
    double start, end;
    String text;
};

struct Cue
{
    double start, end;
    String text;
    std::vector<Syllable> syllables = {};
    bool inferredEnd = false;
};

inline std::vector<Cue> parseWordTiming (const String& source)
{
    auto input = source.trimStart();
    if (input.startsWith ("<?xml") || input.startsWith ("<QrcInfos"))
    {
        if (input.containsIgnoreCase ("<!DOCTYPE"))
            return {};
        const auto xml = parseXML (input);
        const auto* info = xml != nullptr ? xml->getChildByName ("LyricInfo") : nullptr;
        const auto* original = info != nullptr ? info->getChildByName ("Lyric_1") : nullptr;
        if (original == nullptr)
            return {};
        input = original->getStringAttribute ("LyricContent");
    }

    static const std::regex lineTiming (R"(\[([0-9]{1,10}),([0-9]{1,10})\])");
    static const std::regex yrcTiming (R"(\(([0-9]{1,10}),([0-9]{1,10}),[0-9]{1,10}\))");
    static const std::regex qrcTiming (R"(\(([0-9]{1,10}),([0-9]{1,10})\))");
    const auto seconds = [] (const auto& match) { return std::stoll (match.str()) / 1000.0; };
    const auto text = [] (auto begin, auto end) { return String::fromUTF8 (std::string (begin, end).c_str()); };
    std::vector<Cue> cues;

    for (const auto& line : StringArray::fromLines (input))
    {
        const auto raw = line.trim().toStdString();
        std::smatch timing;
        if (! std::regex_search (raw.cbegin(), raw.cend(), timing, lineTiming,
                                 std::regex_constants::match_continuous))
            continue;

        const auto body = timing[0].second;
        std::smatch firstWord;
        const auto yrc = std::regex_search (body, raw.cend(), firstWord, yrcTiming,
                                            std::regex_constants::match_continuous);
        const auto& pattern = yrc ? yrcTiming : qrcTiming;
        const auto start = seconds (timing[1]);
        Cue cue { start, start + seconds (timing[2]), {} };
        auto cursor = body;
        for (auto entry = std::sregex_iterator (body, raw.cend(), pattern);
             entry != std::sregex_iterator(); ++entry)
        {
            const auto& word = *entry;
            auto next = std::next (entry);
            auto value = yrc ? text (word[0].second, next == std::sregex_iterator()
                                                     ? raw.cend() : (*next)[0].first)
                             : text (cursor, word[0].first);
            cursor = word[0].second;
            if (value.isEmpty())
                continue;
            const auto wordStart = seconds (word[1]);
            const auto wordEnd = wordStart + seconds (word[2]);
            cue.end = std::max (cue.end, wordEnd);
            cue.text += value;
            cue.syllables.push_back ({ wordStart, wordEnd, std::move (value) });
        }
        if (! yrc && ! cue.syllables.empty() && cursor != raw.cend())
        {
            auto suffix = text (cursor, raw.cend());
            cue.text += suffix;
            cue.syllables.back().text += suffix;
        }
        if (! cue.syllables.empty() && cue.text.trim().isNotEmpty() && cue.end > cue.start)
            cues.push_back (std::move (cue));
    }
    std::stable_sort (cues.begin(), cues.end(), [] (const Cue& a, const Cue& b) { return a.start < b.start; });
    return cues;
}
}
