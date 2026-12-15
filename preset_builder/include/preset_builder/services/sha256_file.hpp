#pragma once

#include <string>

namespace pb {

// SHA-256 hex digest (64 chars) of a file's bytes. Throws std::runtime_error
// if the file cannot be opened.
std::string sha256File(const std::string& path);

} // namespace pb
