/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "bridge_client.h"

#include "logger.h"

#include <json-c/json.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <netdb.h>
#include <poll.h>
#include <random>
#include <string>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

namespace net {
namespace {

constexpr std::size_t kMaxResponseBytes = 1024 * 1024;
constexpr std::size_t kMaxHttpHeaderBytes = 16 * 1024;
const char* const kWsGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

using Clock = std::chrono::steady_clock;

enum class WaitResult {
    Ready,
    Timeout,
    Cancelled,
    Error,
};

int remaining_ms(Clock::time_point deadline) {
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return remaining > 0 ? static_cast<int>(remaining) : 0;
}

WaitResult wait_fd(int fd,
                   short events,
                   Clock::time_point deadline,
                   const std::atomic<bool>* cancel) {
    while (true) {
        if (cancel && cancel->load()) {
            return WaitResult::Cancelled;
        }
        const int left = remaining_ms(deadline);
        if (left <= 0) {
            return WaitResult::Timeout;
        }
        pollfd pfd{};
        pfd.fd = fd;
        pfd.events = events;
        const int rc = ::poll(&pfd, 1, std::min(left, 100));
        if (rc > 0) {
            return WaitResult::Ready;
        }
        if (rc < 0 && errno != EINTR) {
            return WaitResult::Error;
        }
    }
}

void random_bytes(unsigned char* out, std::size_t count) {
    std::random_device device;
    for (std::size_t i = 0; i < count; ++i) {
        out[i] = static_cast<unsigned char>(device());
    }
}

std::string base64_encode(const unsigned char* data, std::size_t length) {
    static const char* kAlphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((length + 2) / 3) * 4);
    for (std::size_t i = 0; i < length; i += 3) {
        const unsigned int b0 = data[i];
        const unsigned int b1 = i + 1 < length ? data[i + 1] : 0;
        const unsigned int b2 = i + 2 < length ? data[i + 2] : 0;
        const unsigned int triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kAlphabet[(triple >> 18) & 0x3F]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3F]);
        out.push_back(i + 1 < length ? kAlphabet[(triple >> 6) & 0x3F] : '=');
        out.push_back(i + 2 < length ? kAlphabet[triple & 0x3F] : '=');
    }
    return out;
}

uint32_t rotate_left(uint32_t value, int bits) {
    return (value << bits) | (value >> (32 - bits));
}

std::array<unsigned char, 20> sha1(const std::string& input) {
    uint32_t h0 = 0x67452301;
    uint32_t h1 = 0xEFCDAB89;
    uint32_t h2 = 0x98BADCFE;
    uint32_t h3 = 0x10325476;
    uint32_t h4 = 0xC3D2E1F0;

    std::string message = input;
    const uint64_t bit_length = static_cast<uint64_t>(message.size()) * 8;
    message.push_back(static_cast<char>(0x80));
    while ((message.size() % 64) != 56) {
        message.push_back('\0');
    }
    for (int shift = 56; shift >= 0; shift -= 8) {
        message.push_back(static_cast<char>((bit_length >> shift) & 0xFF));
    }

    for (std::size_t offset = 0; offset < message.size(); offset += 64) {
        uint32_t w[80]{};
        for (int i = 0; i < 16; ++i) {
            const auto* chunk = reinterpret_cast<const unsigned char*>(message.data() + offset + i * 4);
            w[i] = (static_cast<uint32_t>(chunk[0]) << 24) |
                   (static_cast<uint32_t>(chunk[1]) << 16) |
                   (static_cast<uint32_t>(chunk[2]) << 8) |
                   static_cast<uint32_t>(chunk[3]);
        }
        for (int i = 16; i < 80; ++i) {
            w[i] = rotate_left(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        uint32_t a = h0;
        uint32_t b = h1;
        uint32_t c = h2;
        uint32_t d = h3;
        uint32_t e = h4;
        for (int i = 0; i < 80; ++i) {
            uint32_t f = 0;
            uint32_t k = 0;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999;
            }
            else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1;
            }
            else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDC;
            }
            else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6;
            }
            const uint32_t temp = rotate_left(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotate_left(b, 30);
            b = a;
            a = temp;
        }
        h0 += a;
        h1 += b;
        h2 += c;
        h3 += d;
        h4 += e;
    }

    std::array<unsigned char, 20> digest{};
    const uint32_t words[5] = {h0, h1, h2, h3, h4};
    for (int i = 0; i < 5; ++i) {
        digest[i * 4] = static_cast<unsigned char>((words[i] >> 24) & 0xFF);
        digest[i * 4 + 1] = static_cast<unsigned char>((words[i] >> 16) & 0xFF);
        digest[i * 4 + 2] = static_cast<unsigned char>((words[i] >> 8) & 0xFF);
        digest[i * 4 + 3] = static_cast<unsigned char>(words[i] & 0xFF);
    }
    return digest;
}

