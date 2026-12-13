# Takes Lyrics

给 Logic Pro 用的开源 AUv3 歌词提词器。把它插到音轨或辅助总线上，歌词会跟随工程播放头滚动，适合录唱和排练。

## 安装

1. 打开 [Releases](https://github.com/shikeven4912-sketch/takes-lyrics/releases)，下载 Apple Silicon 安装包并解压。也可以按下面的步骤从源码构建。
2. 将 `Takes Lyrics.app` 拖到「应用程序」文件夹。
3. 重新打开 Logic Pro，在需要的通道条的「音频效果」中选择 **Keven Studio → Takes Lyrics**。

当前构建和验证针对 **Apple Silicon（arm64）**。发布包使用本地签名，未经 Apple 公证。若 macOS 拒绝打开预编译包，可以在本机从源码构建并签名。

## 使用

- 点「导入歌词」，或把本地 **LRC、SRT、QRC、YRC** 文件拖进插件。QRC、YRC 含逐字时间标签时，每个字按原有起始时间和时长高亮。
- 点「搜索歌词」，输入歌名和歌手，从 QQ 音乐或网易云音乐选择版本。搜不到逐字歌词时，可以选择可用的逐行版或导入本地文件。
- 「项目起点」以工程时间零点对齐。「从播放头对齐」把当前播放头位置设为歌词起点。想对齐某个片段时，先把播放头移到片段左边缘，再点击按钮。
- 用「−100 ms」和「+100 ms」微调歌词。可以上下滚动查看前后句，再点「返回当前歌词」恢复跟随。插件窗口可直接拖动外边框调整大小。
- 前奏或符合时长条件的间奏会显示三个倒计时点。最后一个点消失后留白一秒，首字开始高亮。

## Logic 中的取位

插件通过 AUv3 读取 Logic 提供的工程时间，并将收到的音频原样传递。普通 AUv3 无法直接读取片段左边缘。单轨停播时，Logic 可能暂停调用这条轨道上的插件，移动播放头后就可能取不到新位置。此时可先播放到目标位置再取位，或将插件挂到能在停播时持续更新位置的辅助总线上。

插件运行不需要配置 MIDI，也不需要授予 macOS「辅助功能」权限。

## 构建

需要 Apple Silicon Mac、Xcode 或 Xcode 命令行工具，以及 CMake 3.22 以上。默认构建会下载 JUCE 8.0.12，也可以在第一条 CMake 命令里加 `-DJUCE_SOURCE_DIR=/path/to/JUCE` 使用本地副本。

```sh
cmake -S . -B build -G "Unix Makefiles" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build --target TakesLyricsAppBundle --parallel
./scripts/sign-macos.sh "build/Takes Lyrics.app"
```

产物是 `build/Takes Lyrics.app`，内嵌 `Takes Lyrics.appex`。签名脚本先签名扩展，再签名 App，最后验证整个包。将构建产物移到「应用程序」后重新打开 Logic Pro 即可加载。

## 网络与项目数据

导入本地文件和歌词同步可离线运行。在线搜索会把输入的歌名、歌手发给相应歌词服务，下载时会发送所选歌曲的标识。搜索框可能从当前轨道名预填歌名，你可以在搜索前修改。插件不上传工程或音频。歌词内容和对齐参数随插件状态保存在 Logic 工程里。第三方歌词服务可能发生变化，本仓库不分发歌曲或歌词素材。

## 许可证

项目源码使用 [GNU AGPL-3.0](LICENSE)。JUCE 和随仓库附带的第三方代码见 [第三方许可](THIRD_PARTY_NOTICES.md)。
