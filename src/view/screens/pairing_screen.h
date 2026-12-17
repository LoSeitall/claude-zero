/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "pairing_server.h"

namespace screen {

class PairingScreen : public BaseScreen {
public:
    PairingScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~PairingScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    net::PairingServer server_;
    net::PairingInfo info_;
    bool stopped_{false};
};

} // namespace screen
