# Takes Lyrics

[简体中文](README.md) · English

Takes Lyrics is an open-source AUv3 lyrics teleprompter for Logic Pro. Insert it on an audio track or an aux channel strip to follow the lyrics while recording or rehearsing.

## Install

1. Download the Apple Silicon ZIP from [Releases](https://github.com/shikeven4912-sketch/takes-lyrics/releases) and unzip it.
2. Move `Takes Lyrics.app` to Applications.
3. Reopen Logic Pro. In an **Audio FX** slot, choose **Keven Studio → Takes Lyrics**.
4. Click **EN** in the top-right corner. Click **中文** to switch back to Simplified Chinese. The plugin remembers your choice when you reopen it.

The macOS package targets Apple Silicon (arm64). It is locally signed and has not been notarized by Apple. If macOS blocks the downloaded package, you can [build and sign it locally](#build-from-source).

## Illustrated guide

The screenshots use original practice lyrics and simulated playback positions.

### 1. Import a lyrics file

Click **① Import Lyrics**, or drag a file from Finder into **② the lyrics area**. Takes Lyrics supports LRC, SRT, QRC and YRC. Time-tagged QRC and YRC preserve the timing of each word or character in the file.

![Import Lyrics and the lyrics drop area, marked with red arrows and numbers.](docs/images/en/01-main.webp)

To try it without an existing lyrics file, save this UTF-8 text as `Practice Song.lrc` and import it.

```text
[00:05.00]The wind drifts past the window
[00:09.00]Clap your hands to the beat
[00:13.00]Sing this line to the end
[00:17.00]Then take a quiet breath
```

### 2. Search online or use Auto Match

Click **Search Lyrics** on the main screen, then follow the numbers in the screenshot.

1. Enter the song title and, if you know it, the artist. You can edit a title filled in from the track name.
2. Click **Search** to look for lyrics on QQ Music and NetEase Cloud Music.
3. Choose a **Song version**. Check the artist, album, duration and provider against the recording in your project.
4. Click **Use Lyrics** to load that version.

![Search panel with red numbers for the title and artist, Search, Song version, and Use Lyrics.](docs/images/en/02-search.webp)

**Auto Match** can load lyrics directly when the search results point to the same recording. It works best when you enter both the song title and the artist. If several versions match or no usable lyrics are found, choose another version manually and click **Use Lyrics**. Check the duration for backing tracks, live performances and edits.

### 3. Set the lyrics origin

| Button | Where lyric time zero goes | If the first cue is at 5 seconds |
| --- | --- | --- |
| **Project Start** | The start of the Logic project | The first line starts highlighting at project time 5 seconds. |
| **Align to Playhead** | The current Logic playhead position | If the playhead is at 3 seconds, the first line starts highlighting at project time 8 seconds. |

These examples assume a 0 ms timing adjustment. To align with a region, put the playhead at its left edge, click **① Align to Playhead**, then check **② Origin**. The plugin uses the playhead position provided by Logic.

Before the next line, a sufficiently long gap shows **③ a countdown** with three, two and then one dot. The final dot disappears one second before the first word begins highlighting.

![Align to Playhead, the saved Origin time and the countdown, marked with red arrows and numbers.](docs/images/en/03-countdown.webp)

### 4. Adjust timing or browse

- If the lyrics appear **late**, click **① −100 ms**. If they appear **early**, click **② +100 ms**.
- Scroll over the lyrics to look ahead or back. Click **Follow Playhead** to resume playback scrolling.
- Drag the outer edge of the Logic plugin window to resize it.

![Lyrics during playback, with arrows marking the earlier and later timing controls.](docs/images/en/04-aligned.webp)

## Playhead position in Logic

| Where Takes Lyrics is inserted | What to do |
| --- | --- |
| **Aux channel strip** | In the test project, moving the stopped playhead updated the position. Click **Align to Playhead** at the target position. |
| **Individual audio track during playback** | You can align directly when Logic supplies a current position to the plugin. |
| **Individual audio track while stopped** | If Logic stops supplying updates, temporarily enable the track's **R (Record Enable)**, move the playhead, then click **Align to Playhead**. Once **Origin** updates, turn R off again. This workflow was verified on the test project. |

**I (Input Monitoring)** lets you hear the live input. Whether I alone reliably restores position updates while stopped is unverified. Takes Lyrics needs no MIDI configuration or macOS Accessibility access.

## Build from source

You need an Apple Silicon Mac, Xcode or the Xcode command-line tools, and CMake 3.22 or later. The build downloads JUCE 8.0.12 automatically. Add `-DJUCE_SOURCE_DIR=/path/to/JUCE` to the configure command to use a local copy.

```sh
cmake -S . -B build -G "Unix Makefiles" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build --target TakesLyricsAppBundle --parallel
./scripts/sign-macos.sh "build/Takes Lyrics.app"
```

The result is `build/Takes Lyrics.app`, which contains the AUv3 extension. Move it to Applications and reopen Logic Pro.

## Network and project data

Local file import and playback sync work offline. Online search sends the song title and artist you submit to the lyrics providers, and fetching lyrics sends the chosen song ID. You can edit a title copied from the Logic track name before searching. The plugin passes audio through and stores lyrics and timing settings with its Logic project state. It does not upload project files or audio. Third-party lyrics services may change.

## License

Takes Lyrics is licensed under [GNU AGPL-3.0](LICENSE). See [Third-party notices](THIRD_PARTY_NOTICES.md) for JUCE and bundled third-party code.
