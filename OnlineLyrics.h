#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <array>
#include <optional>
#include "LyricTiming.h"
#include "QrcLyrics.h"

namespace takes
{
using namespace juce;

inline String operator""_utf8 (const char* text, std::size_t)
{
    return String::fromUTF8 (text);
}

enum class Provider { qq, netease };

inline String providerName (Provider provider, bool english = false)
{
    if (english)
        return provider == Provider::qq ? "QQ Music" : "NetEase Cloud Music";

    return provider == Provider::qq ? "QQ 音乐"_utf8 : "网易云音乐"_utf8;
}

struct Song
{
    Provider provider;
    String id, title, album;
    StringArray artists;
    int seconds;
};

inline var field (const var& object, const char* name)
{
    if (const auto* properties = object.getDynamicObject())
        return properties->getProperty (Identifier (name));
    return {};
}

inline var request (const URL& url, Provider provider)
{
    const String referer = provider == Provider::qq ? "https://y.qq.com/" : "https://music.163.com/";
    WebInputStream stream (url, false);
    stream.withExtraHeaders ("Referer: " + referer + "\r\nUser-Agent: Mozilla/5.0\r\nAccept: application/json\r\n")
          .withConnectionTimeout (5000)
          .withNumRedirectsToFollow (0);
    if (! stream.connect (nullptr) || stream.getStatusCode() != 200)
        return {};

    constexpr int maxBytes = 1024 * 1024;
    MemoryBlock bytes;
    stream.readIntoMemoryBlock (bytes, maxBytes + 1);
    if (bytes.getSize() == 0 || bytes.getSize() > maxBytes)
        return {};
    return JSON::parse (String::fromUTF8 (static_cast<const char*> (bytes.getData()), int (bytes.getSize())));
}

struct ProviderResults
{
    bool available = false;
    std::vector<Song> songs;
};

inline ProviderResults findSongs (Provider provider, const String& keyword)
{
    const bool qq = provider == Provider::qq;
    const auto url = qq ? URL ("https://c.y.qq.com/soso/fcgi-bin/client_search_cp").withParameter ("w", keyword)
                            .withParameter ("p", "1").withParameter ("n", "12")
                            .withParameter ("format", "json").withParameter ("new_json", "1")
                        : URL ("https://music.163.com/api/search/get/web").withParameter ("s", keyword)
                            .withParameter ("type", "1").withParameter ("limit", "12");
    const auto response = request (url, provider);
    const auto code = field (response, "code");
    if (code.isVoid() || int (code) != (qq ? 0 : 200))
        return {};

    ProviderResults result { true, {} };
    const auto songs = qq ? field (field (field (response, "data"), "song"), "list")
                          : field (field (response, "result"), "songs");
    if (const auto* entries = songs.getArray())
        for (const auto& entry : *entries)
        {
            Song song { provider, field (entry, qq ? "mid" : "id").toString(), field (entry, "name").toString(),
                        field (field (entry, "album"), "name").toString(), {},
                        int (field (entry, qq ? "interval" : "duration")) / (qq ? 1 : 1000) };
            const auto artists = field (entry, qq ? "singer" : "artists");
            if (const auto* names = artists.getArray())
                for (const auto& name : *names)
                    song.artists.add (field (name, "name").toString());
            song.artists.removeEmptyStrings();
            if (song.id.isNotEmpty() && song.title.isNotEmpty())
                result.songs.push_back (std::move (song));
        }
    return result;
}

inline std::optional<String> downloadLrc (const Song& song)
{
    const bool qq = song.provider == Provider::qq;
    if (qq)
    {
        const auto payload = R"({"comm":{"ct":19,"cv":1859},"req":{"module":"music.musichallSong.PlayLyricInfo","method":"GetPlayLyricInfo","param":{"songMID":)"
                           + JSON::toString (var (song.id), true) + R"(,"qrc":1,"qrc_t":0,"trans":0,"roma":0}}})";
        const auto response = request (URL ("https://u.y.qq.com/cgi-bin/musicu.fcg").withParameter ("data", payload),
                                       song.provider);
        const auto lyric = decodeQrc (field (field (field (response, "req"), "data"), "lyric").toString());
        if (! parseWordTiming (lyric).empty())
            return lyric;
    }

    const auto url = qq ? URL ("https://c.y.qq.com/lyric/fcgi-bin/fcg_query_lyric_new.fcg")
                            .withParameter ("songmid", song.id).withParameter ("format", "json")
                            .withParameter ("nobase64", "1")
                        : URL ("https://music.163.com/api/song/lyric")
                            .withParameter ("id", song.id).withParameter ("lv", "1").withParameter ("yv", "-1");
    const auto response = request (url, song.provider);
    const auto code = field (response, "code");
    if (code.isVoid() || int (code) != (qq ? 0 : 200))
        return {};
    if (! qq)
    {
        const auto lyric = field (field (response, "yrc"), "lyric").toString();
        if (! parseWordTiming (lyric).empty())
            return lyric;
    }
    return qq ? field (response, "lyric").toString() : field (field (response, "lrc"), "lyric").toString();
}

inline String normalise (const String& value)
{
    String key;
    for (auto c : value.toLowerCase())
        if (c > 127 || CharacterFunctions::isLetterOrDigit (char (c)))
            key += String::charToString (c);
    return key;
}

inline bool artistMatches (const Song& song, const String& key)
{
    if (key.isEmpty())
        return true;
    return normalise (song.artists.joinIntoString (" ")) == key
        || std::any_of (song.artists.begin(), song.artists.end(),
                        [&] (const String& artist) { return normalise (artist) == key; });
}

inline int rank (const Song& song, const String& title, const String& artist)
{
    const auto name = normalise (song.title);
    const auto score = name == title ? 100 : name.contains (title) ? 40 : 0;
    const auto artistScore = artist.isEmpty() ? 0
                           : normalise (song.artists.joinIntoString (" ")) == artist ? 30
                           : artistMatches (song, artist) ? 15 : 0;
    return score + artistScore + (name == title && normalise (song.album) == title ? 5 : 0);
}

inline bool sameRecording (const Song& a, const Song& b)
{
    if (a.provider == b.provider && a.id == b.id)
        return true;
    auto artistKey = [] (StringArray artists)
    {
        artists.sort (true);
        return normalise (artists.joinIntoString (" "));
    };
    return a.album.isNotEmpty() && artistKey (a.artists).isNotEmpty()
        && normalise (a.album) == normalise (b.album) && artistKey (a.artists) == artistKey (b.artists)
        && a.seconds > 0 && b.seconds > 0 && std::abs (a.seconds - b.seconds) <= 3;
}
}
