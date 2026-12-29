/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"

#include <string>
#include <vector>

namespace storage {

// Directory scanned by Claude Code for user-level skills.
std::string claude_skills_directory();

// Directory used to park disabled skills so Claude Code does not load them.
std::string claude_disabled_skills_directory();

// Loads enabled and disabled skills from the Claude Code home directory.
std::vector<model::SkillConfig> load_skills();

// Creates or updates a skill. Writes SKILL.md under the enabled or disabled
// directory depending on skill.enabled. The id is generated when empty.
bool save_skill(model::SkillConfig& skill, std::string& error);

// Moves a skill between enabled and disabled directories.
bool set_skill_enabled(const model::SkillConfig& skill, bool enabled, std::string& error);

// Removes a skill directory from both enabled and disabled locations.
bool delete_skill(const model::SkillConfig& skill, std::string& error);

} // namespace storage
