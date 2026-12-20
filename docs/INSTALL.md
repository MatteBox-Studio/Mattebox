# 安装 / 打包说明

> Windows 版和 Linux 版分开写，别混在一起。Windows 版以 CC 的 Windows
> 机器为准；Linux 版以 Debian 13（CC 的客户机）为准。本地 Ubuntu 24.04
> 首跑见 `docs/TEST_REPORT.md` 第 27 轮——Linux 构建目前被模板门禁挡住，
> 正式打包流程还没在 Linux 上跑通。

## 成品长什么样（两个版本一样）

解压后的发行包根目录只有 2 项（模板规矩，`dev/tools/package_release.py`
会强制校验）：

```
MatteBox[.exe]      启动器（FrameLauncher，真正程序在 runtime/ 里）
runtime/            其他所有东西
```

`runtime/` 里面（按 `package_release.py` 的 staging 顺序）：

- `runtime/MatteBox[.exe]`——真正的程序本体；
- `runtime/bridge/mattebox_bridge.py`——Python 业务桥入口（C++ 侧
  `bridgeScriptPath()` 按“程序本体所在目录”找 `bridge/`，所以桥脚本
  跟程序本体一起放在 `runtime/` 里，不在启动器旁边）；
- `runtime/modules/<模型>/`——各模型的环境 + runner（缺哪个文件夹，
  只灰掉那一页）；
- `runtime/models/<模型>/`——各模型的权重（和 `modules/` 分开）；
- `runtime/common/`——公用 Python 环境（打包时带上；没带就用系统 Python）；
- `runtime/plugins/`、`runtime/lib/`（仅 Linux：Qt 插件和 Qt 自带库，
  已用 patchelf 把 rpath 指到 `$ORIGIN/...`，不用装 Qt 也能跑）；
- `runtime/branding/`、`runtime/licenses/`、`runtime/defaults/`、
  `runtime/ui_runtime/config/ChangeLog.md`——品牌图、许可证、默认配置。

用户数据（配置、日志、精修备份）只在启动后生成于程序根目录的 `config/`。

## Windows 版（正式用）

1. 装 Qt 6.11 + MSVC 2022。模板要求 Qt 6.11，构建工具是
   `dev\tools\build_windows.cmd`，不要直接调 `cmake --build`。
   打包脚本认 `C:/Qt/6.11.1/msvc2022_64`，`windeployqt` 会把
   Qt6*.dll、平台插件、TLS（系统 `qschannelbackend.dll`）打进包里。
2. 装 Python 3.10/3.12（64 位），加进 PATH。
3. 克隆仓库：
   ```
   git clone https://github.com/cc-silence/Aikey.git
   cd Aikey
   ```
4. 从本地模板仓库复制 `dev/third_party` 的二进制（7zip 的 7z.dll/7z.exe）和
   `ui_runtime/resources` 的图标，否则 CMake 配置会失败。
5. 构建：
   ```
   dev\tools\build_windows.cmd
   ```
   构建日志在 `build/compile.log`。
6. 打包：`dev\tools\package_windows.cmd`，最终包在 `dist/`。
   解压后只有两项：启动器 + `runtime/` 目录。第一次启动后在根目录生成 `config/`。
7. C++ 运行时：MSVC 2022 的 `VC143.CRT`（`VCToolsRedistDir` 环境变量
   指向的目录，打包时拷进包里），用户机器不用另外装。
8. **PyTorch / CUDA**：模型推理要 GPU。CC 的机器是 RTX 5060 Ti：
   PyTorch + CUDA 驱动装在 `modules/<模型>/` 各自的环境里，不用全局装；
   没有 NVIDIA 显卡的机器只能跑界面、不能跑推理。5060 Ti 要用新版
   PyTorch（带 CUDA 12.8 以上），老版认不出 50 系显卡。
9. **ffmpeg**：导入解帧、导出、MP4 预览都要。Windows 版优先用
   `imageio-ffmpeg` 自带的 ffmpeg.exe；没有就找系统 PATH 里的 ffmpeg。

### 本机预览（Windows，不打包，开发调试用）

改代码时不用打包，编完直接看：

1. 编译：`dev\tools\build_windows.cmd --sdk-qt --target MatteBox --target FrameLauncher`
2. 改 `dev\tools\preview_status.py` 顶部的 `LATEST_BUILD`（编译时间）和
   `LATEST_CHANGE`（这次改了什么）；
3. 双击 `code\run_mattebox_preview.cmd`。

脚本只启动 `build/sdk/MatteBox.exe`（唯一算“最新版”的预览程序），启动前打印
程序位置、本次改动、编译时间，并核对源码有没有比 exe 新：改了没编译就报警并给出
编译命令，避免对着旧界面看效果。

