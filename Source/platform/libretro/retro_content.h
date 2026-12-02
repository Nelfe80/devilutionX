#pragma once

#include <filesystem>
#include <string>

namespace devilution {

// Reject structurally invalid game archives before passing their tables to
// libmpq. This is a header/bounds check, not a complete archive integrity check.
bool ValidateContentArchive(const std::filesystem::path &path, std::string &reason);

} // namespace devilution