bool parse_ws_url(const std::string& url,
                  std::string& host,
                  std::string& port,
                  std::string& path,
                  std::string& authority) {
    if (url.rfind("ws://", 0) != 0) {
        return false;
    }
    const std::string rest = url.substr(5);
    const auto slash = rest.find('/');
    authority = slash == std::string::npos ? rest : rest.substr(0, slash);
    path = slash == std::string::npos ? "/" : rest.substr(slash);
    if (authority.empty()) {
        return false;
    }
    for (char ch : authority + path) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 0x20 || uc == 0x7F || ch == '\r' || ch == '\n' || ch == ' ') {
            return false;
        }
    }
    if (authority[0] == '[') {
        const auto close = authority.find(']');
        if (close == std::string::npos || close <= 1) {
            return false;
        }
        host = authority.substr(1, close - 1);
        if (close + 1 < authority.size()) {
            if (authority[close + 1] != ':') {
                return false;
            }
            port = authority.substr(close + 2);
        }
        else {
            port = "80";
        }
    }
    else {
        const auto colon = authority.rfind(':');
        if (colon != std::string::npos && authority.find(':') == colon) {
            host = authority.substr(0, colon);
            port = authority.substr(colon + 1);
        }
        else {
            host = authority;
            port = "80";
        }
    }
    if (host.empty() || port.empty()) {
        return false;
    }
    for (char ch : port) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    const long port_number = std::atol(port.c_str());
    if (port_number <= 0 || port_number > 65535) {
        return false;
    }
    return true;
}

int connect_socket(const std::string& host,
                   const std::string& port,
                   Clock::time_point deadline,
                   const std::atomic<bool>* cancel,
                   std::string& error) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* addresses = nullptr;
    const int resolve = ::getaddrinfo(host.c_str(), port.c_str(), &hints, &addresses);
    if (resolve != 0 || !addresses) {
        error = "无法解析桥接服务地址";
        return -1;
    }

    int connected_fd = -1;
    bool timed_out = false;
    bool cancelled = false;
    for (addrinfo* item = addresses; item; item = item->ai_next) {
        const int fd = ::socket(item->ai_family, item->ai_socktype, item->ai_protocol);
        if (fd < 0) {
            continue;
        }
#ifdef SO_NOSIGPIPE
        int one = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
        const int flags = ::fcntl(fd, F_GETFL, 0);
        if (flags >= 0) {
            ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        }
        int rc = ::connect(fd, item->ai_addr, item->ai_addrlen);
        bool connected = rc == 0;
        if (!connected && errno == EINPROGRESS) {
            const auto wait = wait_fd(fd, POLLOUT, deadline, cancel);
            if (wait == WaitResult::Ready) {
                int socket_error = 0;
                socklen_t length = sizeof(socket_error);
                if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &socket_error, &length) == 0 &&
                    socket_error == 0) {
                    connected = true;
                }
            }
            else if (wait == WaitResult::Timeout) {
                timed_out = true;
            }
            else if (wait == WaitResult::Cancelled) {
                cancelled = true;
            }
        }
        if (connected) {
            connected_fd = fd;
            break;
        }
        ::close(fd);
        if (timed_out || cancelled) {
            break;
        }
    }
    ::freeaddrinfo(addresses);

    if (connected_fd < 0) {
        if (cancelled) {
            error = "已取消";
        }
        else if (timed_out) {
            error = "连接桥接服务超时";
        }
        else {
            error = "无法连接桥接服务，请确认电脑端服务已启动且网络可达";
        }
    }
    return connected_fd;
}

