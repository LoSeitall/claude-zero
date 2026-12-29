<p align="center">
  <img src="./screenshot/store-02-chat.png" alt="Claude Zero 对话界面" width="560" />
</p>

<div align="center">
  <h1>Claude Zero</h1>
  <p>运行在 Cardputer Zero 上的 AI 对话、供应商配置与工具审批终端，支持自定义 AI 供应商。</p>
</div>

<p align="center">
  <img src="https://img.shields.io/badge/Cardputer%20Zero-320×170-1F2937?style=flat-square" alt="Cardputer Zero" />
  <img src="https://img.shields.io/badge/LVGL-9.5-2A9FD6?style=flat-square" alt="LVGL" />
  <img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square" alt="C++17" />
  <img src="https://img.shields.io/badge/License-MIT-green?style=flat-square" alt="MIT License" />
</p>

## 功能特性

- 自定义 AI 供应商：支持 Anthropic Messages 与 OpenAI Chat Completions 两种协议。
- 本机 Claude Code 模式：可在设备上直接运行 Claude Code，通过官方 apt 源安装，配置文件写入 `~/.claude/settings.json` 与 `~/.claude.json`，可配置自定义接口地址、认证令牌和模型以跳过登录提示；与直连模型接口模式在“设置 → 对话模式”中自由切换。
- 设备端对话：消息、会话保存、模型请求、Agent 循环、工具调用与审批都运行在 Cardputer Zero 应用进程内。
- 流式输出：支持文本、思考内容和工具调用的流式解析。
- 请求兼容：遇到 `429`、`5xx` 自动指数退避重试，最多重试 3 次；流式工具参数不受支持时自动回退到非流式请求。
- 会话管理：本地保存会话历史，支持新建、打开和删除会话。
- 中断与重试：对话中断或请求失败后可按 `R` 重试，自动清理未完成的尾部回复。
- 技能管理：在“设置 → 技能管理”中新增、编辑、删除、启停技能，保存为标准 `SKILL.md` 并写入 `~/.claude/skills`；直连模型通过 `Skill` 工具加载技能，本机 Claude Code 直接识别同一份技能。
- MCP 管理：在“设置 → MCP 服务”中新增、编辑、删除、启停 HTTP 或本地 STDIO 服务；直连模型通过 `mcp_list_tools` 与 `mcp_call` 调用，本机 Claude Code 启动时自动加载同一份 `--mcp-config` 配置。
- 工具审批：设备本地提供时间、计算、文件列表、技能与 MCP 工具；电脑桥接提供工作区文件读写、搜索、Git 查看与命令执行，并按风险分级逐次确认。
- 中文输入：对话输入框内置拼音输入法，可按 `Tab` 在中文与英文输入之间切换。
- 局域网配置页：用手机或电脑浏览器打开设备页面，可填写供应商、桥接地址和令牌，密钥只写不回显。
- 密钥保护：供应商密钥和桥接令牌保存在权限为 `0600` 的 `secrets.json`，不写入日志。

## 截图

| 会话列表 | 对话界面 |
| --- | --- |
| ![会话列表](./screenshot/store-01-sessions.png) | ![对话界面](./screenshot/store-02-chat.png) |
| 供应商管理 | 工具审批 |
| ![供应商管理](./screenshot/store-03-providers.png) | ![工具审批](./screenshot/store-04-approval.png) |

## 使用方式

1. 在“设置 → 供应商管理”中按 `N` 新建供应商，填写名称、协议、接口地址、模型和 API Key。
2. 保存后按 `T` 测试连接，测试通过后按 `Enter` 设为当前供应商。
3. 在会话列表按 `N` 新建会话并开始对话。
4. 如需访问电脑上的工作区，在电脑上启动桥接服务，然后在设备“设置 → 电脑桥接”中填写地址和令牌。
5. 工具调用会弹出审批框，按 `Enter` 允许本次，按 `A` 允许本会话，按 `Esc` 拒绝。

### 本机 Claude Code 模式

1. 在设备上按 Claude Code 官方 apt 源说明安装 `claude-code`，安装后在“设置 → 本机 Claude Code”按 `Enter` 检测安装状态。
2. 在“设置 → 本机 Claude Code”中填写工作区目录、接口地址、认证令牌和模型名称。保存时会合并写入 `~/.claude/settings.json` 与 `~/.claude.json`，跳过首次登录与工作区信任提示；令牌同时保存在 0600 权限的 `secrets.json`，不写入日志。
3. 在“设置 → 对话模式”中切换到“本机 Claude Code”。之后对话由设备本机启动的 Claude Code 处理，工具调用会复用设备上的审批弹窗逐次确认。
4. 也可以在“设置 → 局域网配置”的浏览器页面中编辑本机 Claude Code 配置，方便输入长令牌。
5. 切回“直连模型”即可继续使用原有供应商接口模式。

### 技能与 MCP 管理

1. 在“设置 → 技能管理”按 `N` 新建技能，填写名称、描述和指令，按 `Esc` 返回；`E` 编辑、`T` 启用或停用、`D` 删除。
2. 在“设置 → MCP 服务”按 `N` 新建服务，选择 HTTP 或 STDIO 类型并填写地址或命令、参数和令牌；`E` 编辑、`T` 启用或停用、`D` 删除。
3. 技能写入 `~/.claude/skills`，停用后移入 `~/.claude/skills-disabled`；MCP 配置保存在权限为 `0600` 的 `mcp.json` 和 `claude_mcp.json`，令牌不写入日志。
4. 直连模型模式会自动提供 `Skill`、`mcp_list_tools`、`mcp_call` 工具；本机 Claude Code 模式启动时自动加载已启用的技能与 MCP 配置。

