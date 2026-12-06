# Lichii Xperie 自 build-24 以来的更新

基线为 `nx2-experimental` 上一次成功发布的 [build-24](https://github.com/shangmaumau/Lichii/releases/tag/build-24)，对应提交 `461792f131`。本次记录相同分支的界面改动和已合并的上游更新。

## 主页与游戏库

- **PS Exp 和 Switch Exp**。封面横栏一直延伸到窗口边缘，两端留出滚动内距。鼠标可以点选任意封面。PS Exp 用手柄浏览时，当前封面放大后通常停在左起第二格，列表开头使用第一格。启动游戏后封面移到前面，缩小封面时「游戏进行中」随封面一起缩小。
- **新版主页**。完善大标题避让、封面网格与树形列表、排序和封面尺寸选择器、搜索、状态栏及手柄焦点路线。进入选择器时，焦点落在当前生效的选项上。
- **封面与加载**。方形封面与宽幅宣传图分别取用，已缓存的高清封面也用于属性页和启动加载。各展示模式使用与真实内容匹配的扫描占位，并在目录有内容时优先聚焦可操作条目。

## 手柄、键盘与文件浏览

- **统一焦点和声音**。鼠标悬停移动框线，点击确认选项。手柄方向键浏览，确认或右键进入子项。一个界面同一时间只显示一处框线。游戏列表采用 150 ms 起连发、30 ms 一步，滑杆首次按下走一步，300 ms 后每 50 ms 一步。实际步进逐步发声，下一声起播时短渐隐上一步尾音。
- **设置与窗口**。完善个人账户、头像、快捷键、触控映射、弹窗和文件操作的手柄路径。恢复 Windows 主窗口空白处拖动，修正窗口边缘、浅色刷新图标及屏内键盘的底栏和收起按钮。
- **文件浏览器**。目录枚举和头像预览在独立进程中读取。手柄可按 A 下钻、B 返回上一级并恢复焦点、X 退出、Y 标记多选。头像文件支持侧边预览，固件头像的框线贴合图像边缘。文件系统读取卡住时仍可返回、换盘或关闭。
- **语言与高分屏**。继续补齐简体和繁体中文界面，覆盖新主页、设置、弹窗、文件选择和键盘相关文字。修正窗口缩放后搜索栏、框线、封面和按钮的显示。

## 合入的上游更新

本周期进行了六次上游合并，共带入 193 个此前未包含的上游提交。

- **输入和系统服务**。加入 Joy-Con 2 鼠标位移、接触检测、按键和双手模式，改进 Joy-Con 2 配对及各 applet 的控制器状态分发。Windows 对部分有线 Xbox 360 控制器跳过 SDL 的 libusb 初始化。修复输入回调更新、SDL 音频引用、内存文件边界和 Host1x 视频设备销毁。 [#2948](https://github.com/zortos293/Lichii/pull/2948) · [#2949](https://github.com/zortos293/Lichii/pull/2949) · [#2970](https://github.com/zortos293/Lichii/pull/2970) · [#2941](https://github.com/zortos293/Lichii/pull/2941) · [#2925](https://github.com/zortos293/Lichii/pull/2925) · [#2622](https://github.com/zortos293/Lichii/pull/2622)
- **Vulkan、纹理和着色器**。修复查询扫描和重置时的边界、共享 staging pool 并发、稀疏纹理重载、FSR 1 边缘采样以及原生 task／mesh 输出边界。改进批量常量上传、原生计算着色器的本地内存分配及位域常量折叠。macOS 的 MoltenVK 包含合作矩阵更新。 [#2876](https://github.com/zortos293/Lichii/pull/2876) · [#2879](https://github.com/zortos293/Lichii/pull/2879) · [#2910](https://github.com/zortos293/Lichii/pull/2910) · [#2893](https://github.com/zortos293/Lichii/pull/2893) · [#2822](https://github.com/zortos293/Lichii/pull/2822) · [#2823](https://github.com/zortos293/Lichii/pull/2823) · [#2991](https://github.com/zortos293/Lichii/pull/2991)
- **桌面、数据和命令行**。游戏库先读缓存，再在后台核验。数据管理器在界面线程更新进度，Windows 更好地处理 UTF-8 路径，新版界面改进标题栏、缩放和菜单。GUI 的 `--help`／`--version`、GDB 端口、命令行显示器和 OpenGL 上下文也有修正。 [#2848](https://github.com/zortos293/Lichii/pull/2848) · [#2954](https://github.com/zortos293/Lichii/pull/2954) · [#2961](https://github.com/zortos293/Lichii/pull/2961) · [#2942](https://github.com/zortos293/Lichii/pull/2942) · [#2959](https://github.com/zortos293/Lichii/pull/2959) · [#2963](https://github.com/zortos293/Lichii/pull/2963)
- **网络和 applet**。改进默认网卡选择、联机信息显示及 ENet 包大小，Nextendo 联机使用正常游戏速度。缺少低层 applet 系统归档时回落至高层实现，并补充错误信息。 [#2841](https://github.com/zortos293/Lichii/pull/2841) · [#2850](https://github.com/zortos293/Lichii/pull/2850) · [#2835](https://github.com/zortos293/Lichii/pull/2835) · [#2967](https://github.com/zortos293/Lichii/pull/2967)

本地 Windows x64 构建通过。用虚拟手柄和独立 Qt 窗口复测了目录切换、慢盘读取、头像预览和 PS Exp 的状态标签缩放；各平台发布包由 GitHub Actions 构建。