class WebSocketClient {
public:
    WebSocketClient(int fd, Clock::time_point deadline, const std::atomic<bool>* cancel)
        : fd_(fd), deadline_(deadline), cancel_(cancel) {}

    ~WebSocketClient() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    bool handshake(const std::string& authority,
                   const std::string& path,
                   const std::string& token,
                   std::string& error) {
        unsigned char key_bytes[16]{};
        random_bytes(key_bytes, sizeof(key_bytes));
        const std::string key = base64_encode(key_bytes, sizeof(key_bytes));

        std::string request;
        request += "GET " + path + " HTTP/1.1\r\n";
        request += "Host: " + authority + "\r\n";
        request += "Upgrade: websocket\r\n";
        request += "Connection: Upgrade\r\n";
        request += "Sec-WebSocket-Key: " + key + "\r\n";
        request += "Sec-WebSocket-Version: 13\r\n";
        request += "Authorization: Bearer " + token + "\r\n";
        request += "\r\n";
        if (!send_all(request, error)) {
            return false;
        }

        std::string response;
        if (!read_until("\r\n\r\n", kMaxHttpHeaderBytes, response, error)) {
            return false;
        }
        const auto line_end = response.find("\r\n");
        const std::string status_line =
            line_end == std::string::npos ? response : response.substr(0, line_end);
        int status_code = 0;
        const auto first_space = status_line.find(' ');
        if (first_space != std::string::npos) {
            status_code = std::atoi(status_line.c_str() + first_space + 1);
        }
        if (status_code == 401 || status_code == 403) {
            error = "桥接令牌无效";
            return false;
        }
        if (status_code != 101) {
            error = "桥接服务拒绝连接（HTTP " + std::to_string(status_code) + "）";
            return false;
        }
        std::string accept_header;
        std::size_t start = line_end == std::string::npos ? response.size() : line_end + 2;
        while (start < response.size()) {
            const auto end = response.find("\r\n", start);
            const std::string line =
                response.substr(start, end == std::string::npos ? std::string::npos : end - start);
            const auto colon = line.find(':');
            if (colon != std::string::npos) {
                std::string name = line.substr(0, colon);
                for (char& ch : name) {
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                }
                if (name == "sec-websocket-accept") {
                    accept_header = line.substr(colon + 1);
                    while (!accept_header.empty() &&
                           (accept_header.front() == ' ' || accept_header.front() == '\t')) {
                        accept_header.erase(accept_header.begin());
                    }
                    while (!accept_header.empty() &&
                           (accept_header.back() == ' ' || accept_header.back() == '\t')) {
                        accept_header.pop_back();
                    }
                }
            }
            if (end == std::string::npos) {
                break;
            }
            start = end + 2;
        }
        const auto expected_digest = sha1(key + kWsGuid);
        const std::string expected = base64_encode(expected_digest.data(), expected_digest.size());
        if (accept_header != expected) {
            error = "桥接服务握手校验失败";
            return false;
        }
        return true;
    }

