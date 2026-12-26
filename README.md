# Clash 自动测速切换（ClashAutoSwitch）

用纯 C 语言（Win32 API）编写的 Windows 10/11 便携工具：自动发现本机 Clash 控制接口，识别当前机场/配置和全部真实节点，先做整组延迟预检，**只对延迟最短的前 N 个候选节点（默认 5 个，当前节点自动纳入比较）实测下载带宽**，然后自动把 Clash 切换到其中带宽最快的节点。默认**每 60 秒**测一轮、每个候选节点每次下载 **1 MB**，测速间隔、候选数和单次大小都可以在界面里直接调整。适合节点很多的大订阅，避免每个节点都下载测速文件造成大量流量消耗。

> **v1.1.0 更新**：新增「延迟预筛 + 候选短名单」。例如 77 个节点的订阅，默认只实际测延迟最短的 5 个节点，其余 72 个只显示延迟并标记「候选外」，不再逐个下载；测速流量约从 77 MB/轮 降到 5 MB/轮（按 1 MB/节点计算）。

- 单文件绿色版：`ClashAutoSwitch.exe`，约 300 KB，静态编译，不依赖 .NET / VC++ 运行库 / Python。
- 原生 Win32 图形界面 + 系统托盘，中文界面，支持高 DPI。
- 无需修改 Clash 配置或订阅，只通过 Clash 自己的本地控制接口操作。
- 支持切换机场/配置后自动重新识别节点，并在测速中途检测到切换时立即中止旧轮、按新配置重新测速。

## 下载

