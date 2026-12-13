#pragma once

#include "OnlineLyrics.h"
#include "UiLanguage.h"

namespace takes
{
class LyricsSearchPanel final : public Component, private Timer
{
public:
    LyricsSearchPanel()
    {
        setVisible (false);
        setup (title);
        setup (artist);
        for (auto* child : std::array<Component*, 7> { &search, &automatic, &close, &results, &use, &status, &titleLabel })
            addAndMakeVisible (*child);
        for (auto* button : { &search, &automatic, &close, &use })
        {
            button->setColour (TextButton::buttonColourId, Colour (0x80564a70));
            button->setColour (TextButton::textColourOffId, Colour (0xfffaf3e6));
        }
        search.setColour (TextButton::buttonColourId, Colour (0xb088646f));
        use.setColour (TextButton::buttonColourId, Colour (0xb088646f));
        status.setColour (Label::textColourId, Colour (0xffccc2df));
        status.setMinimumHorizontalScale (0.8f);
        titleLabel.setFont (FontOptions (20.0f, Font::bold));
        titleLabel.setColour (Label::textColourId, Colour (0xfffaf3e6));
        search.onClick = [this] { find (false); };
        automatic.onClick = [this] { find (true); };
        close.onClick = [this] { hide(); };
        use.onClick = [this] { fetch ({ candidates[size_t (results.getSelectedId() - 1)] }); };
        results.onChange = [this] { updateButtons(); };
        title.onReturnKey = artist.onReturnKey = [this] { find (false); };
        title.onTextChange = artist.onTextChange = [this]
        {
            trackNameSuffix.clear();
            resetResults();
            setStatus ({});
        };
        setLanguage (false);
        updateButtons();
    }

    void setLanguage (bool useEnglish)
    {
        english = useEnglish;
        const auto heading = tr ({ "搜索歌词", "Search Lyrics" });
        setTitle (heading);
        titleLabel.setText (heading, dontSendNotification);
        const auto field = [this] (TextEditor& editor, UiText label)
        {
            editor.setTitle (tr (label));
            editor.setTextToShowWhenEmpty (tr (label), Colour (0xffb7acc5));
        };
        field (title, { "歌名", "Song title" });
        field (artist, { "歌手（可选）", "Artist (optional)" });
        results.setTitle (tr ({ "歌曲版本", "Song version" }));
        results.setTextWhenNothingSelected (tr ({ "选择歌曲版本", "Choose a song version" }));
        search.setButtonText (tr ({ "搜索", "Search" }));
        automatic.setButtonText (tr ({ "自动匹配", "Auto Match" }));
        close.setButtonText (tr ({ "关闭", "Close" }));
        use.setButtonText (tr ({ "使用歌词", "Use Lyrics" }));

        const auto selected = results.getSelectedId();
        results.clear (dontSendNotification);
        for (const auto& song : candidates)
            addResult (song);
        results.setSelectedId (selected, dontSendNotification);
        refreshStatus();
    }

    void show (const String& suggestedTitle, bool fromTrack, const String& suffix)
    {
        if (title.isEmpty() && suggestedTitle.isNotEmpty())
        {
            title.setText (suggestedTitle, dontSendNotification);
            trackNameSuffix = suffix;
            if (fromTrack)
                setStatus (UiText { "已从当前音轨名填入歌名。", "Song title filled from the current track name." });
        }
        updateButtons();
        setVisible (true);
        title.grabKeyboardFocus();
        title.selectAll();
    }

    void hide()
    {
        resetResults();
        setStatus ({});
        setVisible (false);
    }

    std::function<bool (const Song&, const String&)> onImport;

    void setBackdrop (Image image) { backdrop = std::move (image); repaint(); }

    void paint (Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        Path glass;
        glass.addRoundedRectangle (bounds, 18.0f);
        {
            Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (glass);
            g.setColour (Colour (0xff2c233a));
            g.fillAll();
            if (backdrop.isValid())
                g.drawImage (backdrop, getLocalBounds().toFloat());
            g.setGradientFill (ColourGradient (Colour (0xd04a354e), bounds.getTopLeft(),
                                               Colour (0xe3222037), bounds.getBottomRight(), false));
            g.fillAll();
        }
        g.setGradientFill (ColourGradient (Colour (0x8dc6accf), bounds.getTopLeft(),
                                           Colour (0x4c8878a4), bounds.getBottomRight(), false));
        g.strokePath (glass, PathStrokeType (1.0f));
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (17);
        auto heading = area.removeFromTop (30);
        close.setBounds (heading.removeFromRight (64));
        titleLabel.setBounds (heading);
        area.removeFromTop (7);
        auto fields = area.removeFromTop (30);
        artist.setBounds (fields.removeFromRight (fields.getWidth() * 2 / 5));
        fields.removeFromRight (8);
        title.setBounds (fields);
        area.removeFromTop (7);
        auto actions = area.removeFromTop (30);
        search.setBounds (actions.removeFromLeft (74));
        actions.removeFromLeft (8);
        automatic.setBounds (actions.removeFromLeft (118));
        area.removeFromTop (8);
        auto selection = area.removeFromTop (30);
        use.setBounds (selection.removeFromRight (92));
        selection.removeFromRight (8);
        results.setBounds (selection);
        status.setBounds (area);
    }

private:
    struct Pending
    {
        CriticalSection lock;
        std::array<std::optional<ProviderResults>, 2> found;
        bool downloadDone = false;
        std::optional<std::pair<Song, String>> downloaded;
        bool receivedEmptyLyrics = false;
    };

