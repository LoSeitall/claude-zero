/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"

#include <memory>
#include <string>

namespace net {

struct PairingInfo {
    bool ok{false};
    std::string url;
    std::string code;
    std::string error;
};

// Temporary HTTP server used to edit provider settings from a phone or
// computer on the same network. The server binds to an ephemeral port, asks
// for a 4-digit pairing code on every request, never renders saved API keys,
// and stops accepting connections as soon as stop() is called.
class PairingServer {
public:
    PairingServer();
    ~PairingServer();

    PairingServer(const PairingServer&) = delete;
    PairingServer& operator=(const PairingServer&) = delete;

    // Starts the server and returns the display URL and pairing code.
    // The model must outlive the server.
    PairingInfo start(model::BaseModel& model);
    void stop();
    bool running() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace net
