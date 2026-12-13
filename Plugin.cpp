#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <regex>
#include <optional>
#include "LyricTiming.h"
#include "LyricsSearchPanel.h"
#include "LyricsFilePicker.h"
#include "UiLanguage.h"
#if TAKES_LYRICS_SMPTE_DIAGNOSTICS
#include <CoreAudio/CoreAudioTypes.h>
#include <os/log.h>
#endif

namespace
{
using namespace juce;
using takes::Cue;
using takes::operator""_utf8;
constexpr int fileLimit = 2 * 1024 * 1024;
constexpr double noTime = -std::numeric_limits<double>::infinity();

std::vector<Cue> parse (const String& input, bool srt)
{
    if (! srt)
        if (auto timed = takes::parseWordTiming (input); ! timed.empty())
            return timed;

    static const std::regex lrcTag (R"(\[([0-9]{1,5}):([0-5]?[0-9])(?:[.:]([0-9]{1,3}))?\])");
    static const std::regex offsetTag (R"(^\[offset:\s*([+-]?[0-9]{1,9})\s*\]$)", std::regex::icase);
    static const std::regex srtTag (
        R"(^([0-9]{1,4}):([0-5][0-9]):([0-5][0-9])[,.]([0-9]{3})\s*-->\s*([0-9]{1,4}):([0-5][0-9]):([0-5][0-9])[,.]([0-9]{3})(?:\s.*)?$)");

    const auto lines = StringArray::fromLines (input);
    std::vector<Cue> cues;
    double offset = 0;
    for (int i = 0; i < lines.size(); ++i)
    {
        const auto line = lines[i].trim().toStdString();
        std::smatch match;
        if (srt)
        {
            if (! std::regex_match (line, match, srtTag))
                continue;

            const auto time = [&match] (int first)
            {
                return 3600.0 * std::stoi (match[first]) + 60.0 * std::stoi (match[first + 1])
                       + std::stoi (match[first + 2]) + 0.001 * std::stoi (match[first + 3]);
            };
            const auto start = time (1);
            const auto end = time (5);
            StringArray verse;
            while (i + 1 < lines.size() && lines[i + 1].trim().isNotEmpty())
                verse.add (lines[++i].trim());
            if (end > start && ! verse.isEmpty())
                cues.push_back ({ start, end, verse.joinIntoString ("\n") });
            continue;
        }

        if (std::regex_match (line, match, offsetTag))
        {
            offset = std::stoi (match[1]) / 1000.0;
            continue;
        }

        std::vector<double> starts;
        auto remaining = line.cbegin();
        while (std::regex_search (remaining, line.cend(), match, lrcTag, std::regex_constants::match_continuous))
        {
            auto seconds = 60.0 * std::stoi (match[1]) + std::stoi (match[2]);
            if (match[3].matched)
            {
                const auto fraction = match[3].str();
                constexpr double scales[] { 0, 0.1, 0.01, 0.001 };
                seconds += std::stoi (fraction) * scales[fraction.size()];
            }
            starts.push_back (seconds);
            remaining = match[0].second;
        }

        const auto text = String::fromUTF8 (line.data() + (remaining - line.cbegin()), int (line.cend() - remaining)).trim();
        for (auto seconds : starts)
            cues.push_back ({ seconds, std::numeric_limits<double>::infinity(), text, {}, true });
    }

    std::stable_sort (cues.begin(), cues.end(), [] (const Cue& a, const Cue& b) { return a.start < b.start; });
    if (srt)
        return cues;

    std::vector<Cue> merged;
    for (auto& cue : cues)
    {
        cue.start -= offset;
        if (merged.empty() || cue.start != merged.back().start)
        {
            if (! merged.empty())
                merged.back().end = cue.start;
            merged.push_back (std::move (cue));
        }
        else if (cue.text.isNotEmpty() && cue.text != merged.back().text)
        {
            if (merged.back().text.isNotEmpty())
                merged.back().text += "\n";
            merged.back().text += cue.text;
        }
    }
    return merged;
}

struct Lyrics
{
    String filename, source;
    std::vector<Cue> cues;
    std::optional<double> backingStart;
    int nudgeMs = 0;
    bool useBackingStart = false;

    double origin() const { return (useBackingStart ? backingStart.value_or (0) : 0) + nudgeMs / 1000.0; }
};

class Processor final : public AudioProcessor
{
public:
    Processor() : AudioProcessor (BusesProperties()
                                       .withInput ("Input", AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true)) {}

    bool isBusesLayoutSupported (const BusesLayout& layout) const override
    {
        const auto out = layout.getMainOutputChannelSet();
        return out == layout.getMainInputChannelSet() && ! out.isDisabled();
    }