`run_mattebox_preview.cmd` 保持纯 ASCII（cmd.exe 解析 UTF-8 批处理会把中文读串行），
所有中文提示由 `dev\tools\preview_status.py` 打到控制台。
`build\` 下其他目录（`sdk-font-size\`、`sdk_tracking\`、`sdk-amate-*\`）是历史隔离
构建，不是最新版。

## Python 环境（两个版本一样）

```bat
pip install -r runtime/common/requirements-common.txt
pip install -r modules/sam2/requirements.txt
pip install -r modules/matanyone2/requirements.txt
pip install -r modules/vitmatte/requirements.txt
```

另外要装的：

```bat
pip install git+https://github.com/facebookresearch/sam2.git
git clone https://github.com/pq-yang/MatAnyone2
cd MatAnyone2 && pip install -e .
```

程序找 Python 的顺序（`ui_runtime/cpp/main.cpp`，跨平台）：
`MATTEBOX_PYTHON_EXE` 环境变量 → `runtime/common/python.exe` →
`runtime/common/python/python.exe` → `runtime/common/bin/python3` →
系统 `python3` → `python`。

## 模型（两个版本一样）

模型权重不随代码发布。打开软件 → 菜单「模型管理 → 打开模型管理」，按
[MODEL_MANAGER.md](MODEL_MANAGER.md) 下载。只拷 `MatteBox.exe` + `core/`
去联网电脑也能下（`core/` 是下模型用的小内核文件夹，不是发行包）。

## Linux 版

- **系统**：Debian 13 x86-64（CC 的客户机；打包脚本写的是“built on
  Debian 12 (glibc 2.36)”——在 Debian 13 上验证前先注意 glibc 版本差）。
- **Qt**：Qt 6.8.2 官方 SDK（`~/Qt/6.8.2/gcc_64`，用 `aqtinstall` 下，
  见 `dev/tools/build_environment.py` 的 `linux_qt_sdk()`；系统 apt 的
  qt6-base-dev 6.4.2 版本不对、也没有 `Qt6GuiPrivate` 的 CMake 配置，
  编不了）。
- **编译**：`QT_PREFIX=$HOME/Qt/6.8.2/gcc_64 python3 dev/tools/build_linux.py`
  （模板规矩：走模板工具，不要直接 `cmake --build`）。
  构建前要先把 `dev/third_party/` 补全（openexr/imath/qwindowkit/miniz/
  7zip 的源码或二进制，见 `dev/tools/import_openexr.py`、
  `dev/tools/import_archive_tools.py`）和 `ui_runtime/resources/` 的
  图标/品牌图从模板仓库拷回来，否则 CMake 配置失败。
- **系统依赖**（打包后的程序运行时还要）：X11/XCB 或 Wayland、
  fontconfig/freetype、OpenGL/EGL、OpenSSL 3（`SYSTEM-REQUIREMENTS.txt`
  会写进包里）。Qt 本身和 Qt 自带的库打进包里，不用装 Qt。
- **Python**：和 Windows 版一样，`runtime/common/bin/python3` 优先，
  没有就找系统 `python3`。Linux 上系统 Python 3.12 就能跑桥（实测）。
- **PyTorch / CUDA**：Linux 上同样走 `modules/<模型>/` 各自的环境；
  有 NVIDIA 显卡 + 驱动才能跑推理；本机（无显卡、无 torch）只能跑界面。
- **ffmpeg**：系统里要有 `ffmpeg`（`apt install ffmpeg`），或
  `imageio-ffmpeg` 自带的；导入解帧和 MP4 预览都靠它。
- **打包命令**（Linux 上）：`dev/tools/package_release.py`（`--profile
  linux-x64`），出 `.tar.xz`，解压后直接跑 `./MatteBox`，
  不用装 Qt SDK、不用装 Python 运行时。
  ⚠️ 注意：截至 2026-12-10，这个打包流程还没在 Linux 上真正跑通——
  构建先被模板门禁挡住（见 TEST_REPORT 第 27 轮），`package_release.py`
  的 Linux 分支（patchelf、strip、SYSTEM-REQUIREMENTS.txt）只读过代码，
  没实测过。不要直接发给别人，先在 Debian 13 上把打包 + 解压 + 运行
  全流程跑一遍。

## 双版本核对结果（2026-12-10，第 27 轮）

- Python 侧干净：路径全用 `os.path.join` / `pathlib`，没有反斜杠、
  没有盘符、没有 `.exe` / `.dll` / 注册表 / win32 调用、没有
  `shell=True` / `os.system` / `os.popen`；ffmpeg 全是参数列表调用；
  临时文件全走 `tempfile.gettempdir()`（Windows 上是 `%TEMP%`）。
- C++ 侧 Windows-only 代码都有 `#ifdef Q_OS_WIN` /
  `#elif defined(Q_OS_LINUX)` 守卫（`archive_process.cpp`、
  `background_process.cpp`、`desktop_shortcut_service.cpp`、
  `application_identity.cpp`）；Linux 分支走 signal / XDG 等对应实现。
- 已修的小问题：`main.cpp:101`、`mattebox_bridge_client.cpp:44` 的
  报错文案原来写“MatteBox.exe 旁边没有 runtime/common 里的 Python”，
  Linux 上会让人看不懂，已改成平台中性的“程序旁边没有……”。
- 没发现只能在 Windows 上跑、Linux 上跑不了的业务逻辑。Linux 上
  真正缺的是**构建门禁**（模板的控制/组件/交互/外观四道门禁在 Phase 1
  的代码上就过不了，Windows 构建同样过不了——不是 Linux 特有的），
  和**真实模板资源**（`ui_runtime/resources/` 的图标、品牌图、窗口阴影、
  色轮；本地占位图只能用来截图，不能发版）。
