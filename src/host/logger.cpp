#include "host/logger.h"
#include "config.h"

#include <Windows.h>
#include <ctime>
#include <fstream>
#include <iomanip>

namespace shellco::host {

void Logger::write(std::string_view severity, std::string_view message) noexcept {
    try {
        std::scoped_lock lock(mutex_);
        std::filesystem::create_directories(path_.parent_path());
        std::error_code error;
        if (const auto size = std::filesystem::file_size(path_, error); !error && size >= 512 * 1024) {
            auto previous = path_;
            previous += ".1";
            MoveFileExW(path_.c_str(), previous.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        }
        std::ofstream out(path_, std::ios::app);
        if (!out) {
            OutputDebugStringA(SHELLCO_MOD_ID ": could not open log\n");
            return;
        }
        const auto now = std::time(nullptr);
        std::tm timestamp{};
        localtime_s(&timestamp, &now);
        out << std::put_time(&timestamp, "%Y-%m-%d %H:%M:%S") << " [" << severity << "] " << message << '\n';
    } catch (...) {
        OutputDebugStringA(SHELLCO_MOD_ID ": logging failed\n");
    }
}

}