    const String getName() const override { return "Takes Lyrics"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    const String getProgramName (int) override { return {}; }
    void setCurrentProgram (int) override {}
    void changeProgramName (int, const String&) override {}
    void prepareToPlay (double, int) override { position.store (noTime, std::memory_order_relaxed); }
    void releaseResources() override { position.store (noTime, std::memory_order_relaxed); }
    bool hasEditor() const override { return true; }
    AudioProcessorEditor* createEditor() override;

    void processBlock (juce::AudioBuffer<float>&, MidiBuffer&) override
    {
        double seconds = noTime;
        if (auto* playHead = getPlayHead())
            if (const auto current = playHead->getPosition())
                if (const auto time = current->getTimeInSeconds(); time && std::isfinite (*time))
                    seconds = *time;
        position.store (seconds, std::memory_order_relaxed);
        lastRender.store (Time::getMillisecondCounter(), std::memory_order_release);
    }

    void processBlockBypassed (juce::AudioBuffer<float>& audio, MidiBuffer& midi) override
    {
        processBlock (audio, midi);
    }

    void replace (Lyrics replacement)
    {
        const ScopedLock lock (stateLock);
        lyrics = std::make_shared<const Lyrics> (std::move (replacement));
    }

    std::shared_ptr<const Lyrics> snapshot() const
    {
        const ScopedLock lock (stateLock);
        return lyrics;
    }

    void setAlignment (bool useBacking, std::optional<double> backingStart, int nudgeMs)
    {
        const ScopedLock lock (stateLock);
        auto next = *lyrics;
        next.useBackingStart = useBacking;
        next.backingStart = backingStart;
        next.nudgeMs = jlimit (-60000, 60000, nudgeMs);
        lyrics = std::make_shared<const Lyrics> (std::move (next));
    }

    void updateTrackProperties (const TrackProperties& properties) override
    {
        const ScopedLock lock (stateLock);
        currentTrackName = properties.name.value_or (String());
    }

    String trackName() const
    {
        const ScopedLock lock (stateLock);
        return currentTrackName;
    }

    void getStateInformation (MemoryBlock& output) override
    {
        auto current = snapshot();
        XmlElement state ("TakesLyrics");
        state.setAttribute ("filename", current->filename);
        state.setAttribute ("useBackingStart", current->useBackingStart);
        if (current->backingStart)
            state.setAttribute ("backingStart", *current->backingStart);
        state.setAttribute ("nudgeMs", current->nudgeMs);
        state.createNewChildElement ("Lyrics")->addTextElement (current->source);
        copyXmlToBinary (state, output);
    }

    void setStateInformation (const void* data, int size) override
    {
        if (const auto state = getXmlFromBinary (data, size); state && state->hasTagName ("TakesLyrics"))
        {
            Lyrics next;
            next.filename = state->getStringAttribute ("filename");
            next.useBackingStart = state->getBoolAttribute ("useBackingStart");
            const auto start = state->getDoubleAttribute ("backingStart");
            if (state->hasAttribute ("backingStart") && std::isfinite (start))
                next.backingStart = start;
            next.nudgeMs = jlimit (-60000, 60000, state->getIntAttribute ("nudgeMs"));
            if (const auto* text = state->getChildByName ("Lyrics"))
                next.source = text->getAllSubText();
            next.cues = parse (next.source, next.filename.endsWithIgnoreCase (".srt"));
            replace (std::move (next));
        }
    }

    static_assert (std::atomic<double>::is_always_lock_free);
    std::atomic<double> position { noTime };
    std::atomic<uint32> lastRender { 0 };
#if TAKES_LYRICS_SMPTE_DIAGNOSTICS
    std::atomic<uint64_t> lastSmpte { 0 };
    std::atomic<uint64_t> validSmpteCount { 0 };
    std::atomic<uint64_t> rawRenderCount { 0 };
#endif

private:
    mutable CriticalSection stateLock;
    String currentTrackName;
    std::shared_ptr<const Lyrics> lyrics = std::make_shared<const Lyrics>();
};

Colour paper() { return Colour (0xfffaf3e6); }
Colour soft() { return Colour (0xffac9e8e); }

String clockText (double seconds)
{
    if (! std::isfinite (seconds) || std::abs (seconds) >= 1.0e9)
        return String::fromUTF8 ("—");
    const auto ms = static_cast<int64> (std::llround (std::abs (seconds) * 1000));
    return String (seconds < 0 ? String::fromUTF8 ("−") : "") + String (ms / 60000).paddedLeft ('0', 2)
        + ":" + String (ms / 1000 % 60).paddedLeft ('0', 2) + "." + String (ms % 1000).paddedLeft ('0', 3);
}

struct CuePosition
{
    int focus;
    int singing;
    int countdown = 0;
};

bool isLyricCredit (const String& text)
{
    const auto name = text.upToFirstOccurrenceOf (":", false, false)
                          .upToFirstOccurrenceOf ("："_utf8, false, false).trim();
    static const StringArray roles { "作词"_utf8, "作曲"_utf8, "词"_utf8, "曲"_utf8,
                                    "编曲"_utf8, "制作人"_utf8, "演唱"_utf8 };
    return name.length() < text.length() && roles.contains (name);
}

constexpr double entranceSilence = 1.0;
constexpr double countdownDuration = 3.0;
constexpr double entranceLeadIn = entranceSilence + countdownDuration;

int entranceCountdown (double time, double gapStart, double entrance)
{
    const auto countdownEnd = entrance - entranceSilence;
    if (gapStart > entrance - entranceLeadIn || ! std::isfinite (time)
        || time < entrance - entranceLeadIn || time >= countdownEnd)
        return 0;
    if (time < countdownEnd - 2.0)
        return 3;
    return time < countdownEnd - 1.0 ? 2 : 1;
}

double cueProgress (const Cue& cue, double time)
{
    // An untimed ending in LRC still needs a finite length for the highlight.
    const auto end = std::isfinite (cue.end) ? cue.end : cue.start + 4.0;
    return jlimit (0.0, 1.0, (time - cue.start) / (end - cue.start));
}

class LyricsView
{
public:
    bool scroll (float distance)
    {
        if (focus < 0 || rows.empty() || height == 0 || distance == 0)
            return false;

        auto position = browsing.value_or (RowPosition { focus, anchorTop (focus)
            + animationOffset (Time::getMillisecondCounterHiRes()) });
        position.y += distance;
        clampBrowsePosition (position);
        browsing = position;
        return true;
    }

    bool isBrowsing() const { return browsing.has_value(); }
    void followPlayback()
    {
        browsing.reset();
        focus = -1;
    }

