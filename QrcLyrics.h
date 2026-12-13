#pragma once

#include <juce_core/juce_core.h>
#include <cstring>
#include "LyricTiming.h"
#include "third_party/qrc2lrc/LocalQrcMask.h"

extern "C"
{
#include "third_party/qqmusicdes/des.h"
}

namespace takes
{
using namespace juce;

inline String decodeQrcBlocks (MemoryBlock compressed)
{
    constexpr size_t limit = 1024 * 1024;
    if (compressed.isEmpty() || compressed.getSize() > 2 * limit
        || compressed.getSize() % DES_BLOCK_SIZE != 0)
        return {};
    // QQ's QRC wire format uses the historical QQMusicDES byte ordering and key schedule.
    static constexpr unsigned char formatKey[] = "!@#)(*$%123ZXC!@!@#)(NHL";
    unsigned char schedule[3][16][6] {};
    three_des_key_setup (formatKey, schedule, DES_DECRYPT);
    auto* bytes = static_cast<unsigned char*> (compressed.getData());
    for (size_t offset = 0; offset < compressed.getSize(); offset += DES_BLOCK_SIZE)
        three_des_crypt (bytes + offset, bytes + offset, schedule);

    MemoryInputStream input (compressed, false);
    GZIPDecompressorInputStream plain (&input, false, GZIPDecompressorInputStream::zlibFormat);
    MemoryBlock decoded;
    plain.readIntoMemoryBlock (decoded, int (limit + 1));
    if (decoded.isEmpty() || decoded.getSize() > limit)
        return {};
    return String::createStringFromData (decoded.getData(), int (decoded.getSize())).trimStart();
}

inline String decodeQrc (const String& encoded)
{
    const auto payload = encoded.trim();
    if (payload.startsWithChar ('[') || payload.startsWithChar ('<'))
        return payload;
    if (payload.isEmpty() || payload.length() % (2 * DES_BLOCK_SIZE) != 0
        || ! payload.containsOnly ("0123456789abcdefABCDEF"))
        return {};

    MemoryBlock compressed;
    compressed.loadFromHexString (payload);
    return decodeQrcBlocks (std::move (compressed));
}

inline String decodeQrcFile (const MemoryBlock& file)
{
    const auto asText = String::createStringFromData (file.getData(), int (file.getSize()));
    if (auto text = decodeQrc (asText); ! text.isEmpty() && ! parseWordTiming (text).empty())
        return text;
    if (auto text = decodeQrcBlocks (file); ! text.isEmpty() && ! parseWordTiming (text).empty())
        return text;

    auto unwrapped = file;
    auto* bytes = static_cast<unsigned char*> (unwrapped.getData());
    for (size_t i = 0; i < unwrapped.getSize(); ++i)
    {
        const auto offset = i > 0x7fff ? i % 0x7fff : i;
        bytes[i] ^= localQrcMask[(offset * offset + 27) & 0xff];
    }
    if (unwrapped.isEmpty())
        return {};
    const auto unwrappedText = String::createStringFromData (bytes, int (unwrapped.getSize()));
    if (! parseWordTiming (unwrappedText).empty())
        return unwrappedText;

    // Local QQ Music caches can put an offset line before the encrypted blocks.
    const auto headerSize = std::min (unwrapped.getSize(), size_t (64));
    const auto* newline = static_cast<const unsigned char*> (std::memchr (bytes, '\n', headerSize));
    if (newline == nullptr)
        return {};
    const auto prefix = size_t (newline + 1 - bytes);
    return decodeQrcBlocks (MemoryBlock (bytes + prefix, unwrapped.getSize() - prefix));
}
}
