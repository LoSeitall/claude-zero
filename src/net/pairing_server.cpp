/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "pairing_server.h"

#include "logger.h"
#include "claude_config_store.h"
#include "provider_store.h"

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <ifaddrs.h>
#include <map>
#include <mutex>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <random>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace net {
namespace {

constexpr std::size_t kMaxRequestBytes = 65536;

std::string html_escape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        switch (ch) {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '"':
                out += "&quot;";
                break;
            case '\'':
                out += "&#39;";
                break;
            default:
                out += ch;
                break;
        }
    }
    return out;
}

int hex_value(char ch) {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

std::string url_decode(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch == '+') {
            out += ' ';
        }
        else if (ch == '%' && i + 2 < text.size()) {
            const int hi = hex_value(text[i + 1]);
            const int lo = hex_value(text[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out += static_cast<char>((hi << 4) | lo);
                i += 2;
                continue;
            }
            out += ch;
        }
        else {
            out += ch;
        }
    }
    return out;
}

std::string url_encode(const std::string& text) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char ch : text) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            out += static_cast<char>(ch);
        }
        else {
            out += '%';
            out += kHex[ch >> 4];
            out += kHex[ch & 0x0F];
        }
    }
    return out;
}

std::map<std::string, std::string> parse_params(const std::string& query) {
    std::map<std::string, std::string> params;
    std::size_t start = 0;
    while (start <= query.size()) {
        const auto end = query.find('&', start);
        const auto part = query.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!part.empty()) {
            const auto eq = part.find('=');
            const auto key = url_decode(part.substr(0, eq));
            const auto value =
                eq == std::string::npos ? std::string() : url_decode(part.substr(eq + 1));
            params[key] = value;
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return params;
}

std::string local_ipv4() {
    struct ifaddrs* interfaces = nullptr;
    if (::getifaddrs(&interfaces) != 0) {
        return "127.0.0.1";
    }
    std::string fallback;
    for (auto* item = interfaces; item; item = item->ifa_next) {
        if (!item->ifa_addr || item->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        if ((item->ifa_flags & IFF_UP) == 0 || (item->ifa_flags & IFF_LOOPBACK) != 0) {
            continue;
        }
        char buffer[INET_ADDRSTRLEN]{};
        auto* address = reinterpret_cast<sockaddr_in*>(item->ifa_addr);
        if (!::inet_ntop(AF_INET, &address->sin_addr, buffer, sizeof(buffer))) {
            continue;
        }
        const std::string ip(buffer);
        if (ip.rfind("169.254.", 0) == 0) {
            if (fallback.empty()) {
                fallback = ip;
            }
            continue;
        }
        ::freeifaddrs(interfaces);
        return ip;
    }
    ::freeifaddrs(interfaces);
    return fallback.empty() ? "127.0.0.1" : fallback;
}

bool send_all(int fd, const std::string& data) {
    std::size_t sent = 0;
    while (sent < data.size()) {
        const auto n = ::send(fd, data.data() + sent, data.size() - sent, 0);
        if (n <= 0) {
            return false;
        }
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

std::string make_page(const std::string& title, const std::string& body) {
    std::string html;
    html.reserve(body.size() + 700);
    html += "<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">";
    html += "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">";
    html += "<title>" + html_escape(title) + " · Claude Zero</title><style>";
    html += "*{box-sizing:border-box}body{margin:0;padding:16px;background:#0f131a;color:#e6edf3;"
            "font-family:-apple-system,BlinkMacSystemFont,'PingFang SC','Noto Sans CJK SC',sans-serif;"
            "font-size:15px;line-height:1.5}h1{font-size:20px;margin:0 0 4px}"
            "h2{font-size:16px;margin:0 0 2px}.sub{color:#8b949e;font-size:13px;margin-bottom:16px}"
            ".card{background:#161b22;border:1px solid #2b323c;border-radius:8px;padding:12px 14px;"
            "margin-bottom:10px}.meta{color:#8b949e;font-size:12px;word-break:break-all}"
            "label{display:block;margin:12px 0 4px;color:#b1bac4;font-size:13px}"
            "input,select{width:100%;padding:9px 10px;border-radius:6px;border:1px solid #30363d;"
            "background:#0d1117;color:#e6edf3;font-size:15px}"
            ".btn{display:inline-block;padding:9px 14px;border-radius:6px;background:#e0704a;color:#fff;"
            "text-decoration:none;border:0;font-size:15px;cursor:pointer;margin-top:12px}"
            ".btn.secondary{background:#21262d;color:#c9d1d9}.error{color:#ff7b72;margin-top:10px}"
            ".note{color:#8b949e;font-size:12px;margin-top:8px}.mono{font-family:ui-monospace,monospace}"
            "code{font-size:24px;letter-spacing:6px;color:#ffb39b}"
            "</style></head><body>";
    html += body;
    html += "</body></html>";
    return html;
}

std::string response(int status, const std::string& reason, const std::string& content_type,
                     const std::string& body, const std::string& extra_headers = "") {
    std::ostringstream out;
    out << "HTTP/1.1 " << status << ' ' << reason << "\r\n";
    out << "Content-Type: " << content_type << "\r\n";
    out << "Content-Length: " << body.size() << "\r\n";
    out << "Cache-Control: no-store\r\n";
    out << "Connection: close\r\n";
    out << extra_headers;
    out << "\r\n";
    out << body;
    return out.str();
}

std::string html_response(int status, const std::string& reason, const std::string& body) {
    return response(status, reason, "text/html; charset=utf-8", body);
}

std::string redirect_response(const std::string& location) {
    return response(302,
                    "Found",
                    "text/html; charset=utf-8",
                    "<a href=\"" + html_escape(location) + "\">继续</a>",
                    "Location: " + location + "\r\n");
}

std::string protocol_label(const std::string& protocol) {
    return protocol == "anthropic_messages" ? "Anthropic Messages" : "OpenAI Chat";
}

bool is_valid_url(const std::string& url) {
    const bool http = url.rfind("http://", 0) == 0 && url.size() > 7;
    const bool https = url.rfind("https://", 0) == 0 && url.size() > 8;
    return http || https;
}

} // namespace

struct PairingServer::Impl {
    model::BaseModel* model{nullptr};
    std::mutex model_mutex;
    std::atomic<bool> stop{false};
    std::thread worker;
    std::string code;
    int listen_fd{-1};
    int port{0};

    ~Impl() {
        stop.store(true);
        if (worker.joinable()) {
            worker.join();
        }
        if (listen_fd >= 0) {
            ::close(listen_fd);
            listen_fd = -1;
        }
    }

    bool read_request(int fd,
                      std::string& method,
                      std::string& target,
                      std::map<std::string, std::string>& headers,
                      std::string& body) {
        std::string buffer;
        char chunk[2048];
        std::size_t header_end = std::string::npos;
        while (buffer.size() < kMaxRequestBytes) {
            const auto n = ::recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0) {
                break;
            }
            buffer.append(chunk, static_cast<std::size_t>(n));
            header_end = buffer.find("\r\n\r\n");
            if (header_end != std::string::npos) {
                break;
            }
        }
        if (header_end == std::string::npos) {
            return false;
        }
        const auto head = buffer.substr(0, header_end);
        body = buffer.substr(header_end + 4);

        std::istringstream lines(head);
        std::string line;
        if (!std::getline(lines, line)) {
            return false;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream request_line(line);
        std::string version;
        if (!(request_line >> method >> target >> version)) {
            return false;
        }
        while (std::getline(lines, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.empty()) {
                continue;
            }
            const auto colon = line.find(':');
            if (colon == std::string::npos) {
                continue;
            }
            std::string key = line.substr(0, colon);
            std::string value = line.substr(colon + 1);
            for (char& ch : key) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
                value.erase(value.begin());
            }
            headers[key] = value;
        }

        std::size_t content_length = 0;
        if (auto it = headers.find("content-length"); it != headers.end()) {
            try {
                content_length = static_cast<std::size_t>(std::stoul(it->second));
            }
            catch (...) {
                return false;
            }
        }
        if (content_length > kMaxRequestBytes) {
            return false;
        }
        while (body.size() < content_length && body.size() < kMaxRequestBytes) {
            const auto n = ::recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0) {
                break;
            }
            body.append(chunk, static_cast<std::size_t>(n));
        }
        if (body.size() > content_length) {
            body.resize(content_length);
        }
        return true;
    }

    std::string login_page(bool wrong_code) const {
        std::string body;
        body += "<h1>Claude Zero 配置</h1>";
        body += "<div class=\"sub\">输入设备屏幕上显示的 4 位配对码</div>";
        body += "<div class=\"card\"><form method=\"get\" action=\"/\">";
        body += "<label for=\"code\">配对码</label>";
        body += "<input id=\"code\" class=\"mono\" name=\"code\" inputmode=\"numeric\" "
                "maxlength=\"4\" pattern=\"[0-9]{4}\" autofocus required>";
        if (wrong_code) {
            body += "<div class=\"error\">配对码不正确，请重新输入。</div>";
        }
        body += "<button class=\"btn\" type=\"submit\">进入</button>";
        body += "</form></div>";
        body += "<div class=\"note\">配置页只在设备上打开期间可用，关闭后服务立即停止。</div>";
        return make_page("配对", body);
    }

    std::string providers_page() {
        std::string body;
        body += "<h1>供应商配置</h1>";
        body += "<div class=\"sub\">密钥只写不回显，页面不会展示已保存的 API Key</div>";
        {
            std::lock_guard<std::mutex> lock(model_mutex);
            if (model) {
                for (const auto& provider : model->providers()) {
                    body += "<div class=\"card\">";
                    body += "<h2>" + html_escape(provider.name.empty() ? "未命名供应商" : provider.name) +
                            "</h2>";
                    body += "<div class=\"meta\">" + html_escape(protocol_label(provider.protocol)) +
                            " · " + html_escape(provider.model) + "</div>";
                    body += "<div class=\"meta\">" + html_escape(provider.base_url) + "</div>";
                    body += "<div class=\"meta\">" +
                            std::string(provider.api_key.empty() ? "未配置密钥" : "密钥已保存") +
                            "</div>";
                    body += "<a class=\"btn secondary\" href=\"/edit?code=" + url_encode(code) +
                            "&id=" + url_encode(provider.id) + "\">编辑</a>";
                    body += "</div>";
                }
                const auto& bridge = model->bridge_config();
                body += "<div class=\"card\">";
                body += "<h2>电脑桥接</h2>";
                body += "<div class=\"meta\">" +
                        std::string(bridge.enabled ? "已启用" : "未启用") + "</div>";
                body += "<div class=\"meta\">" +
                        html_escape(bridge.url.empty() ? "未配置地址" : bridge.url) + "</div>";
                body += "<div class=\"meta\">" +
                        std::string(bridge.token.empty() ? "未配置令牌" : "令牌已保存") + "</div>";
                body += "<a class=\"btn secondary\" href=\"/bridge?code=" + url_encode(code) +
                        "\">编辑桥接</a>";
                body += "</div>";

                const auto& claude_code = model->claude_code_config();
                const bool local_claude =
                    model->chat_backend() == model::ChatBackend::LocalClaudeCode;
                body += "<div class=\"card\">";
                body += "<h2>本机 Claude Code</h2>";
                body += "<div class=\"meta\">当前模式：" +
                        std::string(local_claude ? "本机 Claude Code" : "直连模型") + "</div>";
                body += "<div class=\"meta\">" +
                        html_escape(claude_code.workspace.empty()
                                        ? "未配置工作区"
                                        : claude_code.workspace) + "</div>";
                body += "<div class=\"meta\">" +
                        html_escape(claude_code.base_url.empty()
                                        ? "默认接口地址"
                                        : claude_code.base_url) + "</div>";
                body += "<div class=\"meta\">" +
                        std::string(claude_code.auth_token.empty() ? "未配置令牌" : "令牌已保存") +
                        "</div>";
                body += "<a class=\"btn secondary\" href=\"/claude-code?code=" + url_encode(code) +
                        "\">编辑本机 Claude Code</a>";
                body += "</div>";
            }
        }
        body += "<a class=\"btn\" href=\"/edit?code=" + url_encode(code) + "&new=1\">新增供应商</a>";
        return make_page("供应商", body);
    }

    std::string edit_page(const std::string& id,
                          bool is_new,
                          const std::string& error) {
        model::ProviderProfile provider;
        provider.protocol = "anthropic_messages";
        bool found = false;
        {
            std::lock_guard<std::mutex> lock(model_mutex);
            if (model && !is_new) {
                for (const auto& item : model->providers()) {
                    if (item.id == id) {
                        provider = item;
                        found = true;
                        break;
                    }
                }
            }
        }
        if (!is_new && !found) {
            return html_response(404, "Not Found",
                                 make_page("未找到", "<h1>供应商不存在</h1>"));
        }

        std::string body;
        body += "<h1>" + std::string(is_new ? "新增供应商" : "编辑供应商") + "</h1>";
        body += "<div class=\"sub\">地址与模型可直接输入，建议使用完整的接口地址</div>";
        body += "<div class=\"card\"><form method=\"post\" action=\"/save\">";
        body += "<input type=\"hidden\" name=\"code\" value=\"" + html_escape(code) + "\">";
        body += "<input type=\"hidden\" name=\"id\" value=\"" + html_escape(is_new ? "" : provider.id) + "\">";

        body += "<label for=\"name\">名称</label>";
        body += "<input id=\"name\" name=\"name\" value=\"" + html_escape(provider.name) + "\" required>";

        body += "<label for=\"protocol\">协议</label><select id=\"protocol\" name=\"protocol\">";
        const bool anthropic = provider.protocol != "openai_chat";
        body += std::string("<option value=\"anthropic_messages\"") +
                (anthropic ? " selected" : "") + ">Anthropic Messages</option>";
        body += std::string("<option value=\"openai_chat\"") +
                (anthropic ? "" : " selected") + ">OpenAI Chat</option>";
        body += "</select>";

        body += "<label for=\"base_url\">地址</label>";
        body += "<input id=\"base_url\" name=\"base_url\" value=\"" +
                html_escape(provider.base_url) + "\" required>";

        body += "<label for=\"model\">模型</label>";
        body += "<input id=\"model\" name=\"model\" value=\"" + html_escape(provider.model) +
                "\" required>";

        body += "<label for=\"api_key\">API Key</label>";
        body += "<input id=\"api_key\" name=\"api_key\" type=\"password\" value=\"\" "
                "autocomplete=\"off\" ";
        if (is_new) {
            body += "placeholder=\"输入 API Key\" required>";
        }
        else {
            body += std::string("placeholder=\"") +
                    (provider.api_key.empty() ? "未配置，请输入" : "已保存，留空保持不变") + "\">";
        }
        if (!error.empty()) {
            body += "<div class=\"error\">" + html_escape(error) + "</div>";
        }
        body += "<button class=\"btn\" type=\"submit\">保存</button> ";
        body += "<a class=\"btn secondary\" href=\"/?code=" + url_encode(code) + "\">返回</a>";
        body += "</form></div>";
        body += "<div class=\"note\">保存后请回到设备测试连接；密钥写入设备本地 secrets.json。</div>";
        return make_page(is_new ? "新增供应商" : "编辑供应商", body);
    }

    std::string save_provider(const std::map<std::string, std::string>& params) {
        const auto get = [&](const char* key) {
            auto it = params.find(key);
            return it == params.end() ? std::string() : it->second;
        };
        const auto id = get("id");
        const auto name = get("name");
        const std::string protocol =
            get("protocol") == "openai_chat" ? "openai_chat" : "anthropic_messages";
        const auto base_url = get("base_url");
        const auto model_name = get("model");
        const auto api_key = get("api_key");

        if (name.empty()) {
            return edit_page(id, id.empty(), "名称不能为空");
        }
        if (!is_valid_url(base_url)) {
            return edit_page(id, id.empty(), "地址需以 http:// 或 https:// 开头");
        }
        if (model_name.empty()) {
            return edit_page(id, id.empty(), "模型不能为空");
        }
        if (id.empty() && api_key.empty()) {
            return edit_page(id, true, "API Key 不能为空");
        }

        std::string save_error;
        {
            std::lock_guard<std::mutex> lock(model_mutex);
            if (!model) {
                return html_response(500, "Internal Server Error",
                                     make_page("错误", "<h1>配置不可用</h1>"));
            }
            auto& providers = model->providers();
            model::ProviderProfile* target = nullptr;
            if (id.empty()) {
                model::ProviderProfile profile;
                int suffix = static_cast<int>(providers.size()) + 1;
                std::string candidate;
                do {
                    candidate = "custom-" + std::to_string(suffix++);
                } while (std::any_of(providers.begin(), providers.end(),
                                     [&](const model::ProviderProfile& item) {
                                         return item.id == candidate;
                                     }));
                profile.id = candidate;
                profile.auth_type = protocol == "openai_chat" ? "bearer" : "x-api-key";
                providers.push_back(profile);
                target = &providers.back();
            }
            else {
                for (auto& item : providers) {
                    if (item.id == id) {
                        target = &item;
                        break;
                    }
                }
            }
            if (!target) {
                return html_response(404, "Not Found",
                                     make_page("未找到", "<h1>供应商不存在</h1>"));
            }
            target->name = name;
            target->protocol = protocol;
            target->auth_type = protocol == "openai_chat" ? "bearer" : "x-api-key";
            target->base_url = base_url;
            target->model = model_name;
            if (!api_key.empty()) {
                target->api_key = api_key;
            }
            target->status = "待测试";
            target->available = false;
            if (!storage::save_providers(*model, save_error)) {
                LOG_WARN("pairing save failed: {}", save_error);
            }
        }
        if (!save_error.empty()) {
            return html_response(500, "Internal Server Error",
                                 make_page("保存失败", "<h1>配置保存失败</h1>"));
        }
        return redirect_response("/?code=" + url_encode(code));
    }

    std::string bridge_page(const std::string& error) {
        model::BridgeConfig bridge;
        {
            std::lock_guard<std::mutex> lock(model_mutex);
            if (model) {
                bridge = model->bridge_config();
            }
        }
        std::string body;
        body += "<h1>电脑桥接</h1>";
        body += "<div class=\"sub\">设备通过局域网 WebSocket 调用电脑工作区工具</div>";
        body += "<div class=\"card\"><form method=\"post\" action=\"/bridge\">";
        body += "<input type=\"hidden\" name=\"code\" value=\"" + html_escape(code) + "\">";

        body += "<label for=\"enabled\">启用桥接</label><select id=\"enabled\" name=\"enabled\">";
        body += std::string("<option value=\"1\"") + (bridge.enabled ? " selected" : "") +
                ">开启</option>";
        body += std::string("<option value=\"0\"") + (bridge.enabled ? "" : " selected") +
                ">关闭</option></select>";

        body += "<label for=\"url\">桥接地址</label>";
        body += "<input id=\"url\" name=\"url\" value=\"" + html_escape(bridge.url) +
                "\" placeholder=\"ws://电脑IP:8765/ws\">";

        body += "<label for=\"token\">桥接令牌</label>";
        body += "<input id=\"token\" name=\"token\" type=\"password\" value=\"\" "
                "autocomplete=\"off\" placeholder=\"" +
                std::string(bridge.token.empty() ? "未配置，请输入" : "已保存，留空保持不变") + "\">";
        if (!error.empty()) {
            body += "<div class=\"error\">" + html_escape(error) + "</div>";
        }
        body += "<button class=\"btn\" type=\"submit\">保存</button> ";
        body += "<a class=\"btn secondary\" href=\"/?code=" + url_encode(code) + "\">返回</a>";
        body += "</form></div>";
        body += "<div class=\"note\">当前版本使用局域网 ws:// 明文连接。令牌只写不回显，保存在设备 secrets.json。</div>";
        return make_page("电脑桥接", body);
    }

    std::string save_bridge(const std::map<std::string, std::string>& params) {
        const auto get = [&](const char* key) {
            auto it = params.find(key);
            return it == params.end() ? std::string() : it->second;
        };
        const bool enabled = get("enabled") == "1";
        const auto url = get("url");
        const auto token = get("token");
        if (enabled && !(url.rfind("ws://", 0) == 0 && url.size() > 5)) {
            return bridge_page("地址需以 ws:// 开头");
        }
        std::string save_error;
        std::string validation_error;
        {
            std::lock_guard<std::mutex> lock(model_mutex);
            if (!model) {
                return html_response(500, "Internal Server Error",
                                     make_page("错误", "<h1>配置不可用</h1>"));
            }
            auto& bridge = model->bridge_config();
            if (enabled && token.empty() && bridge.token.empty()) {
                validation_error = "启用桥接需要填写令牌";
            }
            else {
                bridge.enabled = enabled;
                bridge.url = url;
                if (!token.empty()) {
                    bridge.token = token;
                }
                if (!storage::save_providers(*model, save_error)) {
                    LOG_WARN("pairing bridge save failed: {}", save_error);
                }
            }
        }
        if (!validation_error.empty()) {
            return bridge_page(validation_error);
        }
        if (!save_error.empty()) {
            return html_response(500, "Internal Server Error",
                                 make_page("保存失败", "<h1>配置保存失败</h1>"));
        }
        return redirect_response("/?code=" + url_encode(code));
    }

    std::string claude_code_page(const std::string& error) {
        model::ChatBackend backend = model::ChatBackend::DirectApi;
        model::ClaudeCodeConfig claude;
        {
            std::lock_guard<std::mutex> lock(model_mutex);
            if (model) {
                backend = model->chat_backend();
                claude = model->claude_code_config();
            }
        }
        if (claude.workspace.empty()) {
            claude.workspace = storage::default_claude_workspace();
        }
        std::string body;
        body += "<h1>本机 Claude Code</h1>";
        body += "<div class=\"sub\">在设备本机运行 Claude Code，可配置接口地址与认证令牌跳过登录</div>";
        body += "<div class=\"card\"><form method=\"post\" action=\"/claude-code\">";
        body += "<input type=\"hidden\" name=\"code\" value=\"" + html_escape(code) + "\">";

        body += "<label for=\"mode\">对话模式</label><select id=\"mode\" name=\"mode\">";
        body += std::string("<option value=\"direct\"") +
                (backend == model::ChatBackend::LocalClaudeCode ? "" : " selected") +
                ">直连模型接口</option>";
        body += std::string("<option value=\"claude_code\"") +
                (backend == model::ChatBackend::LocalClaudeCode ? " selected" : "") +
                ">本机 Claude Code</option></select>";

        body += "<label for=\"workspace\">工作区目录</label>";
        body += "<input id=\"workspace\" name=\"workspace\" value=\"" +
                html_escape(claude.workspace) + "\" required>";

        body += "<label for=\"base_url\">接口地址</label>";
        body += "<input id=\"base_url\" name=\"base_url\" value=\"" +
                html_escape(claude.base_url) +
                "\" placeholder=\"https://api.anthropic.com 或自定义网关\">";

        body += "<label for=\"model\">模型名称</label>";
        body += "<input id=\"model\" name=\"model\" value=\"" +
                html_escape(claude.model) + "\" placeholder=\"可留空使用默认模型\">";

        body += "<label for=\"token\">认证令牌</label>";
        body += "<input id=\"token\" name=\"token\" type=\"password\" value=\"\" "
                "autocomplete=\"off\" placeholder=\"" +
                std::string(claude.auth_token.empty() ? "未配置，请输入" : "已保存，留空保持不变") +
                "\">";
        if (!error.empty()) {
            body += "<div class=\"error\">" + html_escape(error) + "</div>";
        }
        body += "<button class=\"btn\" type=\"submit\">保存</button> ";
        body += "<a class=\"btn secondary\" href=\"/?code=" + url_encode(code) + "\">返回</a>";
        body += "</form></div>";
        body += "<div class=\"note\">保存时写入 ~/.claude/settings.json 与 ~/.claude.json 以跳过登录提示，"
                "令牌同时保存到设备 0600 权限的 secrets.json，不写入日志。设备需先通过官方 apt 源安装 claude-code。</div>";
        return make_page("本机 Claude Code", body);
    }

    std::string save_claude_code(const std::map<std::string, std::string>& params) {
        const auto get = [&](const char* key) {
            auto it = params.find(key);
            return it == params.end() ? std::string() : it->second;
        };
        const bool local = get("mode") == "claude_code";
        auto workspace = get("workspace");
        const auto base_url = get("base_url");
        const auto model_name = get("model");
        const auto token = get("token");
        if (workspace.empty()) {
            workspace = storage::default_claude_workspace();
        }
        if (!base_url.empty() && base_url.rfind("http://", 0) != 0 &&
            base_url.rfind("https://", 0) != 0) {
            return claude_code_page("接口地址需以 http:// 或 https:// 开头");
        }

        std::string save_error;
        model::ClaudeCodeConfig working;
        {
            std::lock_guard<std::mutex> lock(model_mutex);
            if (!model) {
                return html_response(500, "Internal Server Error",
                                     make_page("错误", "<h1>配置不可用</h1>"));
            }
            model->set_chat_backend(local ? model::ChatBackend::LocalClaudeCode
                                          : model::ChatBackend::DirectApi);
            auto& claude = model->claude_code_config();
            claude.workspace = workspace;
            claude.base_url = base_url;
            claude.model = model_name;
            if (!token.empty()) {
                claude.auth_token = token;
            }
            working = claude;
            if (!storage::save_providers(*model, save_error)) {
                LOG_WARN("pairing claude code save failed: {}", save_error);
            }
        }
        if (save_error.empty()) {
            std::string config_error;
            if (!storage::write_claude_config(working, config_error)) {
                save_error = config_error;
            }
        }
        if (!save_error.empty()) {
            return html_response(500, "Internal Server Error",
                                 make_page("保存失败", "<h1>配置保存失败</h1>"));
        }
        return redirect_response("/?code=" + url_encode(code));
    }

    std::string handle_request(const std::string& method,
                               const std::string& target,
                               const std::string& body) {
        const auto question = target.find('?');
        const auto path = question == std::string::npos ? target : target.substr(0, question);
        const auto query = question == std::string::npos ? std::string() : target.substr(question + 1);
        auto params = parse_params(query);

        if (method == "POST") {
            for (const auto& [key, value] : parse_params(body)) {
                params[key] = value;
            }
        }
        const auto code_it = params.find("code");
        const bool code_ok = code_it != params.end() && code_it->second == code;

        if (method != "GET" && method != "POST") {
            return html_response(405, "Method Not Allowed",
                                 make_page("不支持", "<h1>不支持的请求</h1>"));
        }
        if (path == "/save" && method == "POST") {
            if (!code_ok) {
                return html_response(403, "Forbidden", login_page(true));
            }
            return save_provider(params);
        }
        if (path == "/bridge") {
            if (!code_ok) {
                return html_response(403, "Forbidden", login_page(true));
            }
            if (method == "POST") {
                return save_bridge(params);
            }
            return html_response(200, "OK", bridge_page(""));
        }
        if (path == "/claude-code") {
            if (!code_ok) {
                return html_response(403, "Forbidden", login_page(true));
            }
            if (method == "POST") {
                return save_claude_code(params);
            }
            return html_response(200, "OK", claude_code_page(""));
        }
        if (path == "/") {
            if (!code_ok) {
                const bool wrong = params.count("code") > 0;
                return html_response(wrong ? 403 : 200, wrong ? "Forbidden" : "OK",
                                     wrong ? login_page(true) : login_page(false));
            }
            return html_response(200, "OK", providers_page());
        }
        if (path == "/edit" && method == "GET") {
            if (!code_ok) {
                return html_response(403, "Forbidden", login_page(true));
            }
            const auto id_it = params.find("id");
            const bool is_new = params.count("new") > 0;
            const std::string id = id_it == params.end() ? std::string() : id_it->second;
            return html_response(200, "OK", edit_page(id, is_new || id.empty(), ""));
        }
        return html_response(404, "Not Found",
                             make_page("未找到", "<h1>页面不存在</h1>"));
    }

    void handle_client(int fd) {
        timeval timeout{};
        timeout.tv_sec = 3;
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

        std::string method;
        std::string target;
        std::map<std::string, std::string> headers;
        std::string body;
        if (!read_request(fd, method, target, headers, body)) {
            return;
        }
        const auto request = handle_request(method, target, body);
        send_all(fd, request);
    }

    void run() {
        while (!stop.load()) {
            pollfd descriptor{};
            descriptor.fd = listen_fd;
            descriptor.events = POLLIN;
            const int ready = ::poll(&descriptor, 1, 150);
            if (ready <= 0) {
                continue;
            }
            if ((descriptor.revents & POLLIN) == 0) {
                continue;
            }
            const int client = ::accept(listen_fd, nullptr, nullptr);
            if (client < 0) {
                if (errno == EINTR) {
                    continue;
                }
                continue;
            }
            handle_client(client);
            ::close(client);
        }
    }
};

PairingServer::PairingServer() : impl_(std::make_unique<Impl>()) {}

PairingServer::~PairingServer() {
    stop();
}

PairingInfo PairingServer::start(model::BaseModel& model) {
    PairingInfo info;
    stop();
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->stop.store(false);
    impl_->model = &model;

    std::random_device device;
    std::mt19937 generator(device());
    impl_->code = std::to_string(1000 + static_cast<int>(generator() % 9000));

    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        info.error = "无法创建网络服务";
        return info;
    }
    int reuse = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = 0;
    if (::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        ::close(fd);
        info.error = "无法绑定网络端口";
        return info;
    }
    if (::listen(fd, 4) != 0) {
        ::close(fd);
        info.error = "无法监听网络端口";
        return info;
    }
    socklen_t length = sizeof(address);
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        ::close(fd);
        info.error = "无法获取网络端口";
        return info;
    }
    impl_->listen_fd = fd;
    impl_->port = ntohs(address.sin_port);

    const auto ip = local_ipv4();
    info.url = "http://" + ip + ":" + std::to_string(impl_->port) + "/";
    info.code = impl_->code;
    info.ok = true;

    impl_->worker = std::thread([this]() { impl_->run(); });
    LOG_INFO("pairing server started at {}", info.url);
    return info;
}

void PairingServer::stop() {
    if (!impl_) {
        return;
    }
    if (impl_->worker.joinable() || impl_->listen_fd >= 0) {
        impl_->stop.store(true);
        if (impl_->worker.joinable()) {
            impl_->worker.join();
        }
        if (impl_->listen_fd >= 0) {
            ::close(impl_->listen_fd);
            impl_->listen_fd = -1;
        }
        LOG_INFO("pairing server stopped");
    }
}

bool PairingServer::running() const {
    return impl_ && impl_->worker.joinable() && !impl_->stop.load();
}

} // namespace net
