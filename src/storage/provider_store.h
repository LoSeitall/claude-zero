/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"

#include <string>

namespace storage {

std::string config_directory();

// Loads providers and secrets into the model. Returns false when no config
// exists or the config cannot be parsed; the model keeps its defaults.
bool load_providers(model::BaseModel& model, std::string& error);

// Persists providers (config.json) and API keys (secrets.json, mode 0600).
bool save_providers(const model::BaseModel& model, std::string& error);

} // namespace storage