    static ThreadPool& network()
    {
        static ThreadPool pool (4);
        return pool;
    }

    void setup (TextEditor& editor)
    {
        editor.setFont (FontOptions (15.0f));
        editor.setIndents (10, 4);
        editor.setInputRestrictions (100);
        addAndMakeVisible (editor);
    }

    String tr (UiText text) const { return text.in (english); }

    void refreshStatus()
    {
        auto message = tr (statusMessage);
        StringArray providers;
        for (auto provider : unavailableProviders)
            providers.add (providerName (provider, english));
        if (! providers.isEmpty())
        {
            const auto names = providers.joinIntoString (tr ({ "、", ", " }));
            message += english ? " Unavailable: " + names + "." : " " + names + "暂不可用。"_utf8;
        }
        status.setText (message, dontSendNotification);
    }

    void setStatus (UiText message, std::vector<Provider> unavailable = {})
    {
        statusMessage = message;
        unavailableProviders = std::move (unavailable);
        refreshStatus();
    }

    void updateButtons()
    {
        const bool ready = pending == nullptr && normalise (title.getText()).isNotEmpty();
        search.setEnabled (ready);
        automatic.setEnabled (ready);
        const bool found = pending == nullptr && ! candidates.empty();
        results.setEnabled (found);
        use.setEnabled (found && results.getSelectedId() > 0);
    }

    void resetResults()
    {
        stopTimer();
        pending.reset();
        candidates.clear();
        results.clear (dontSendNotification);
        updateButtons();
    }

    void find (bool autoImport)
    {
        if (pending != nullptr || normalise (title.getText()).isEmpty())
            return;
        resetResults();
        shouldImport = autoImport;
        downloading = false;
        pending = std::make_shared<Pending>();
        const auto songTitle = title.getText().trim();
        const auto singer = artist.getText().trim();
        const auto suffix = trackNameSuffix;
        const auto keyword = (songTitle + " " + singer).trim();
        for (const auto provider : { Provider::qq, Provider::netease })
            network().addJob ([reply = std::weak_ptr<Pending> (pending), provider, keyword, suffix]
            {
                if (reply.expired())
                    return;
                auto found = findSongs (provider, keyword);
                if (found.available && suffix.isNotEmpty() && ! reply.expired())
                {
                    auto byOtherTitle = findSongs (provider, suffix);
                    found.songs.insert (found.songs.end(), byOtherTitle.songs.begin(), byOtherTitle.songs.end());
                }
                if (const auto destination = reply.lock())
                {
                    const ScopedLock lock (destination->lock);
                    destination->found[size_t (provider)] = std::move (found);
                }
            });
        setStatus (UiText { "正在搜索 QQ 音乐和网易云音乐…", "Searching QQ Music and NetEase Cloud Music…" });
        updateButtons();
        startTimer (100);
    }

    void fetch (std::vector<Song> songs)
    {
        downloading = true;
        pending = std::make_shared<Pending>();
        network().addJob ([destination = std::weak_ptr<Pending> (pending), songs = std::move (songs)]
        {
            const auto reply = destination.lock();
            if (reply == nullptr)
                return;
            for (const auto& song : songs)
            {
                auto lrc = downloadLrc (song);
                if (lrc && lrc->isNotEmpty())
                {
                    reply->downloaded.emplace (song, std::move (*lrc));
                    break;
                }
                reply->receivedEmptyLyrics |= lrc.has_value();
            }
            const ScopedLock lock (reply->lock);
            reply->downloadDone = true;
        });
        setStatus (UiText { "正在获取歌词…", "Fetching lyrics…" });
        updateButtons();
        startTimer (100);
    }

    void timerCallback() override
    {
        const auto reply = pending;
        if (reply == nullptr)
            return;

        if (downloading)
        {
            {
                const ScopedLock lock (reply->lock);
                if (! reply->downloadDone)
                    return;
            }
            stopTimer();
            pending.reset();
            if (reply->downloaded)
            {
                const auto& [song, lrc] = *reply->downloaded;
                if (onImport && onImport (song, lrc))
                    hide();
                else
                    setStatus (UiText { "这个版本没有可用的时间戳，请试试其他版本。", "This version has no usable timestamps. Try another version." });
            }
            else
            {
                setStatus (reply->receivedEmptyLyrics ? UiText { "这个版本没有歌词，请试试其他版本。", "This version has no lyrics. Try another version." }
                                                       : UiText { "歌词获取失败，请重试或选择其他版本。", "Could not fetch lyrics. Try again or choose another version." });
            }
            updateButtons();
            return;
        }

        {
            const ScopedLock lock (reply->lock);
            if (! reply->found[0] || ! reply->found[1])
                return;
        }
        stopTimer();
        pending.reset();
        showResults (*reply);
    }

