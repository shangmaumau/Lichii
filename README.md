<!--
# SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
# SPDX-License-Identifier: GPL-3.0-or-later

# SPDX-License-Identifier: GPL-2.0-or-later
-->

<p align="center">
  <img src="dist/branding/lichii_icon_with_logo.png" alt="Lichii" width="600">
</p>

# Lichii Xperie

[下载 Xperie · Downloads](https://github.com/shangmaumau/Lichii/releases) · [桌面功能 · Desktop features](#desktop-features) · [更新记录 · Changelog](docs/releases/nx2-experimental-since-build-24.md) · [上游 Lichii](https://github.com/zortos293/Lichii)

**Lichii Xperie** 是面向大屏和手柄操作的 Lichii 分支。打开「视图 → 游戏列表模式」，可在 **PS Exp、Switch Exp、新版主页和树景视图** 之间切换。

- **游戏库与宣传图**　PS Exp 放大当前封面，在背景展示游戏宣传图。Switch Exp 用等大的封面横向浏览。新版主页支持用手柄在启动按钮、排序、封面网格和树景列表之间移动。封面和宣传图可以分别获取、缓存和替换。
- **手柄与屏内键盘**　从选择游戏到切换用户、修改设置、浏览文件夹，都可以用手柄操作。屏内键盘支持拼音、五笔和注音。鼠标和手柄共用一个焦点框。
- **高分屏与中文界面**　封面、文字、焦点框和键盘随显示缩放调整。支持简体中文、繁體中文。下方是 Windows 200% 缩放下的窗口截图。

Windows 用户请从[本分支的发布页](https://github.com/shangmaumau/Lichii/releases)下载完整 ZIP，解压后运行 `lichii.exe`。应用内更新目前指向上游 Lichii，请从本仓库下载后续 Xperie 版本。

Lichii Xperie is the `nx2-experimental` branch of this Lichii fork. It adds console-style game libraries and a controller-driven desktop interface to Lichii, an experimental Nintendo Switch and Switch 2 emulator. The branch incorporates upstream fixes from Lichii and inherits work from Eglantine, Eden, yuzu, and Sudachi.

## Desktop features

### PS Exp and Switch Exp

**PS Exp** expands the current cover, displays a full-window promotional image, and puts launch controls and play history on the same screen. **Switch Exp** keeps covers at a consistent size and provides a direct route to the full library. Both support mouse, keyboard, and controller navigation.

![PS Exp with an expanded game cover, promotional background, launch controls, and play history](docs/img/xperie/ps-exp.webp)

![Switch Exp with a horizontal game shelf and a controller focus outline](docs/img/xperie/switch-exp.webp)

### New Home and game artwork

Xperie extends upstream Lichii's New Home with controller routes across the highlighted game, library filters, cover grid, and tree list. Search stays available from the library. Loading placeholders follow the dimensions of each library view.

The library can retrieve and cache square covers and wide promotional images separately. Covers are used throughout the library, Properties, and loading screens. PS Exp uses the promotional image as a background when one is available. Per-game artwork can also be added from the desktop.

![New Home in Simplified Chinese with a highlighted title, console filters, and a cover grid](docs/img/xperie/new-home-zh-cn.webp)

### High-DPI display and controller navigation

Desktop layouts, covers, focus outlines, and the on-screen keyboard scale with the display. The Windows gallery shows application windows with a demo library at 200% display scaling.

Controller navigation covers the main libraries, menus, settings, profile management, and file and folder dialogs. The file browser shows its button controls and reads folders and image previews in the background so browsing stays responsive during slow reads.

![Settings in Traditional Chinese at 200% scaling with a controller focus outline](docs/img/xperie/controller-settings-zh-tw.webp)

### On-screen keyboard and Chinese translations

The built-in keyboard works with both a controller and a mouse. It supports Pinyin, Wubi, Zhuyin, and Latin layouts. Simplified and Traditional Chinese are available across the desktop interface, including the home screens, settings, menus, and file browser.

![Simplified Chinese on-screen keyboard with Pinyin, Wubi, and controller button hints](docs/img/xperie/onscreen-keyboard.webp)

## Downloads and setup

Download and update Xperie from [this fork's releases page](https://github.com/shangmaumau/Lichii/releases). The in-app updater currently points to [upstream Lichii releases](https://github.com/zortos293/Lichii/releases). The [Lichii compatibility website](https://lichii.zortos.me) hosts community reports. See the upstream report about [unaffiliated download sites](https://github.com/zortos293/Lichii/issues/545).

Linux ARM64 now ships only the standard AppImage and tarball. If no update appears on an older ARM64 PGO build, download the standard ARM64 package from the releases page.

On Windows, extract the entire build archive and run **lichii.exe**. Use homebrew you have permission to run, or your own games and system files dumped from a console you own, where permitted by applicable law. Games, keys and firmware are not included. The project does not provide download sources for them. Owning a console or game does not by itself establish permission to bypass access controls or redistribute its files.

### Existing saves and settings

Lichii uses its own profile: `%APPDATA%\lichii` on Windows, and the `lichii` directories under `$XDG_DATA_HOME`, `$XDG_CONFIG_HOME` and `$XDG_CACHE_HOME` on Linux and macOS. Without XDG overrides, these are `~/.local/share/lichii`, `~/.config/lichii` and `~/.cache/lichii`. An existing portable `user/` directory still takes priority and is not imported or changed by the wizard.

On the first non-portable GUI launch, Lichii offers to import Eden and other detected emulator profiles. Back up `%APPDATA%\eden` first on Windows, or the old data, config and cache directories on Unix, and close the source emulator. Choose **Keep Old Data** to copy without changing the source, then check your saves and relaunch. Existing destination data is retained in backup directories rather than merged. Move also retains a source backup until you remove it yourself; Link deliberately shares settings and saves. Paths outside the imported data root remain shared and unchanged. An interrupted import offers recovery on the next launch. `eden-cli`, including `--help` and `--version`, refuses to initialize configuration until you import or explicitly choose **Start fresh** in the GUI.

## Compatibility and issue reports

Compatibility and performance vary by game, hardware and driver. Rendering errors, stutters and crashes remain possible. Passing automated tests does not establish that a game renders correctly, and this project makes no universal frame-rate guarantee.

Browse [community compatibility reports](https://lichii.zortos.me/reports) for results with each player's build and setup.

Desktop reporting requires a build containing [PR #303](https://github.com/zortos293/Lichii/pull/303) and is not available in build 88. In builds that include it, play and stop a Switch 2 game, then right-click that game and choose **Submit compatibility report**. Only the latest session in the current Lichii process is eligible.

Confirm the matching website catalog entry and review the editable machine, game, setup, and enabled add-on details prefilled where available. Check the public preview and give explicit consent before submitting. Nothing uploads automatically, and the native v1 reporter does not read or upload logs or files.

For a problem that also occurs in the original Lichii build, include the following details in an [upstream issue](https://github.com/zortos293/Lichii/issues).

- The exact build, game version, CPU, GPU and driver version.
- Relevant settings and steps to reproduce the problem.
- A screenshot and the log from the affected session, after checking it for personal information.

Do not upload game files, keys, firmware or private account information. Bug bundles, GPU traces, shader dumps, pipeline caches and crash dumps can also contain game data. Do not attach them to public reports; ask a maintainer for handling instructions before sharing them. Plain-text logs should be checked for sensitive information before posting.

## Building and contributing

See the [build guide](docs/Build.md), [user documentation](docs/user/README.md) and [coding guidelines](docs/Coding.md). Some inherited documentation and internal build target names still use upstream names. The GUI build target is `lichii`; its output is `lichii.exe` on Windows and `lichii` on other desktop platforms.

Keep changes focused and distinguish code-level checks from actual gameplay testing.

## Artwork
Art created by YOB (yobslab)
The supplied Lichii logo, icon and library artwork are in [dist/branding](dist/branding). Windows, Linux and macOS icon resources are generated from that artwork by [Generate-LichiiIcons.ps1](tools/Generate-LichiiIcons.ps1).

## Credits and license

Lichii inherits the work of the Eglantine, Eden, yuzu and Sudachi projects and their contributors, including Eglantine's original developer Camille LaVey. Upstream attribution and third-party license obligations continue to apply.

See [LICENSE.txt](LICENSE.txt) and the source files for applicable license terms.