- 直接下载便携版（Windows 10/11 64 位）：[GitHub Releases](https://github.com/xpc188william-ctrl/ClashAutoSwitch/releases/latest) → 下载 `ClashAutoSwitch-win64.zip`，解压即用。
- Android 手机版（Clash Auto Select）：[GitHub Releases](https://github.com/xpc188william-ctrl/ClashAutoSwitch/releases/latest) → 下载 `ClashAutoSelect-android.apk`，安装到手机即可（需要 Android 8.0 及以上，并配合 Clash Meta for Android 使用，详见下文「Android 手机版」）。
- 源码仓库：[xpc188william-ctrl/ClashAutoSwitch](https://github.com/xpc188william-ctrl/ClashAutoSwitch)

## Android 手机版（Clash Auto Select）

同一套「延迟预筛 + 候选短名单」逻辑的安卓原生实现，源码在 `android/`，界面为原生 Android View（无 AndroidX 依赖），包名 `com.clashautoswitch.app`，应用名 **Clash Auto Select**，最低 Android 8.0（API 26），targetSdk 34。

### 手机端前置条件

1. 手机上安装并运行 **Clash Meta for Android（cmfa）**，导入订阅并打开连接。
2. 在 Clash Meta 中开启外部控制接口：**设置 → 覆写（Override）→ 外部控制器（External Controller）填 `127.0.0.1:9090`**，然后停止再重新启动 Clash 使配置生效。
   - 也可以直接改 Clash Meta 的配置，使 `external-controller: 127.0.0.1:9090`；`mixed-port` 默认 7890，程序会自动读取 `/configs` 里的实际端口。
   - 本程序只连接手机本机的 `127.0.0.1` 控制接口，不对外网暴露。
3. 手机策略组的 `MATCH` 规则需要指向一个 `Selector` 组（花云订阅默认 `MATCH → FlowerCloud·花云` 就是 Selector），程序会操作该组；全局模式下操作 `GLOBAL`。

### 安装

- 方式 A：把 `ClashAutoSelect-android.apk` 传到手机，点击安装（允许「安装未知来源应用」）。
- 方式 B（已开启 USB 调试）：`adb install -r -g ClashAutoSelect-android.apk`，然后 `adb shell am start -n com.clashautoswitch.app/.MainActivity`。

### 功能与默认值

- 默认 **每 60 秒**一轮，**候选数 5**（延迟最短的前 5 个进入带宽测速，当前节点不在前 5 时自动加入比较），**单次测速 256 KB**（手机流量更省；可在界面改成 KB/MB），测速地址默认 `https://speed.cloudflare.com/__down?bytes={bytes}`。
- 自动发现 Clash 控制接口（`127.0.0.1:9090` 优先，并探测 9097/9091/9092/9093/9099），读取 `/version`、`/configs`、`/rules`、`/proxies` 识别当前配置与策略组。
- 每 2 秒检查一次配置、策略组和节点列表：切换机场/配置或 Clash 重启后自动重新识别并按新配置测速；测速中途配置变化会立即中止旧轮。
- 延迟预检（`/group/{组}/delay`）后只测候选短名单，其余节点显示延迟并标记「候选外」，不消耗测速流量；所有候选失败时自动恢复测速前的选择，不会把 Clash 留在不可用节点上。
- 前台服务运行（常驻通知含「立即测速 / 停止」按钮），持有部分 WakeLock；界面按钮：立即测速并切换 / 暂停（继续）自动测速 / 停止（开始）自动测速 / 保存设置。
- 设置项：测速间隔（5–86400 秒）、候选数（1–512）、单次测速大小（64 KB–50 MB，KB/MB 单位按钮切换）、测速地址；键盘输入完成后按「完成」即可直接保存并收起键盘。
- 日志标签为 `ClashAutoSelect`，可用 `adb logcat -s ClashAutoSelect` 查看每轮预筛、候选数、逐个测速与切换结果。

### 省电与后台保活（华为/荣耀等机型建议设置）

- 系统设置 → 应用 → 应用启动管理 → Clash Auto Select：关闭「自动管理」，允许自启动、关联启动、后台活动。
- 电池优化中选择「不允许优化」/「无限制」；最近任务里给应用加锁，避免被一键清理。
- 已通过 ADB 加入电池优化白名单（测试机执行过）：`adb shell dumpsys deviceidle whitelist +com.clashautoswitch.app`。

### 构建 APK

源码不依赖 Gradle，使用 Android SDK 命令行工具直接打包：

```bash
cd android
bash build_apk.sh
# 产物：../build/ClashAutoSelect.apk
```

- 脚本默认工具链位于 `../build/android-toolchain/`（`jdk/jdk-17.0.21.1+2`、`sdk/build-tools/35.0.0`、`sdk/platforms/android-35/android.jar`），这些工具链文件不提交到仓库。
- 签名使用仓库内 `android/keystore.jks`（PKCS12，别名/密码均为 `clashautoswitch`，仅用于个人侧载，非应用商店签名）。

### 已知限制

- 依赖 Clash Meta for Android 的外部控制接口（`127.0.0.1:9090`），未开启时界面会提示未连接。
- 带宽测速走 `127.0.0.1:<mixed-port>` HTTP 代理；若 Clash 的混合端口/HTTP 端口被关闭则无法测速。
- 部分系统会限制后台网络或杀前台服务，请按上面的省电设置放行。
- 测速时策略组会被依次临时切换，持续几秒到十几秒；流量消耗 ≈ 候选数 × 单次大小（默认 5 × 256 KB ≈ 1.25–1.5 MB/轮，约 75–90 MB/小时）。

## 一、快速开始

1. 保持 Clash 客户端运行（本机验证环境为 **Clash Verge Rev + verge-mihomo v1.19.21**）。
2. 双击 `ClashAutoSwitch.exe`。首次启动会在程序同目录生成 `config.ini` 和 `ClashAutoSwitch.log`。
3. 程序会自动发现 Clash 控制接口、读取当前配置，并立即开始第 1 轮测速。测速完成后会自动选中带宽最快的节点。
4. 关闭窗口默认只隐藏到系统托盘，自动测速仍在后台运行；要彻底退出，请右键托盘图标选择「退出」。

> 程序默认写入 EXE 同目录；如果目录不可写（例如放在 `C:\Program Files` 下），会自动改用 `%APPDATA%\ClashAutoSwitch\config.ini` 和同名日志。

## 二、界面说明

- **当前机场 / 配置**：从 Clash Verge 的 `profiles.yaml` 读取当前 profile 名称；其他客户端回退显示策略组名称。
- **当前节点**：Clash 当前实际选中的节点；测速完成后显示最快节点和实测带宽。
- **下次测速**：倒计时；测速中显示「测速中」，暂停时显示「已暂停」。
- **状态条**：实时显示预检、逐个测速进度、切换结果或错误原因，并在测速时显示进度条。
- **节点测速列表**：显示所有候选真实节点（自动排除“剩余流量/套餐到期”等信息节点），按「已测带宽从高到低 → 未测候选按延迟从低到高 → 不可用」排序；第 1 名绿色高亮并标记「★ 已切换」，当前节点蓝色高亮并标记「● 当前」；延迟可用但未进入前 N 个候选的节点显示延迟和「候选外」，不会下载测速文件。
- **测速设置**：
  - **测速间隔**：5 – 86400 秒，默认 **60 秒**。
  - **候选数**：1 – 512，默认 **5**。延迟预检后只让延迟最短的前 N 个节点进入实际带宽测速；当前节点如果不在前 N 个里也会自动加入比较（可在 `config.ini` 用 `include_current=0` 关闭）。
  - **单次测速大小**：每个候选节点每轮下载的数据量，64 KB – 50 MB，默认 **1 MB**（单位可选 KB / MB）。
  - **测速地址**：默认 `https://speed.cloudflare.com/__down?bytes={bytes}`；`{bytes}` 会替换为本次测速字节数，也可以改成固定文件地址。
  - 点击「保存设置」立即写入 `config.ini` 并生效；暂停状态下也会保存，不会误恢复测速。
- **按钮**：立即测速并切换 / 暂停（继续）自动测速 / 打开日志 / 保存设置。
- **托盘菜单**：显示主窗口、立即测速并切换、暂停（继续）自动测速、退出。

## 三、测速与切换逻辑

1. **识别机场与策略组**：读取 `/configs`（当前模式、混合端口）、`/rules`（`MATCH` 指向的策略组）、`/proxies`（所有策略组、节点、当前选择）。
   - 规则模式下优先操作 `MATCH` 指向的 `Selector` 策略组（例如名为「节点选择」「Proxy」或与机场同名的选择组）。
   - 全局模式下操作 `GLOBAL`。
   - 如果 `MATCH` 指向的是 `URLTest`/`Fallback`/`DIRECT` 等不可手动选节点的目标，会自动退回到「节点最多或与配置同名的 `Selector` 组」，并在界面用橙色提示。
2. **过滤非真实节点**：排除策略组、`DIRECT`/`REJECT` 等内置项，以及名称包含信息节点关键词的条目（默认：剩余流量、距离下次重置、套餐到期、官网、最新地址、公告、订阅等，可在 `config.ini` 的 `exclude_keywords` 中自定义）。
3. **延迟预检 + 候选短名单**：调用 `GET /group/{策略组}/delay`，一次性并发检测该组所有节点延迟；超时/不可用的节点直接标记「不可用」，不消耗测速流量。
   - 在可用节点中按延迟从低到高选出前 `candidate_count` 个（默认 5 个）作为带宽测速候选；
   - 如果当前节点是具体节点且不在前 N 个里，默认自动追加进候选（`include_current=1`），避免漏掉本来更快的当前节点；
   - 其余延迟可用但未入选的节点标记为「候选外」，本轮不下载测速文件；
   - 旧版内核不支持整组延迟接口时，会跳过短名单并退化为直接测速全部节点（日志会说明）。
4. **真实带宽测速**：只对候选短名单里的节点（N 个，或 N+1 个含当前节点）：
   - 通过 `PUT /proxies/{策略组}` 临时把策略组切到该节点；
   - 通过本机 Clash 的混合端口（`mixed-port`，本机为 7897）用 HTTP 代理下载测速文件，记录实际字节数和耗时，计算 `Mbps = 字节数 × 8 ÷ 耗时 ÷ 1,000,000`；
   - 超时、下载中断或下载不完整视为失败。
5. **切换到最快节点**：在已测候选里选出带宽最高的节点后再次 `PUT` 切换，并重新读取 `/proxies` 校验该策略组 `now` 已变成最快节点；校验失败或所有候选失败时会尽量恢复测速前的选择。
6. **下一轮调度**：默认每 60 秒开始一轮；如果一轮耗时超过间隔，会在本轮结束后约 1.2 秒开始下一轮（不会并发重叠测速）。

> 带宽数值包含建立连接/TLS 握手的耗时，属于相对保守的“实际体验带宽”，用于横向比较节点快慢；测速文件越大，结果越接近稳定吞吐量。

## 四、切换机场 / 切换 profile 的自动识别

程序在空闲时每 2 秒轮询一次 `/configs`、`/rules`、`/proxies` 和 Clash Verge 的 `profiles.yaml`，计算「模式 + MATCH 目标 + 策略组 + 配置名 + 节点列表」指纹：

- **空闲时切换机场/profile**：指纹变化后立即清空旧结果，按新配置重新识别全部节点并马上开始新一轮测速、切换最快节点。
- **测速中途切换机场/profile**：每测完一个节点前都会重新检查指纹；检测到变化会立即中止旧轮（不会再用旧节点名去切换），清空旧结果并马上按新配置测速。
- **Clash 重启或短暂无响应**：连续 2 次轮询失败会标记未连接并重新自动发现控制接口；Clash 恢复后自动重新识别并测速。
- **暂停状态下切换**：只更新识别到的配置和节点，不会自动测速；点击「继续自动测速」后立即按新配置测一轮。

## 五、支持的 Clash 客户端与自动发现

按以下顺序自动发现控制接口（`controller=auto` 时）：

1. 常见客户端运行时配置中的 `external-controller-pipe` / `external-controller` / `secret`：
   - Clash Verge Rev：`%APPDATA%\io.github.clash-verge-rev.clash-verge-rev\config.yaml`（本机使用的命名管道 `\\.\pipe\verge-mihomo`）
   - Clash Verge / Clash Nyanpasu / Mihomo Party / FlClash 等常见 `%APPDATA%` 目录
   - Clash for Windows：`%USERPROFILE%\.config\clash\config.yaml`
   - `%USERPROFILE%\.config\mihomo\config.yaml`、`%USERPROFILE%\.config\clash-verge\config.yaml` 等
   - EXE 同目录或当前目录的 `config.yaml`
2. 默认命名管道：`\\.\pipe\verge-mihomo`、`\\.\pipe\verge-mihomo-alpha`、`\\.\pipe\mihomo`、`\\.\pipe\clash`、`\\.\pipe\clash-meta`
3. 默认 TCP 控制端口：`127.0.0.1:9090 / 9097 / 9091 / 9092 / 9093 / 9099`

命名管道方式不要求 Clash Verge 打开「外部控制」TCP 端口；TCP 方式会自动携带配置里的 `secret`（`Authorization: Bearer ...`）。

如果自动发现失败，可在 `config.ini` 手动指定（手动指定后只连接该接口，不会回退到其他实例）：

```ini
controller=127.0.0.1:9090
secret=你的secret
; 或者命名管道：
; controller=\\.\pipe\verge-mihomo
```

## 六、配置文件 `config.ini`（UTF-8）

| 键 | 默认值 | 说明 |
|---|---|---|
| `interval_seconds` | `60` | 测速间隔（秒），5 – 86400 |
| `candidate_count` | `5` | 延迟预检后进入带宽测速的候选数量（按延迟取前 N 个），1 – 512；界面里叫「候选数」 |
| `include_current` | `1` | 当前节点不在前 N 个时是否自动追加进候选，`1`=是（默认，避免误切），`0`=只测前 N 个 |
| `test_size_kb` | `1024` | 每个候选节点每轮下载大小（KB），64 – 51200；界面里可用 KB/MB 编辑 |
| `test_url` | `https://speed.cloudflare.com/__down?bytes={bytes}` | 测速地址；`{bytes}` 替换为字节数 |
| `timeout_seconds` | `12` | 单节点下载超时（秒），5 – 60 |
| `latency_timeout_ms` | `2500` | 整组延迟预检超时（毫秒），500 – 10000 |
| `latency_url` | `http://www.gstatic.com/generate_204` | 延迟预检地址 |
| `minimize_to_tray` | `1` | 关闭/最小化窗口时隐藏到托盘；设为 `0` 则关闭窗口直接退出 |
| `exclude_keywords` | 见下方 | 逗号分隔的信息节点关键词（支持中英文逗号），匹配则跳过 |
| `controller` | `auto` | `auto` 自动发现；或 `127.0.0.1:9090`；或 `\\.\pipe\verge-mihomo` |
| `secret` | 空 | 手动指定控制接口时使用的 Bearer secret；`auto` 时由发现的配置自动读取 |

默认 `exclude_keywords`：

```
剩余流量,距离下次重置,下次重置,套餐到期,到期时间,过期时间,流量重置,官网,最新地址,发布页,客服,公告,订阅,续费,邀请,traffic,expire,reset,website
```

如果某个机场把真实节点命名成包含「官网/订阅」等字样，或信息节点不在列表里，按实际节点名调整这一项即可。

### 流量消耗提醒

每轮测速流量 ≈ **实际进入带宽测速的候选数 × 单次测速大小**（候选数 = 前 N 个；当前节点不在前 N 且 `include_current=1` 时再加 1 个）。延迟预检只访问 204 地址，几乎不耗流量；「候选外」的节点完全不下载测速文件。

例如默认 **5 个候选、每次 1 MB**：

- 每轮约 5 MB（若当前节点不在前 5，则约 6 MB）；每 60 秒一轮约 300–360 MB/小时，连续运行约 7–8.6 GB/天。
- 如果把单次大小降到 256 KB：每轮约 1.25–1.5 MB，每 60 秒一轮约 75–90 MB/小时，约 1.8–2.2 GB/天。
- 77 个节点的大订阅按默认 5 个候选测速，相比全量逐个测（77 MB/轮）流量约降到 **1/15**；节点越多，节省越明显。
- 如果套餐流量有限，可以进一步把间隔调大（如 300–600 秒）、把单次大小降到 128–256 KB，或把候选数降到 3。
- 代价：延迟排名在前 N 之外的节点不会实测带宽，其中可能有个别“延迟略高但带宽更大”的节点被跳过。想减少漏网之鱼可以把候选数调大到 10–20，或偶尔临时调大候选数做一次完整排查。

## 七、命令行参数

| 参数 | 说明 |
|---|---|
| `--once` | 不显示界面，只跑一轮：测速、切换最快节点后退出（退出码 0 成功；2 未选出节点/无法连接；3 启动失败）。结果写入日志，适合任务计划或脚本调用 |
| `--minimized` / `--tray` | 启动后直接隐藏到系统托盘，后台自动测速 |
| `--config <路径>` | 使用指定的配置文件（同时日志写到该配置文件所在目录） |
| `--config=<路径>` | 同上 |

示例：

```bat
ClashAutoSwitch.exe --minimized
ClashAutoSwitch.exe --once --config D:\Tools\ClashAutoSwitch\config.ini
```

## 八、开机自动启动

程序不会自动修改系统启动项；需要时手动操作：

1. 按 `Win + R` 输入 `shell:startup` 回车，打开当前用户的“启动”文件夹。
2. 右键 `ClashAutoSwitch.exe` → 创建快捷方式，把快捷方式放进该文件夹。
3. 右键快捷方式 → 属性 → 在“目标”末尾加上 ` --minimized`（注意前面有空格），这样开机后直接驻留托盘。

## 九、常见问题

**Q：提示「未检测到运行中的 Clash」？**
确认 Clash 客户端正在运行；若使用非标准客户端或修改过控制端口，在 `config.ini` 中手动填写 `controller` 和 `secret`，或把 `external-controller` 设为 `127.0.0.1:9090` 后重启 Clash。

**Q：为什么列表里少了一些“节点”？**
名称含“剩余流量/套餐到期/官网”等关键词的是机场的公告节点，默认被过滤，避免它们被选为最快节点；可修改 `exclude_keywords`。

**Q：为什么切换后 Clash 里显示的是具体节点，而不是“自动选择”？**
本工具测的是**真实下载带宽**，会直接把主策略组切到带宽最高的具体节点；这比仅测延迟的 `url-test` 更符合“带宽最快”的目标。重新选择「自动选择」后，下一轮测速仍会按带宽重新选择最快节点。

**Q：测速时网速变慢/网页卡顿？**
测速期间会依次把主策略组临时切到每个节点并下载测速文件，持续约十几秒到几十秒；如果代理规则把测速域名分流到其他策略组，测到的可能不是该组节点的真实速度，请把 `test_url` 改成走主策略组的地址。

**Q：只支持 HTTP 代理端口吗？**
测速通过 Clash 的 `mixed-port`（或 `port`）HTTP 代理完成。若 Clash 只开了 SOCKS 端口（`socks-port`），请同时开启混合端口（Clash Verge 默认 7897）。控制接口本身支持命名管道和 TCP。

**Q：日志在哪里？**
默认在 EXE 同目录的 `ClashAutoSwitch.log`（超过 2 MB 自动轮转为 `.old`）；点击「打开日志」可直接打开。日志不会记录 API secret 或订阅地址。

## 十、构建（C 语言源码）

源码在 `src/`，只使用 Windows 自带库（ws2_32、winhttp、comctl32、gdi32、user32、shell32 等），用 MinGW-w64 GCC 静态编译：

```bash
# 在 Git Bash / MSYS2 中
bash build.sh

# 或 Windows cmd
build.bat
```

环境：MSYS2 MinGW-w64 GCC（本机为 GCC 16.2.0）+ windres。构建脚本会自动把 `C:\msys64\mingw64\bin` 加入 PATH。生成物：`build/ClashAutoSwitch.exe`。

源码结构：

| 文件 | 作用 |
|---|---|
| `src/main.c` | Win32 图形界面、自绘卡片/按钮、列表、托盘、设置保存、DPI、`--once` |
| `src/engine.c` | 后台工作线程：连接/轮询/指纹识别/测速轮次/切换/恢复/暂停/退出 |
| `src/clash.c` | Clash 控制接口发现（命名管道 + TCP）、HTTP 请求、JSON 解析代理组/规则、延迟预检、切换 |
| `src/speedtest.c` | WinHTTP 经本地 Clash 代理下载测速并计算带宽 |
| `src/config.c` | `config.ini` 读写与校验、默认值 |
| `src/json.c` / `src/util.c` | 轻量 JSON 解析器、UTF-8/UTF-16 转换、字符串、日志 |
| `src/resource.rc` / `app.manifest` / `app.ico` | 图标、DPI 感知与 Common Controls v6 清单、版本信息 |

测试与辅助脚本在 `tests/`：

- `tests/mock_clash.py`：模拟 Clash API + 本地 HTTP 代理，支持“轮间切换机场 / 测速中途切换机场 / 全部节点不可用”场景；
- `tests/engine_test.c`：无界面引擎测试；
- `tests/probe_test.c`：接口发现/延迟/测速探测；
- `tests/gen_icon.py`、`tests/screenshot.py`：生成图标与窗口截图。

## 十一、本机验证记录

- **真实环境**（Clash Verge Rev，mihomo v1.19.21，命名管道 `\\.\pipe\verge-mihomo`）：
  - v1.0 小订阅（19 个真实节点）全量测速验证：一轮约 34.5 秒，成功切换到带宽最快节点并校验。
  - v1.1 大订阅（花云，77 个真实节点，2 个子策略组不参与测速）：候选数 5、单次 256 KB，延迟预筛后只对延迟最短的 5 个节点下载测速（共约 1.25 MB），其余 72 个标记「候选外」；一轮仅 2.2 秒，成功切换到 16.71 Mbps 的最快候选节点并校验。测试后已把主策略组恢复为原选择。
- **模拟环境**：
  - 候选数=2：4 个可用节点中只测延迟最短的 2 个，另 2 个标记「候选外」，最终在已测候选中选出最快节点。
  - 当前节点不在前 2：自动追加当前节点一起测速（共 3 个），原节点确实更快时保持不变。
  - 轮间切换机场：第 1 轮在「测试机场」选中最快节点，切换为「二号机场」后自动开始第 2 轮并按新节点列表选中最快节点。
  - 测速中途切换机场：旧轮在第 1 个节点测速后被中止，没有用旧节点继续切换，随后立即按新配置完成测速。
  - 全部节点不可用：不发起任何切换，保持原选择，界面/日志给出明确提示。
  - 暂停/继续、暂停下「立即测速」只跑一轮后保持暂停、保存设置（含候选数）、关闭窗口驻留托盘、测速中退出时恢复原选择、125% DPI 布局均验证通过。

## 十二、已知限制

- 需要 Clash 主策略组是 `Selector` 类型才能手动切换具体节点；若 `MATCH` 只指向 `URLTest` 且配置里没有任何可选节点的 `Selector`，程序会提示无法识别可用策略组。
- 候选短名单只按延迟筛选：延迟排名在候选数之外的节点不会实测带宽，可能漏掉“延迟略高但带宽更大”的节点。默认把当前节点加入候选以避免误切；想更全面可把候选数调到 10–20。若内核不支持整组延迟接口，会退化为全部节点直接测速。
- 带宽测速通过“切换主策略组 + 下载”实现，测速期间主策略组会短暂切换到正在测速的节点，可能造成短暂卡顿；对延迟敏感的场景建议把间隔调大、候选数和大小调小。
- 通过规则模式测速时，如果 `test_url` 的域名被规则分流到其他策略组，会测得该策略组的速度；默认 Cloudflare 地址在常见配置中走主策略组。
- 仅支持 Windows 10/11 64 位；控制接口仅支持命名管道与明文 HTTP TCP（本机回环），不支持 SOCKS-only 端口。
- 退出时若恰好处于下载测速中，最多等待当前下载完成/超时后恢复原选择并退出（通常不超过几秒）。
