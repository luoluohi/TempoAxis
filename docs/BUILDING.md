# 从源码构建 TempoAxis

TempoAxis 的构建目标为 Windows x64。源码包含 Qt 扩展、Lua 桥接脚本、安装器、打包工具和离线测试。编译及运行 CTest 不需要安装 Resolve 或 MuseScore。

## 工具链

- Visual Studio 2022 或更高版本的 MSVC x64 C++ 工具链和 Windows SDK，包含资源编译器 `rc.exe`
- CMake 3.21 或更高版本、Ninja 和 PowerShell 7
- Qt **5.15.2** 的 MSVC 2019 x64 SDK。需要 Qt Core、Gui、Widgets、Concurrent、Test、`QtZlib/zlib.h`、`moc.exe` 和 `offscreen` 平台插件

使用独立的 Qt 开发包。安装器不携带 Qt 库，扩展运行时使用 Resolve 已加载的 Qt。目标版本和加载条件见 [README](../README.md)。

## 编译与打包

在 x64 开发者 PowerShell 中进入仓库根目录。`QTDIR` 指向包含 `bin`、`lib` 和 `include` 的 Qt SDK 根目录。以下路径仅作示例。

```powershell
$env:QTDIR = 'C:\Qt\5.15.2\msvc2019_64'
.\tools\package.ps1
```

`package.ps1` 调用 `tools\build.cmd`，依次完成 CMake 配置、Release 编译、CTest 和文件暂存。构建目录为 `.work\build`，暂存目录为 `.work\stage`。构建脚本不会向当前用户的 Resolve 目录安装文件。

只编译和运行测试时可执行 `.\tools\build.cmd`。在源码与暂存文件一致的情况下，`.\tools\package.ps1 -SkipBuild` 可单独重新打包。编译并行度由 `CMAKE_BUILD_PARALLEL_LEVEL` 控制，默认值为 4。

| `dist` 中的产物 | 内容 |
| --- | --- |
| `TempoAxisSetup.exe` | 包含扩展及脚本资源的安装器 |
| `TempoAxis-<版本>-Windows-x64.zip` | 安装器、说明文档、许可证及第三方声明 |
| `TempoAxis-<版本>-Source.zip` | 按 `tools/source-files.txt` 收集的源码、测试与文档 |
| `SHA256SUMS.txt` | 以上三个文件的 SHA-256 摘要 |

版本号在 `CMakeLists.txt` 中声明。新增源码或文档时需要同步更新发布清单。打包工具会重新打开两个归档，核对文件数量和每个条目的内容摘要。

## 测试

在首次构建后，以下命令可重复运行离线测试。`ctest` 使用合成谱面、模拟的时间线控件和脚本进程，覆盖谱面读取、时间换算、绘制、定位、实例生命周期、连接恢复、时间线隔离与播放状态下的交互。安装器测试通过单独的子进程将应用数据目录指向构建目录下的临时位置。

```powershell
$env:Path = "$env:QTDIR\bin;$env:Path"
ctest --test-dir .work\build -C Release --output-on-failure
.\tests\stage_test.ps1
```

常规安装和卸载测试会触发安装器的进程检查，运行前需要关闭 Resolve。

```powershell
.\tests\installer_test.ps1
```

Lua 桥接测试可选用 Resolve 附带的脚本解释器。该测试通过模拟对象检查脚本协议及标记操作。以下示例使用默认安装路径。

```powershell
$resolve = Join-Path $env:ProgramFiles 'Blackmagic Design\DaVinci Resolve'
& "$resolve\fuscript.exe" -l lua "$PWD\tests\bridge_test.lua"
```

离线测试不覆盖特定 Resolve 版本的内部控件布局、实际播放行为和脚本访问权限。宿主适配变更还需在对应版本中核对检查器、时间尺、播放与时间线切换。

## 代码结构

| 文件 | 职责 |
| --- | --- |
| `src/archive.cpp`、`src/score.cpp`、`src/timebase.cpp` | 读取 MSCZ / MSCX，展开演奏顺序，换算小节、拍点和帧时间码 |
| `src/entry.cpp`、`src/controller.cpp` | Qt 入口、剪辑页绑定、项目与时间线状态管理 |
| `src/widgets.cpp`、`src/ruler.cpp`、`src/layer.cpp` | 检查器、小节输入、坐标换算及时间尺绘制 |
| `src/bridge.cpp`、`runtime/Bridge.lua` | 通过本地脚本进程访问当前时间线 |
| `runtime/TempoAxis.scriptlib`、`runtime/TempoAxis.lua.in` | 自动及手动加载入口 |
| `installer/` | 用户级安装器与嵌入资源定义 |

## 可选诊断

扩展启动时若发现 `%LOCALAPPDATA%\TempoAxis\Runtime\TempoAxis.profile`，会在同一目录生成 `TempoAxis-profile.csv`。该选项默认关闭。移除开关文件并重启 Resolve 后停止采集。`tools/profile_report.py` 使用 Python 3 标准库读取已生成的事件文件。

```powershell
python .\tools\profile_report.py "$env:LOCALAPPDATA\TempoAxis\Runtime\TempoAxis-profile.csv"
```

事件文件可能包含时间线位置和操作时间。共享诊断信息前应检查其中的项目数据。