    void draw (Graphics& g, Rectangle<int> area, std::shared_ptr<const Lyrics> song, double time)
    {
        if (lyrics != song)
        {
            if (lyrics == nullptr || lyrics->filename != song->filename || lyrics->source != song->source)
                browsing.reset();
            lyrics = std::move (song);
            rows.clear();
            for (const auto& cue : lyrics->cues)
                if (cue.text.isNotEmpty())
                    rows.push_back (&cue);
            invalidateLayout();
        }

        if (rows.empty() || area.isEmpty())
            return;

        if (width != area.getWidth() || height != area.getHeight())
        {
            width = area.getWidth();
            height = area.getHeight();
            edgeMask = Image (Image::ARGB, 2, height, true);
            for (int y = 0; y < height; ++y)
            {
                const auto opacity = jlimit (0.0f, 1.0f, std::min (float (y) / 20.0f, float (height - y) / 34.0f));
                for (int x = 0; x < edgeMask.getWidth(); ++x)
                    edgeMask.setPixelAt (x, y, Colours::white.withAlpha (opacity));
            }
            invalidateLayout();
        }
        if (layouts.size() > 64)
            layouts.clear();

        const auto position = findPosition (time);
        const auto targetY = anchorTop (position.focus);
        const auto now = Time::getMillisecondCounterHiRes();
        if (focus != position.focus)
        {
            if (focus >= 0 && std::abs (focus - position.focus) == 1)
            {
                const auto step = position.focus > focus ? rowHeight (focus) : -rowHeight (position.focus);
                displacement = anchorTop (focus) + step + animationOffset (now) - targetY;
                animationStarted = now;
            }
            else
            {
                displacement = 0;
                animationStarted = 0;
            }
            focus = position.focus;
        }

        if (browsing)
            clampBrowsePosition (*browsing);
        const auto view = browsing.value_or (RowPosition { focus, targetY + animationOffset (now) });
        int first = view.index;
        float y = view.y;
        while (first > 0 && y > 0)
            y -= rowHeight (--first);

        Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (area);
        g.reduceClipRegion (edgeMask, AffineTransform::scale (float (width) / float (edgeMask.getWidth()), 1.0f)
                                         .translated (float (area.getX()), float (area.getY())));
        for (int i = first; i < int (rows.size()) && y < float (height); ++i)
        {
            const auto& layout = row (i);
            const Rectangle<float> bounds (float (area.getX() + horizontalPad), float (area.getY()) + y,
                                          float (width - 2 * horizontalPad), layout.text.getHeight());
            if (i == position.focus && position.countdown > 0 && ! browsing)
            {
                const auto diameter = fontSize() * 0.24f;
                const auto dotY = bounds.getY() - rowGap() * 0.84f;
                g.setColour (highlight());
                for (int dot = 0; dot < position.countdown; ++dot)
                    g.fillEllipse (bounds.getX() + float (dot) * diameter * 2.15f, dotY, diameter, diameter);
            }
            if (i == position.singing)
                drawSinging (g, layout, bounds, i, time);
            else
                layout.text.draw (g, bounds);
            y += layout.text.getHeight() + rowGap();
        }

    }

    bool animating() const
    {
        return ! browsing && std::abs (animationOffset (Time::getMillisecondCounterHiRes())) > 0;
    }
    static Colour background() { return Colour (0xff201c2b); }
    static Colour highlight() { return Colour (0xffffd793); }

private:
    struct ShapedRow
    {
        TextLayout text;
        std::vector<std::vector<Rectangle<float>>> syllableBounds;
    };

    struct RowPosition
    {
        int index;
        float y;
    };

    void clampBrowsePosition (RowPosition& position)
    {
        constexpr float padding = 17.0f;
        const auto last = int (rows.size()) - 1;
        while (position.index < last)
        {
            const auto nextY = position.y + rowHeight (position.index);
            if (nextY > 0)
                break;
            position.y = nextY;
            ++position.index;
        }

        // If the last line would end above the lower inset, fill the space from earlier lines.
        const auto bottom = float (height) - padding;
        float end = position.y;
        for (int i = position.index; i <= last && end < bottom; ++i)
        {
            end += row (i).text.getHeight();
            if (i == last)
                position.y += std::max (0.0f, bottom - end);
            end += rowGap();
        }
        while (position.index > 0 && position.y > 0)
            position.y -= rowHeight (--position.index);
        if (position.index == 0)
            position.y = std::min (position.y, padding);
    }

    CuePosition findPosition (double time) const
    {
        const auto upcoming = std::upper_bound (rows.begin(), rows.end(), time,
            [] (double t, const Cue* cue) { return t < cue->start; });
        if (upcoming != rows.end() && ! isLyricCredit ((*upcoming)->text))
        {
            const auto entrance = (*upcoming)->start;
            if (std::isfinite (time) && time >= entrance - entranceLeadIn)
            {
                double gapStart = 0.0;
                for (auto earlier = upcoming; earlier != rows.begin();)
                {
                    const auto& cue = **--earlier;
                    if (isLyricCredit (cue.text))
                        continue;
                    gapStart = cue.end;
                    // A plain LRC line often ends at the next start. Infer a gap only on long intervals.
                    if (cue.inferredEnd && gapStart == entrance && entrance - cue.start >= 10.0)
                        gapStart = cue.start + 5.0;
                    break;
                }
                if (gapStart <= entrance - entranceLeadIn)
                    return { int (upcoming - rows.begin()), -1, entranceCountdown (time, gapStart, entrance) };
            }
        }
        for (auto candidate = upcoming; candidate != rows.begin();)
        {
            --candidate;
            if (time < (*candidate)->end)
            {
                const auto index = int (candidate - rows.begin());
                return { index, index };
            }
        }
        return { std::min (int (upcoming - rows.begin()), int (rows.size()) - 1), -1 };
    }

