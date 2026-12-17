# 电脑端桥接服务

`claude_zero_bridge.py` 运行在电脑上，把指定工作区以受控工具的形式通过 WebSocket 提供给 Claude Zero。设备端仍然负责模型请求、Agent Loop 和逐次审批；只有用户批准的调用才会发送到电脑执行。

## 依赖

- Python 3.10 及以上
- 仅使用 Python 标准库
- `git_status` / `git_diff` 需要系统已安装 `git`

## 启动

先用随机值生成 Bridge Token，并只放在环境变量或权限受限的文件中：

```bash
export CLAUDE_ZERO_BRIDGE_TOKEN="$(python3 -c 'import secrets; print(secrets.token_urlsafe(24))')"
python3 bridge/claude_zero_bridge.py --workspace ~/your-project --host 0.0.0.0 --port 8765
```

- 默认监听 `127.0.0.1`，设备需要访问时使用 `--host 0.0.0.0` 或指定局域网网卡地址。
- 令牌也可以通过 `--token-file /path/to/token` 读取；不建议把令牌直接写在命令行参数里。
- 启动日志只显示监听地址和工作区路径，不会输出令牌。
- 设备端在“设置 → 电脑桥接”中填写：
  - 地址：`ws://电脑局域网IP:8765/ws`
  - 令牌：与电脑端相同的 Bridge Token
  - 打开“启用桥接”，测试连接后保存。
- 也可以在设备“设置 → 局域网配置”中用手机或电脑浏览器打开配置页，在“电脑桥接”卡片中填写地址和令牌；令牌同样只写不回显。

## 安全边界

- 每个连接都必须在 WebSocket 握手请求头中携带 `Authorization: Bearer <token>`，校验失败返回 401，且不打印请求头。
- 文件读写、搜索、目录列举都被限制在 `--workspace` 目录内；绝对路径、`..` 越界和指向工作区外的符号链接都会被拒绝。
- `write_file` 和 `run_command` 属于写操作或命令执行，设备端审批弹窗会标记中风险或高风险，默认逐次确认。
- `run_command` 以启动服务的系统用户身份在工作区目录执行；命令超时后会终止进程组。请只在可信电脑和可信局域网中开启。
- 当前版本使用局域网 `ws://` 明文 WebSocket，不包含 TLS；不要在不可信网络上暴露端口。
- 工具输出有大小上限，超出部分会被截断。
- Bridge Token 在设备端保存于权限为 `0600` 的 `secrets.json`，不写入 `config.json` 和日志。

## 工具列表

| 工具 | 风险 | 说明 |
| --- | --- | --- |
| `list_files` | 低风险 · 只读 | 列出工作区内文件和目录 |
| `read_file` | 低风险 · 只读 | 读取文本文件，支持起始行和最大行数 |
| `search_files` | 低风险 · 只读 | 搜索工作区文本内容，限制匹配条数和扫描文件数 |
| `git_status` | 低风险 · 只读 | 查看分支和改动状态 |
| `git_diff` | 低风险 · 只读 | 查看未提交或已暂存差异 |
| `write_file` | 中风险 · 写操作 | 创建或覆盖工作区文件，最多 128 KB |
| `run_command` | 高风险 · 命令执行 | 在工作区执行 shell 命令，超时 1 到 60 秒 |

启用桥接后，请求中的设备本地 `list_files` 会被工作区的 `list_files` 替换，`get_current_time` 和 `calculate` 仍保留在设备本地执行。

## WebSocket 协议

- 客户端连接 `ws://host:port/ws`，握手请求携带 `Authorization: Bearer <token>`。
- 文本帧使用 JSON：

```json
{"type":"ping","id":"1"}
{"type":"pong","id":"1","ok":true,"workspace":"/path/to/workspace","version":1}
```

```json
{"type":"request","id":"1","tool":"read_file","arguments":{"path":"README.md","start_line":1,"max_lines":80}}
{"type":"response","id":"1","ok":true,"output":"..."}
```

失败时返回：

```json
{"type":"response","id":"1","ok":false,"output":"路径超出工作区范围","error":"路径超出工作区范围"}
```

## 手工自检

```bash
python3 -m py_compile bridge/claude_zero_bridge.py
```

服务启动后，可以在设备上使用“测试连接”发送 `ping`，确认返回工作区路径。
