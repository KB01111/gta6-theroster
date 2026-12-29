#pragma once

#include <filesystem>
#include <mutex>
#include <string_view>

namespace shellco::host {

class Logger {
public:
    explicit Logger(std::filesystem::path path) : path_(std::move(path)) {}
    void write(std::string_view severity, std::string_view message) noexcept;

private:
    std::filesystem::path path_;
    std::mutex mutex_;
};

}
