#pragma once

#include <filesystem>
#include <string_view>

namespace shellco::io {
void atomic_write(const std::filesystem::path&, std::string_view contents, bool preserve_primary);
}