    bool send_frame(unsigned char opcode, const std::string& payload, std::string& error) {
        std::string frame;
        frame.reserve(payload.size() + 14);
        frame.push_back(static_cast<char>(0x80 | (opcode & 0x0F)));
        const std::size_t length = payload.size();
        if (length < 126) {
            frame.push_back(static_cast<char>(0x80 | length));
        }
        else if (length <= 0xFFFF) {
            frame.push_back(static_cast<char>(0x80 | 126));
            frame.push_back(static_cast<char>((length >> 8) & 0xFF));
            frame.push_back(static_cast<char>(length & 0xFF));
        }
        else {
            frame.push_back(static_cast<char>(0x80 | 127));
            for (int shift = 56; shift >= 0; shift -= 8) {
                frame.push_back(static_cast<char>((static_cast<uint64_t>(length) >> shift) & 0xFF));
            }
        }
        unsigned char mask[4]{};
        random_bytes(mask, sizeof(mask));
        frame.append(reinterpret_cast<const char*>(mask), sizeof(mask));
        const std::size_t offset = frame.size();
        frame.resize(offset + length);
        for (std::size_t i = 0; i < length; ++i) {
            frame[offset + i] =
                static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i % 4]);
        }
        return send_all(frame, error);
    }

    bool recv_text(std::string& output, std::string& error) {
        std::string message;
        bool started = false;
        while (true) {
            unsigned char head[2]{};
            if (!read_exact(head, sizeof(head), error)) {
                return false;
            }
            const bool fin = (head[0] & 0x80) != 0;
            const unsigned char opcode = head[0] & 0x0F;
            const bool masked = (head[1] & 0x80) != 0;
            uint64_t length = head[1] & 0x7F;
            if (length == 126) {
                unsigned char extended[2]{};
                if (!read_exact(extended, sizeof(extended), error)) {
                    return false;
                }
                length = (static_cast<uint64_t>(extended[0]) << 8) | extended[1];
            }
            else if (length == 127) {
                unsigned char extended[8]{};
                if (!read_exact(extended, sizeof(extended), error)) {
                    return false;
                }
                length = 0;
                for (unsigned char byte : extended) {
                    length = (length << 8) | byte;
                }
            }
            if (length > kMaxResponseBytes) {
                error = "桥接响应过大";
                return false;
            }
            unsigned char mask[4]{};
            if (masked && !read_exact(mask, sizeof(mask), error)) {
                return false;
            }
            std::string payload(static_cast<std::size_t>(length), '\0');
            if (length > 0 && !read_exact(reinterpret_cast<unsigned char*>(&payload[0]),
                                          static_cast<std::size_t>(length),
                                          error)) {
                return false;
            }
            if (masked) {
                for (std::size_t i = 0; i < payload.size(); ++i) {
                    payload[i] = static_cast<char>(
                        static_cast<unsigned char>(payload[i]) ^ mask[i % 4]);
                }
            }

            if (opcode == 0x8) {
                std::string ignored;
                send_frame(0x8, "", ignored);
                error = "桥接连接已关闭";
                return false;
            }
            if (opcode == 0x9) {
                std::string ignored;
                if (!send_frame(0xA, payload, ignored)) {
                    error = "桥接连接已关闭";
                    return false;
                }
                continue;
            }
            if (opcode == 0xA) {
                continue;
            }
            if (opcode == 0x1) {
                if (started) {
                    error = "桥接响应格式无效";
                    return false;
                }
                started = true;
                message += payload;
            }
            else if (opcode == 0x0) {
                if (!started) {
                    error = "桥接响应格式无效";
                    return false;
                }
                message += payload;
            }
            else {
                error = "桥接响应格式无效";
                return false;
            }
            if (fin && started) {
                output = std::move(message);
                return true;
            }
        }
    }