    void invalidateLayout()
    {
        layouts.clear();
        focus = -1;
        highlightedIndex = -1;
        displacement = 0;
    }

    float fontSize() const { return jlimit (22.0f, 40.0f, float (width) * 0.047f); }
    float rowGap() const { return fontSize() * 0.42f; }

    const ShapedRow& row (int index)
    {
        auto [entry, inserted] = layouts.try_emplace (index);
        if (inserted)
        {
            auto& shaped = entry->second;
            const auto& cue = *rows[size_t (index)];
            const auto regular = Colour (0xffaaa3bd);
            const auto font = FontOptions (fontSize(), Font::bold);
            AttributedString text;
            text.setJustification (Justification::topLeft);
            text.setWordWrap (AttributedString::WordWrap::byWord);
            if (cue.syllables.empty())
                text.append (cue.text, font, regular);
            else
                for (size_t i = 0; i < cue.syllables.size(); ++i)
                    text.append (cue.syllables[i].text, font, Colour (0xff000000u | uint32 (i + 1)));
            shaped.text.createLayout (text, float (std::max (1, width - 2 * horizontalPad)));

            // Attributed colours identify timed runs through shaping, including across wrapped lines.
            shaped.syllableBounds.resize (cue.syllables.size());
            if (! shaped.syllableBounds.empty())
                for (const auto& line : shaped.text)
                    for (auto* run : line.runs)
                    {
                        const auto id = run->colour.getARGB() & 0x00ffffffu;
                        const auto range = run->getRunBoundsX() + line.lineOrigin.x;
                        const auto vertical = line.getLineBoundsY();
                        if (id > 0 && id <= shaped.syllableBounds.size() && ! range.isEmpty())
                            shaped.syllableBounds[id - 1].emplace_back (range.getStart(), vertical.getStart(),
                                                                       range.getLength(), vertical.getLength());
                        run->colour = regular;
                    }
        }
        return entry->second;
    }

    float rowHeight (int index) { return row (index).text.getHeight() + rowGap(); }

    float anchorTop (int index)
    {
        const float desired = std::max (12.0f, float (height) * 0.38f - row (index).text.getHeight() * 0.5f);
        float available = 17.0f;
        for (int i = index - 1; i >= 0 && available < desired; --i)
            available += rowHeight (i);
        return std::min (desired, available);
    }

    float animationOffset (double now) const
    {
        const auto remaining = jlimit (0.0, 1.0, 1.0 - (now - animationStarted) / 270.0);
        return displacement * float (remaining * remaining * remaining);
    }

    void drawSinging (Graphics& g, const ShapedRow& layout, Rectangle<float> bounds, int index, double time)
    {
        if (highlightedIndex != index)
        {
            pending = layout.text;
            lit = layout.text;
            for (const auto& line : pending)
                for (auto* run : line.runs)
                    run->colour = Colour (0xffe1cdd0);
            for (const auto& line : lit)
                for (auto* run : line.runs)
                    run->colour = highlight();
            highlightedIndex = index;
        }

        pending.draw (g, bounds);
        RectangleList<int> litArea;
        const auto add = [&] (Rectangle<float> fragment, float& remaining)
        {
            const auto width = fragment.getWidth();
            if (remaining > 0 && width > 0)
            {
                fragment = fragment.withWidth (std::min (remaining, width))
                                   .translated (bounds.getX(), bounds.getY());
                litArea.add (fragment.getSmallestIntegerContainer());
            }
            remaining -= width;
        };

        const auto& cue = *rows[size_t (index)];
        if (cue.syllables.empty())
        {
            float width = 0;
            for (const auto& line : lit)
                width += line.getLineBounds().getWidth();
            auto remaining = width * float (cueProgress (cue, time));
            for (const auto& line : lit)
                add (line.getLineBounds(), remaining);
        }
        else
        {
            for (size_t i = 0; i < cue.syllables.size(); ++i)
            {
                const auto& syllable = cue.syllables[i];
                if (time < syllable.start)
                    continue;
                const auto progress = time >= syllable.end ? 1.0
                                    : (time - syllable.start) / (syllable.end - syllable.start);
                const auto& fragments = layout.syllableBounds[i];
                float width = 0;
                for (const auto& fragment : fragments)
                    width += fragment.getWidth();
                auto remaining = width * float (progress);
                for (const auto& fragment : fragments)
                    add (fragment, remaining);
            }
        }

        Graphics::ScopedSaveState state (g);
        if (! litArea.isEmpty() && g.reduceClipRegion (litArea))
            lit.draw (g, bounds);
    }

    static constexpr int horizontalPad = 23;
    std::shared_ptr<const Lyrics> lyrics;
    std::vector<const Cue*> rows;
    std::map<int, ShapedRow> layouts;
    TextLayout pending, lit;
    Image edgeMask;
    int width = 0, height = 0, focus = -1, highlightedIndex = -1;
    std::optional<RowPosition> browsing;
    float displacement = 0.0f;
    double animationStarted = 0.0;
};

class ButtonStyle final : public LookAndFeel_V4
{
public:
    ButtonStyle()
    {
        setColour (TextEditor::backgroundColourId, Colour (0x54312a45));
        setColour (TextEditor::textColourId, paper());
        setColour (TextEditor::highlightColourId, Colour (0xff654d6e));
        setColour (TextEditor::highlightedTextColourId, paper());
        setColour (CaretComponent::caretColourId, LyricsView::highlight());
        setColour (ComboBox::backgroundColourId, Colour (0x54312a45));
        setColour (ComboBox::textColourId, paper());
        setColour (ComboBox::outlineColourId, Colour (0x437e7194));
        setColour (ComboBox::arrowColourId, soft());
        setColour (PopupMenu::backgroundColourId, Colour (0xff342b45));
        setColour (PopupMenu::textColourId, paper());
        setColour (PopupMenu::highlightedBackgroundColourId, Colour (0xff664f6a));
        setColour (PopupMenu::highlightedTextColourId, paper());
    }

