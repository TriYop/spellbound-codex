#include "preset_builder/services/sha256_file.hpp"

#include "picosha2.h"

#include <fstream>
#include <stdexcept>
#include <vector>

namespace pb {

std::string sha256File(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) throw std::runtime_error("sha256File: cannot open '" + path + "'");
    std::vector<unsigned char> hash(picosha2::k_digest_size);
    picosha2::hash256(ifs, hash.begin(), hash.end());
    return picosha2::bytes_to_hex_string(hash.begin(), hash.end());
}

} // namespace pb
