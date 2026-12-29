#pragma once

#include "core/types.h"

#include <filesystem>

namespace shellco {

enum class LoadSource { fresh, primary, backup };

struct LoadedCompany {
    CompanyState state;
    LoadSource source{};
    std::string primary_error;
};

LoadedCompany load_company(const std::filesystem::path&);
void save_company(const std::filesystem::path&, const CompanyState&);
Catalog load_catalog(const std::filesystem::path&);
std::string capture_property(const std::filesystem::path&, Position, Seconds);

}