    PopupMenu::Options getOptionsForComboBoxPopupMenu (ComboBox& box, Label& label) override
    {
        // Logic's floating AU editor can cover a separate popup window.
        return LookAndFeel_V4::getOptionsForComboBoxPopupMenu (box, label)
            .withParentComponent (box.findParentComponentOfClass<AudioProcessorEditor>());
    }

    void fillTextEditorBackground (Graphics& g, int width, int height, TextEditor& editor) override
    {
        g.setColour (editor.findColour (TextEditor::backgroundColourId));
        g.fillRoundedRectangle (0.5f, 0.5f, float (width) - 1, float (height) - 1, 8.0f);
    }

    void drawTextEditorOutline (Graphics& g, int width, int height, TextEditor& editor) override
    {
        const auto focused = editor.hasKeyboardFocus (true);
        g.setColour (focused ? Colour (0x9bd3aec9) : Colour (0x437e7194));
        g.drawRoundedRectangle (0.5f, 0.5f, float (width) - 1, float (height) - 1, 8.0f, 1.0f);
    }

    void drawButtonBackground (Graphics& g, Button& button, const Colour& colour,
                               bool hovered, bool pressed) override
    {
        const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
        const auto strength = button.isEnabled() ? 1.0f : 0.40f;
        const auto face = colour.withMultipliedAlpha (strength);
        const auto top = face.brighter (pressed ? 0.18f : hovered ? 0.85f : 0.48f);
        g.setGradientFill (ColourGradient (top, 0, 0, face, 0, bounds.getBottom(), false));
        g.fillRoundedRectangle (bounds, 9);
        g.setColour (Colours::white.withAlpha ((hovered ? 0.30f : 0.16f) * strength));
        g.drawRoundedRectangle (bounds, 9, 1);
    }
};

void drawLyricBackdrop (Graphics& g, Rectangle<float> bounds, double seconds)
{
    Path panel;
    panel.addRoundedRectangle (bounds, 18);
    const auto phase = std::isfinite (seconds) ? float (std::sin (seconds * 0.10)) : 0.0f;
    const auto upper = bounds.getRelativePoint (0.11f + phase * 0.05f, 0.1f);
    const auto lower = bounds.getRelativePoint (0.92f - phase * 0.04f, 0.83f);
    g.setColour (LyricsView::background());
    g.fillPath (panel);
    g.setGradientFill (ColourGradient (Colour (0xff523349), upper,
                                       Colour (0x00523349), upper.translated (bounds.getWidth() * 0.83f, 0), true));
    g.fillPath (panel);
    g.setGradientFill (ColourGradient (Colour (0xff302f56), lower,
                                       Colour (0x00302f56), lower.translated (-bounds.getWidth() * 0.62f, 0), true));
    g.fillPath (panel);
    g.setGradientFill (ColourGradient (Colour (0x38ffffff), 0, bounds.getY(),
                                       Colour (0x09ffffff), 0, bounds.getBottom(), false));
    g.strokePath (panel, PathStrokeType (1.0f));
}

class Editor final : public AudioProcessorEditor, public FileDragAndDropTarget, private Timer
{
public:
    explicit Editor (Processor& p) : AudioProcessorEditor (&p), processor (p)
    {
        for (auto* button : { &import, &project, &pin, &follow, &earlier, &later, &search, &language })
            configure (*button);
        updateLanguage();
        language.onClick = [this]
        {
            english = ! english;
            takes::saveLanguagePreference (english);
            updateLanguage();
            if (searchPanel.isVisible())
                updateSearchBackdrop();
            repaint();
        };
        follow.setVisible (false);
        follow.onClick = [this]
        {
            lyricsView.followPlayback();
            follow.setVisible (false);
            repaint();
        };
        searchPanel.setLookAndFeel (&buttonStyle);
        addChildComponent (searchPanel);
        import.onClick = [this] { choose(); };
        search.onClick = [this]
        {
            if (searchPanel.isVisible())
                searchPanel.hide();
            else
            {
                updateSearchBackdrop();
                const auto [track, suffix] = trackTitle();
                searchPanel.show (track.isNotEmpty() ? track : titleFromLyrics(), track.isNotEmpty(), suffix);
            }
        };
        searchPanel.onImport = [this] (const takes::Song& song, const String& lrc)
        {
            return applyLyrics (song.title + " · "_utf8 + takes::providerName (song.provider), lrc, false);
        };
        project.onClick = [this]
        {
            error = {};
            processor.setAlignment (false, current->backingStart, current->nudgeMs);
            repaint();
        };
        pin.onClick = [this]
        {
            if (const auto at = captureTime())
            {
                error = {};
                processor.setAlignment (true, *at, current->nudgeMs);
            }
            else
            {
                error = { "未收到播放头位置。请确认此音轨正在播放，然后重试。", "No playhead position. Play this track and try again." };
            }
            repaint();
        };
        earlier.onClick = [this] { nudge (-100); };
        later.onClick = [this] { nudge (100); };
        timerCallback();
        setResizable (true, false);
        setResizeLimits (555, 375, 1800, 1200);
        setSize (700, 470);
        startTimerHz (60);
    }