private:
    bool send_all(const std::string& data, std::string& error) {
        std::size_t sent = 0;
        while (sent < data.size()) {
            if (cancel_ && cancel_->load()) {
                error = "已取消";
                return false;
            }
#ifdef MSG_NOSIGNAL
            const ssize_t written =
                ::send(fd_, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
#else
            const ssize_t written = ::send(fd_, data.data() + sent, data.size() - sent, 0);
#endif
            if (written > 0) {
                sent += static_cast<std::size_t>(written);
                continue;
            }
            if (written < 0 && errno == EINTR) {
                continue;
            }
            if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                const auto wait = wait_fd(fd_, POLLOUT, deadline_, cancel_);
                if (wait == WaitResult::Ready) {
                    continue;
                }
                error = wait == WaitResult::Cancelled ? "已取消" : "桥接请求超时";
                return false;
            }
            error = "桥接连接已断开";
            return false;
        }
        return true;
    }

    bool read_exact(unsigned char* out, std::size_t count, std::string& error) {
        std::size_t filled = 0;
        while (filled < count) {
            if (!buffer_.empty()) {
                const std::size_t take = std::min(count - filled, buffer_.size());
                std::memcpy(out + filled, buffer_.data(), take);
                buffer_.erase(0, take);
                filled += take;
                continue;
            }
            if (!receive_more(error)) {
                return false;
            }
        }
        return true;
    }

    bool read_until(const std::string& delimiter,
                    std::size_t max_bytes,
                    std::string& out,
                    std::string& error) {
        while (true) {
            const auto found = buffer_.find(delimiter);
            if (found != std::string::npos) {
                const std::size_t end = found + delimiter.size();
                out = buffer_.substr(0, end);
                buffer_.erase(0, end);
                return true;
            }
            if (buffer_.size() > max_bytes) {
                error = "桥接服务响应头过大";
                return false;
            }
            if (!receive_more(error)) {
                return false;
            }
        }
    }

    bool receive_more(std::string& error) {
        char temp[4096];
        while (true) {
            if (cancel_ && cancel_->load()) {
                error = "已取消";
                return false;
            }
            const ssize_t received = ::recv(fd_, temp, sizeof(temp), 0);
            if (received > 0) {
                buffer_.append(temp, static_cast<std::size_t>(received));
                return true;
            }
            if (received == 0) {
                error = "桥接连接已关闭";
                return false;
            }
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                const auto wait = wait_fd(fd_, POLLIN, deadline_, cancel_);
                if (wait == WaitResult::Ready) {
                    continue;
                }
                error = wait == WaitResult::Cancelled ? "已取消" : "桥接请求超时";
                return false;
            }
            error = "桥接连接已断开";
            return false;
        }
    }

    int fd_{-1};
    Clock::time_point deadline_;
    const std::atomic<bool>* cancel_{nullptr};
    std::string buffer_;
};

std::string json_string(json_object* obj, const char* key) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return {};
    }
    const char* value = json_object_get_string(field);
    return value ? std::string(value) : std::string();
}

bool json_bool(json_object* obj, const char* key, bool fallback) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_boolean(field) != 0;
}

json_object* parse_json_object(const std::string& text) {
    if (text.empty()) {
        return nullptr;
    }
    json_tokener* tokener = json_tokener_new();
    json_object* root =
        json_tokener_parse_ex(tokener, text.c_str(), static_cast<int>(text.size()));
    const auto error = json_tokener_get_error(tokener);
    json_tokener_free(tokener);
    if (!root || error != json_tokener_success ||
        !json_object_is_type(root, json_type_object)) {
        if (root) {
            json_object_put(root);
        }
        return nullptr;
    }
    return root;
}

struct RoundtripResult {
    bool ok{false};
    json_object* response{nullptr};
    std::string error;
};