    void interpretTrackName()
    {
        const auto first = title.getText();
        const auto second = trackNameSuffix;
        const auto firstKey = normalise (first);
        const auto secondKey = normalise (second);
        const auto hasPair = [&] (const String& name, const String& singer)
        {
            return std::any_of (candidates.begin(), candidates.end(), [&] (const Song& song)
            {
                return normalise (song.title) == name && artistMatches (song, singer);
            });
        };
        const bool firstIsTitle = hasPair (firstKey, secondKey);
        const bool secondIsTitle = hasPair (secondKey, firstKey);
        if (firstIsTitle == secondIsTitle)
            return;

        title.setText (firstIsTitle ? first : second, dontSendNotification);
        artist.setText (firstIsTitle ? second : first, dontSendNotification);
        trackNameSuffix.clear();
    }

    void addResult (const Song& song)
    {
        const auto seconds = String (song.seconds % 60).paddedLeft ('0', 2);
        auto label = song.title + " · "_utf8 + song.artists.joinIntoString (" / ");
        if (song.album.isNotEmpty())
            label += " · "_utf8 + song.album;
        if (song.seconds > 0)
            label += " · "_utf8 + String (song.seconds / 60) + ":" + seconds;
        results.addItem (label + " · "_utf8 + providerName (song.provider, english), results.getNumItems() + 1);
    }

    void showResults (const Pending& reply)
    {
        std::vector<Provider> unavailable;
        for (const auto provider : { Provider::qq, Provider::netease })
        {
            const auto& found = *reply.found[size_t (provider)];
            if (! found.available)
                unavailable.push_back (provider);
            for (const auto& song : found.songs)
                if (std::none_of (candidates.begin(), candidates.end(), [&] (const Song& existing)
                    { return song.provider == existing.provider && song.id == existing.id; }))
                    candidates.push_back (song);
        }
        if (trackNameSuffix.isNotEmpty())
            interpretTrackName();
        const auto titleKey = normalise (title.getText());
        const auto artistKey = normalise (artist.getText());
        std::stable_sort (candidates.begin(), candidates.end(), [&] (const auto& a, const auto& b)
        {
            return rank (a, titleKey, artistKey) > rank (b, titleKey, artistKey);
        });

        std::vector<Song> exact;
        for (const auto& song : candidates)
        {
            addResult (song);
            if (normalise (song.title) == titleKey && artistMatches (song, artistKey))
                exact.push_back (song);
        }
        if (! candidates.empty())
            results.setSelectedId (1, dontSendNotification);
        updateButtons();

        // A matching release title and full artist credit distinguish many studio releases from remixes.
        const auto matchesRelease = [&] (const Song& song)
        {
            return normalise (song.album) == titleKey
                && normalise (song.artists.joinIntoString (" ")) == artistKey;
        };
        if (artistKey.isNotEmpty() && std::any_of (exact.begin(), exact.end(), matchesRelease))
            exact.erase (std::remove_if (exact.begin(), exact.end(),
                                        [&] (const Song& song) { return ! matchesRelease (song); }), exact.end());

        if (shouldImport && ! exact.empty()
            && std::all_of (exact.begin(), exact.end(), [&] (const Song& song) { return sameRecording (exact.front(), song); }))
        {
            // When the same recording is found twice, try one result from each provider.
            auto fallback = std::find_if (exact.begin(), exact.end(), [&] (const Song& song)
            {
                return song.provider != exact.front().provider;
            });
            std::vector<Song> downloads { exact.front() };
            if (fallback != exact.end())
                downloads.push_back (*fallback);
            fetch (std::move (downloads));
            return;
        }

        const auto message = candidates.empty() ? UiText { "没有找到歌曲，试试修改歌名或歌手。", "No songs found. Try changing the title or artist." }
                       : shouldImport ? UiText { "请确认版本，再点「使用歌词」。", "Choose a version, then click Use Lyrics." }
                                      : UiText { "已按匹配度排序。", "Results sorted by match quality." };
        setStatus (message, std::move (unavailable));
    }

    TextEditor title, artist;
    Image backdrop;
    TextButton search, automatic, close, use;
    UiText statusMessage;
    std::vector<Provider> unavailableProviders;
    bool english = false;
    Label status, titleLabel;
    ComboBox results;
    std::vector<Song> candidates;
    String trackNameSuffix;
    std::shared_ptr<Pending> pending;
    bool shouldImport = false;
    bool downloading = false;
};
}