    ~Editor() override { searchPanel.setLookAndFeel (nullptr); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (30, 20);
        auto header = area.removeFromTop (34);
        language.setBounds (header.removeFromRight (48));
        header.removeFromRight (6);
        import.setBounds (header.removeFromRight (107));
        header.removeFromRight (6);
        search.setBounds (header.removeFromRight (107));
        auto footer = area.removeFromBottom (30);
        later.setBounds (footer.removeFromRight (75));
        footer.removeFromRight (5);
        earlier.setBounds (footer.removeFromRight (75));
        area.removeFromBottom (6);
        auto mode = area.removeFromBottom (30);
        project.setBounds (mode.removeFromLeft (104));
        mode.removeFromLeft (5);
        pin.setBounds (mode.removeFromLeft (english ? 133 : 104));
        mode.removeFromLeft (6);
        follow.setBounds (mode.removeFromLeft (english ? 118 : 106));
        lyricsPanelBounds = area.reduced (0, 16);
        searchPanel.setBounds (area.reduced (0, 12).withSizeKeepingCentre (jmin (560, area.getWidth()), 220));
        if (searchPanel.isVisible())
            updateSearchBackdrop();
    }

    void mouseWheelMove (const MouseEvent& event, const MouseWheelDetails& wheel) override
    {
        const auto distance = wheel.deltaY * (wheel.isSmooth ? 512.0f : 1024.0f);
        if (! searchPanel.isVisible() && ! fileDragActive && lyricsPanelBounds.contains (event.getPosition())
            && lyricsView.scroll (distance))
        {
            follow.setVisible (true);
            repaint (lyricsPanelBounds);
            return;
        }
        AudioProcessorEditor::mouseWheelMove (event, wheel);
    }

    bool isInterestedInFileDrag (const StringArray& files) override
    {
        if (files.size() != 1 || ! File::isAbsolutePath (files[0]))
            return false;

        const File file (files[0]);
        return file.hasFileExtension ("lrc;srt;qrc;yrc") && file.existsAsFile();
    }

    void fileDragEnter (const StringArray& files, int, int) override
    {
        fileDragActive = isInterestedInFileDrag (files);
        repaint();
    }

    void fileDragExit (const StringArray&) override
    {
        fileDragActive = false;
        repaint();
    }

    void filesDropped (const StringArray& files, int, int) override
    {
        fileDragActive = false;
        if (isInterestedInFileDrag (files))
            load (File (files[0]));
        else
            repaint();
    }

    void paint (Graphics& g) override
    {
        g.setGradientFill (ColourGradient (Colour (0xff282333), 0.0f, 0.0f,
                                           Colour (0xff171621), float (getWidth()), float (getHeight()), false));
        g.fillAll();
        auto area = getLocalBounds().reduced (30, 20);
        auto header = area.removeFromTop (34);
        header.removeFromRight (275);
        draw (g, "Takes Lyrics", header.removeFromLeft (128), 20, paper(), Font::bold);
        auto displayName = current->filename;
        if (english)
        {
            for (const auto provider : { takes::Provider::qq, takes::Provider::netease })
            {
                const auto suffix = " · "_utf8 + takes::providerName (provider);
                if (displayName.endsWith (suffix))
                {
                    displayName = displayName.dropLastCharacters (suffix.length())
                                  + " · "_utf8 + takes::providerName (provider, true);
                    break;
                }
            }
        }
        draw (g, displayName, header, 13, soft());

        auto footer = area.removeFromBottom (30);
        footer.removeFromRight (165);
        const auto nudgeText = String (current->nudgeMs > 0 ? "+" : "") + String (current->nudgeMs) + " ms";
        draw (g, nudgeText, footer.removeFromRight (78), 12, soft());
        if (current->useBackingStart && current->backingStart)
            draw (g, tr ({ "起点 ", "Origin " }) + clockText (*current->backingStart), footer, 13, soft());
        area.removeFromBottom (6);
        auto mode = area.removeFromBottom (30);
        const auto clock = std::isfinite (hostTime) ? clockText (hostTime)
                                                  : tr ({ "等待播放", "Waiting for playback" });
        draw (g, clock, mode.removeFromRight (110), 13, soft());

        area = lyricsPanelBounds;
        drawLyricBackdrop (g, area.toFloat().reduced (0.5f), hostTime);
        area.reduce (5, 5);

        if (fileDragActive)
        {
            g.setColour (LyricsView::highlight().withAlpha (0.15f));
            g.fillRoundedRectangle (area.toFloat(), 13.0f);
            g.setColour (LyricsView::highlight().withAlpha (0.7f));
            g.drawRoundedRectangle (area.toFloat().reduced (0.5f), 13.0f, 1.0f);
            g.setFont (FontOptions (25.0f, Font::bold));
            g.setColour (paper());
            g.drawFittedText (tr ({ "松手导入歌词", "Drop to import lyrics" }), area.reduced (18),
                              Justification::centred, 1);
        }
        else if (current->cues.empty())
        {
            const auto title = area.withSizeKeepingCentre (area.getWidth(), 43).translated (0, -20);
            draw (g, tr ({ "录音提词器", "Lyrics Teleprompter" }), title, 32, paper(), Font::bold);
            draw (g, tr ({ "拖入 LRC、SRT、QRC 或 YRC 歌词", "Drop LRC, SRT, QRC or YRC lyrics here" }), title.translated (0, 42), 16, soft());
        }
        else
        {
            lyricsView.draw (g, area, current, hostTime - current->origin());
        }

        if (*error.chinese != 0 && ! fileDragActive)
        {
            const auto banner = getLocalBounds().withTrimmedTop (62).withHeight (29).reduced (28, 0);
            g.setColour (Colour (0xff4b2927));
            g.fillRoundedRectangle (banner.toFloat(), 6);
            draw (g, tr (error), banner.reduced (8, 0), 14, paper());
        }
    }

private:
    void updateSearchBackdrop()
    {
        const auto bounds = searchPanel.getBounds();
        if (bounds.isEmpty() || current == nullptr)
            return;

        constexpr float scale = 0.25f;
        Image source (Image::RGB, int (std::ceil (bounds.getWidth() * scale)),
                      int (std::ceil (bounds.getHeight() * scale)), true);
        Graphics capture (source);
        capture.addTransform (AffineTransform::translation (-float (bounds.getX()), -float (bounds.getY()))
                                  .scaled (scale));
        paint (capture);
        auto blur = source.createCopy();
        ImageConvolutionKernel kernel (7);
        kernel.createGaussianBlur (3.5f);
        kernel.applyToImage (blur, source, blur.getBounds());
        searchPanel.setBackdrop (std::move (blur));
    }