RoundtripResult roundtrip(const std::string& url,
                          const std::string& token,
                          const std::string& payload,
                          int timeout_seconds,
                          const std::atomic<bool>* cancel) {
    RoundtripResult result;
    if (token.empty()) {
        result.error = "未配置桥接令牌";
        return result;
    }
    if (token.find('\r') != std::string::npos || token.find('\n') != std::string::npos) {
        result.error = "桥接令牌包含非法字符";
        return result;
    }
    std::string host;
    std::string port;
    std::string path;
    std::string authority;
    if (!parse_ws_url(url, host, port, path, authority)) {
        result.error = "桥接地址需以 ws:// 开头且格式正确";
        return result;
    }

    const int timeout = std::clamp(timeout_seconds, 1, 600);
    const auto deadline = Clock::now() + std::chrono::seconds(timeout);
    std::string error;
    const int fd = connect_socket(host, port, deadline, cancel, error);
    if (fd < 0) {
        result.error = error;
        return result;
    }
    WebSocketClient client(fd, deadline, cancel);
    if (!client.handshake(authority, path, token, error)) {
        result.error = error;
        return result;
    }
    if (!client.send_frame(0x1, payload, error)) {
        result.error = error;
        return result;
    }
    std::string response_text;
    if (!client.recv_text(response_text, error)) {
        result.error = error;
        return result;
    }
    json_object* parsed = parse_json_object(response_text);
    if (!parsed) {
        result.error = "桥接响应格式无效";
        return result;
    }
    result.ok = true;
    result.response = parsed;
    return result;
}

} // namespace

BridgePingResult ping_bridge(const std::string& url,
                             const std::string& token,
                             int timeout_seconds,
                             const std::atomic<bool>* cancel) {
    BridgePingResult result;
    json_object* request = json_object_new_object();
    json_object_object_add(request, "type", json_object_new_string("ping"));
    json_object_object_add(request, "id", json_object_new_string("1"));
    const char* text = json_object_to_json_string_ext(request, JSON_C_TO_STRING_PLAIN);
    const std::string payload = text ? text : "{}";
    json_object_put(request);

    auto response = roundtrip(url, token, payload, timeout_seconds, cancel);
    if (!response.ok || !response.response) {
        result.error = response.error.empty() ? "桥接服务无响应" : response.error;
        return result;
    }
    json_object* root = response.response;
    const std::string type = json_string(root, "type");
    if (type != "pong" || !json_bool(root, "ok", false)) {
        result.error = json_string(root, "error");
        if (result.error.empty()) {
            result.error = "桥接响应格式无效";
        }
        json_object_put(root);
        return result;
    }
    result.ok = true;
    result.workspace = json_string(root, "workspace");
    json_object_put(root);
    return result;
}

ToolResult execute_bridge_tool(const std::string& url,
                               const std::string& token,
                               const std::string& name,
                               const std::string& arguments_json,
                               int timeout_seconds,
                               const std::atomic<bool>* cancel) {
    ToolResult result;
    if (name.empty()) {
        result.output = "工具名称为空";
        return result;
    }
    json_object* arguments = parse_json_object(arguments_json.empty() ? "{}" : arguments_json);
    if (!arguments) {
        result.output = "工具参数不是有效的 JSON 对象";
        return result;
    }

    json_object* request = json_object_new_object();
    json_object_object_add(request, "type", json_object_new_string("request"));
    json_object_object_add(request, "id", json_object_new_string("1"));
    json_object_object_add(request, "tool", json_object_new_string(name.c_str()));
    json_object_object_add(request, "arguments", arguments);
    const char* text = json_object_to_json_string_ext(request, JSON_C_TO_STRING_PLAIN);
    const std::string payload = text ? text : "{}";
    json_object_put(request);

    auto response = roundtrip(url, token, payload, timeout_seconds, cancel);
    if (!response.ok || !response.response) {
        result.output = response.error.empty() ? "桥接服务无响应" : response.error;
        return result;
    }
    json_object* root = response.response;
    const std::string type = json_string(root, "type");
    if (type != "response") {
        result.output = "桥接响应格式无效";
        json_object_put(root);
        return result;
    }
    result.ok = json_bool(root, "ok", false);
    if (result.ok) {
        result.output = json_string(root, "output");
    }
    else {
        result.output = json_string(root, "error");
        if (result.output.empty()) {
            result.output = json_string(root, "output");
        }
        if (result.output.empty()) {
            result.output = "桥接工具执行失败";
        }
    }
    json_object_put(root);
    LOG_INFO("bridge tool {} finished: ok={}", name, result.ok);
    return result;
}

} // namespace net