### 常用按键

| 界面 | 按键与操作 |
| --- | --- |
| 会话列表 | `N` 新建、`D` 删除、`P` 供应商、`S` 设置、方向键选择、`Enter` 打开 |
| 对话界面 | `Enter` 发送、`Esc` 停止或返回、`Fn+F/X` 滚动、`Tab` 切换中英文输入、`R` 重试上一条请求 |
| 中文输入 | 输入拼音后按 `空格` 或 `Enter` 确认，`1`-`5` 直接选择候选，`Tab`/方向键切换候选，`Esc` 取消 |
| 工具审批 | `Enter` 允许本次、`A` 允许本会话、`Esc` 拒绝 |
| 供应商列表 | `N` 新建、`E` 编辑、`T` 测试、`D` 删除、`Enter` 设为当前 |
| 设置界面 | 方向键选择、`Enter` 打开或切换、`Fn+Z/C` 调整数值、`Esc` 返回 |
| 技能管理 | `N` 新建、`E` 编辑、`T` 启停、`D` 删除、方向键选择 |
| MCP 服务 | `N` 新建、`E` 编辑、`T` 启停、`D` 删除、方向键选择 |

## 电脑端桥接

桥接服务位于 `bridge/claude_zero_bridge.py`，只使用 Python 3.10 及以上标准库。

```bash
export CLAUDE_ZERO_BRIDGE_TOKEN="$(python3 -c 'import secrets; print(secrets.token_urlsafe(24))')"
python3 bridge/claude_zero_bridge.py --workspace ~/your-project --host 0.0.0.0 --port 8765
```

在设备上填写：

- 地址：`ws://电脑局域网IP:8765/ws`
- 令牌：与电脑端相同的 `CLAUDE_ZERO_BRIDGE_TOKEN`

桥接只接受携带 `Authorization: Bearer <token>` 的连接，并将文件操作限制在指定工作区内。当前版本使用局域网明文 WebSocket，请只在可信网络中开启。详细说明见 [bridge/README.md](bridge/README.md)。

## 构建

### 依赖

桌面模拟器需要 CMake 3.31 及以上、Ninja，以及以下依赖：

- LVGL 9.5，由 CMake FetchContent 自动下载
- SDL2
- FreeType
- libpng
- libjpeg-turbo
- zlib
- fmt

macOS 可使用 Homebrew 安装系统依赖，Linux 可使用 `apt` 安装对应的开发包。Windows 可使用 `vcpkg` 和 `vcpkg.json`。

### 桌面模拟器

仓库提供多平台 CMake 预设：

```bash
cmake --preset darwin-x86-64
cmake --build --preset darwin-x86-64-dbg
./build/darwin-x86-64/Debug/claude_zero
```

发布配置：

```bash
cmake --build --preset darwin-x86-64-rel
```

其他平台对应预设为 `darwin-arm64`、`linux-x86-64`、`win32-msvc` 和 `win32-mingw64`。

### Cardputer Zero 交叉编译

设备交叉构建使用 `cp0-cross` 预设，需要准备 `aarch64` 交叉工具链、`sdk_bsp-src` 依赖和可用的 Linux 或 Docker 环境：

```bash
cmake --workflow --preset cp0-cross-package
```

产物输出到 `dist/`。`deploy.sh` 可将最新 `.deb` 复制到设备。

## 目录结构

```text
.
├── assets/                 # 字体、图标和界面资源
├── bridge/                 # 电脑端桥接服务与协议说明
├── cmake/                  # 打包与交叉编译配置
├── config/                 # 设备端默认配置
├── screenshot/             # 商店截图和模拟器截图
├── src/
│   ├── app/                # 应用生命周期、资源加载、页面管理与桌面模拟器
│   ├── config/             # LVGL 配置
│   ├── ime/                # 拼音输入法引擎
│   ├── logger/             # 日志封装
│   ├── model/              # 应用数据模型
│   ├── net/                # 供应商请求、Agent 工具、桥接客户端与局域网配置服务
│   ├── platform/           # 输入设备、设备状态与截图服务
│   ├── reactive/           # LVGL 数据绑定封装
│   ├── storage/            # 供应商、密钥与会话持久化
│   ├── view/               # 主题、界面样式、页面和组件
│   ├── viewmodel/          # 视图模型与界面动作
│   └── main.cpp            # 程序入口
├── app-builder.json        # 商店元数据
├── CMakeLists.txt          # 构建配置
├── CMakePresets.json       # 平台构建预设
└── README.md
```

## 安全说明

- API Key 和桥接令牌不会写入日志，编辑界面中的密钥使用密码模式隐藏。
- `secrets.json` 以 `0600` 权限保存，应避免将运行时配置目录提交到版本库。
- 桥接命令以启动服务的系统用户身份执行，请只在可信电脑和可信局域网中使用。
- 所有写文件和命令执行工具都需要在设备端逐次审批。

## 许可证

本项目基于 [MIT License](LICENSE) 开源。

`assets/ime` 中的拼音词库由 Rime 拼音简约词库裁剪生成，遵循 Apache License 2.0，许可证见 `assets/ime/LICENSE.txt`。