    String tr (takes::UiText text) const { return text.in (english); }

    void updateLanguage()
    {
        const auto label = [this] (TextButton& button, takes::UiText title, takes::UiText help)
        {
            button.setButtonText (tr (title));
            button.setTooltip (tr (help));
        };
        label (import, { "导入歌词", "Import Lyrics" }, { "导入 LRC、SRT、QRC 或 YRC 歌词", "Import LRC, SRT, QRC or YRC lyrics" });
        label (search, { "搜索歌词", "Search Lyrics" }, { "从 QQ 音乐和网易云音乐搜索歌词", "Search QQ Music and NetEase Cloud Music" });
        label (project, { "项目起点", "Project Start" }, { "以 Logic 项目起点对齐", "Align lyrics to the start of the Logic project" });
        label (pin, { "从播放头对齐", "Align to Playhead" }, { "将歌词起点设为 Logic 当前播放头的位置", "Set the lyric origin to the current Logic playhead position" });
        label (follow, { "返回当前歌词", "Follow Playhead" }, { "恢复随播放头滚动", "Resume scrolling with the playhead" });
        label (earlier, { "−100 ms", "−100 ms" }, { "让歌词提前 100 毫秒", "Show lyrics 100 ms earlier" });
        label (later, { "+100 ms", "+100 ms" }, { "让歌词延后 100 毫秒", "Show lyrics 100 ms later" });
        label (language, { "EN", "中文" }, { "Switch to English", "切换到简体中文" });
        language.setTitle (tr ({ "切换界面语言", "Change interface language" }));
        searchPanel.setLanguage (english);
        resized();
    }

    void configure (TextButton& button)
    {
        button.setLookAndFeel (&buttonStyle);
        button.setColour (TextButton::buttonColourId, Colour (0x66554b70));
        button.setColour (TextButton::buttonOnColourId, Colour (0xb0906066));
        button.setColour (TextButton::textColourOffId, paper());
        button.setColour (TextButton::textColourOnId, Colours::white);
        addAndMakeVisible (button);
    }

    static void draw (Graphics& g, const String& text, Rectangle<int> area, float size, Colour colour,
                      int style = Font::plain, int lines = 1)
    {
        g.setColour (colour);
        g.setFont (FontOptions (size, style));
        g.drawFittedText (text, area, Justification::centredLeft, lines, 0.68f);
    }

    void choose()
    {
        if (pickerOpen)
            return;
        pickerOpen = true;
        const auto safe = Component::SafePointer<Editor> (this);
        takes::chooseLyricsFile (english, [safe] (takes::FilePickerResult result, const File& file)
        {
            if (safe == nullptr)
                return;
            safe->pickerOpen = false;
            if (result == takes::FilePickerResult::selected)
                safe->load (file);
            else if (result == takes::FilePickerResult::unavailable)
            {
                safe->error = { "文件选择器未显示。可把歌词拖到面板，或点「搜索歌词」。", "File picker unavailable. Drop a lyrics file or use Search Lyrics." };
                safe->repaint();
            }
        });
    }

    std::pair<String, String> trackTitle() const
    {
        static const std::regex stemSuffix (
            R"x(\s*(?:（|\()(?:符干|伴奏|人声|钢琴|鼓|贝斯|吉他|其他|stem|vocals?|instrumental)(?:）|\))\s*$)x",
            std::regex::icase);
        const auto channel = processor.trackName().trim().toStdString();
        const auto name = String::fromUTF8 (std::regex_replace (channel, stemSuffix, "").c_str()).trim();
        static const std::regex defaultName (
            R"(^(?:(?:音频|乐器|总线|辅助|人声|伴奏|符干|Audio|Inst(?:rument)?|Aux|Bus|Vocals?|Backing)\s*\d*|立体声输出|Stereo Out)$)",
            std::regex::icase);
        if (std::regex_match (name.toStdString(), defaultName))
            return {};

        for (const auto& separator : { String (" - "), " – "_utf8, " — "_utf8, "－"_utf8 })
        {
            const auto split = name.indexOf (separator);
            if (split <= 0)
                continue;
            const auto first = name.substring (0, split).trim();
            auto second = name.substring (split + separator.length()).trim();
            if (second.containsIgnoreCase ("diffsinger") || std::regex_match (second.toStdString(), defaultName))
                second.clear();
            return { first, second };
        }
        return { name, {} };
    }

    String titleFromLyrics() const
    {
        const auto filename = processor.snapshot()->filename;
        if (filename.isNotEmpty())
        {
            if (filename.endsWithIgnoreCase (".lrc") || filename.endsWithIgnoreCase (".srt"))
                return filename.dropLastCharacters (4).upToLastOccurrenceOf ("-Logic", false, true).trim();
            return filename.upToLastOccurrenceOf (" · "_utf8, false, false).trim();
        }
        return {};
    }

    bool applyLyrics (const String& name, const String& source, bool isSrt)
    {
        Lyrics next;
        next.filename = name;
        next.source = source;
        next.cues = parse (source, isSrt);
        if (std::none_of (next.cues.begin(), next.cues.end(), [] (const Cue& cue) { return cue.text.isNotEmpty(); }))
            return false;

        const auto existing = processor.snapshot();
        next.useBackingStart = existing->useBackingStart;
        next.backingStart = existing->backingStart;
        next.nudgeMs = existing->nudgeMs;
        processor.replace (std::move (next));
        processor.updateHostDisplay (AudioProcessor::ChangeDetails().withNonParameterStateChanged (true));
        error = {};
        timerCallback();
        return true;
    }

    void load (const File& file)
    {
        MemoryBlock data;
        if (file.getSize() > fileLimit || ! file.loadFileAsData (data) || data.getSize() > fileLimit)
            error = { "读取失败。请选择 2 MB 以内的歌词文件。", "Could not read the file. Choose a lyrics file up to 2 MB." };
        else if (applyLyrics (file.getFileName(), file.hasFileExtension ("qrc") ? takes::decodeQrcFile (data)
                              : String::createStringFromData (data.getData(), int (data.getSize())),
                             file.hasFileExtension ("srt")))
            searchPanel.hide();
        else
            error = { "找不到带时间戳的歌词，请检查文件格式。", "No timed lyrics found. Check the file format." };
        repaint();
    }

    void timerCallback() override
    {
        auto state = processor.snapshot();
        const auto position = captureTime().value_or (noTime);
#if TAKES_LYRICS_SMPTE_DIAGNOSTICS
        const auto now = Time::getMillisecondCounter();
        if (now - lastSmpteReport >= 1000)
        {
            lastSmpteReport = now;
            const auto count = processor.rawRenderCount.load (std::memory_order_acquire);
            const auto validCount = processor.validSmpteCount.load (std::memory_order_relaxed);
            const auto packed = processor.lastSmpte.load (std::memory_order_relaxed);
            const auto part = [packed] (int shift) { return unsigned ((packed >> shift) & 0xffu); };
            const auto rawFlags = unsigned (packed >> 48);
            os_log (OS_LOG_DEFAULT,
                    "Takes Lyrics SMPTE instance=%{public}p renders=%{public}llu valid=%{public}llu flags=%{public}u code=%{public}02u:%{public}02u:%{public}02u:%{public}02u.%{public}02u rateType=%{public}u position=%{public}.3f",
                    static_cast<const void*> (&processor), static_cast<unsigned long long> (count),
                    static_cast<unsigned long long> (validCount), rawFlags,
                    part (0), part (8), part (16), part (24), part (32), part (40),
                    std::isfinite (position) ? position : -1.0);
        }
#endif
        if (state != current)
        {
            if (current != nullptr && (current->filename != state->filename || current->source != state->source))
            {
                lyricsView.followPlayback();
                follow.setVisible (false);
            }
            current = std::move (state);
            const bool loaded = ! current->cues.empty();
            const bool custom = current->useBackingStart && current->backingStart.has_value();
            project.setToggleState (! custom, dontSendNotification);
            pin.setToggleState (custom, dontSendNotification);
            earlier.setEnabled (loaded);
            later.setEnabled (loaded);
        }
        if (hostTime != position || current != drawnState || lyricsView.animating())
        {
            hostTime = position;
            drawnState = current;
            repaint();
        }
    }

    std::optional<double> captureTime() const
    {
        const auto updated = processor.lastRender.load (std::memory_order_acquire);
        const auto host = processor.position.load (std::memory_order_relaxed);
        if (std::isfinite (host) && Time::getMillisecondCounter() - updated < 300)
            return host;
        return {};
    }

    void nudge (int ms)
    {
        const auto latest = processor.snapshot();
        processor.setAlignment (latest->useBackingStart, latest->backingStart, latest->nudgeMs + ms);
    }

    Processor& processor;
    std::shared_ptr<const Lyrics> current, drawnState;
    double hostTime = noTime;
    LyricsView lyricsView;
    Rectangle<int> lyricsPanelBounds;
    takes::UiText error;
    bool english = takes::prefersEnglish();
    bool fileDragActive = false;
    ButtonStyle buttonStyle;
    TextButton import, search, project, pin, follow, earlier, later, language;
    takes::LyricsSearchPanel searchPanel;
    bool pickerOpen = false;
#if TAKES_LYRICS_SMPTE_DIAGNOSTICS
    uint32 lastSmpteReport = 0;
#endif
};

AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor; }

#if TAKES_LYRICS_SMPTE_DIAGNOSTICS
void takesRecordSmpte (juce::AudioProcessor& audioProcessor, const AudioTimeStamp& stamp) noexcept
{
    auto& processor = static_cast<Processor&> (audioProcessor);
    const auto& smpte = stamp.mSMPTETime;
    const auto part = [] (auto value, int shift) { return (uint64_t (value) & 0xffu) << shift; };
    const auto packed = part (smpte.mHours, 0) | part (smpte.mMinutes, 8) | part (smpte.mSeconds, 16)
                      | part (smpte.mFrames, 24) | part (smpte.mSubframes, 32) | part (smpte.mType, 40)
                      | (uint64_t (stamp.mFlags & 0xffffu) << 48);
    processor.lastSmpte.store (packed, std::memory_order_relaxed);
    if ((stamp.mFlags & kAudioTimeStampSMPTETimeValid) != 0)
        processor.validSmpteCount.fetch_add (1, std::memory_order_relaxed);
    processor.rawRenderCount.fetch_add (1, std::memory_order_release);
}
#endif
