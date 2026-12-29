#include "io/atomic_file.h"

#include <cerrno>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace shellco::io {
namespace {

[[noreturn]] void fail(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

void write_durable(const std::filesystem::path& path, std::string_view contents) {
#ifdef _WIN32
    FILE* raw = nullptr;
    if (const auto error = _wfopen_s(&raw, path.c_str(), L"wb")) {
        throw std::system_error(error, std::generic_category(), "open transaction file");
    }
#else
    FILE* raw = std::fopen(path.c_str(), "wb");
#endif
    if (!raw) fail("open transaction file");
    std::unique_ptr<FILE, decltype(&std::fclose)> file(raw, std::fclose);
    if (std::fwrite(contents.data(), 1, contents.size(), file.get()) != contents.size() || std::fflush(file.get())) fail("flush transaction file");
#ifdef _WIN32
    if (_commit(_fileno(file.get()))) fail("sync transaction file");
#else
    if (::fsync(::fileno(file.get()))) fail("sync transaction file");
#endif
    if (std::fclose(file.release())) fail("close transaction file");
}

void replace(const std::filesystem::path& temporary, const std::filesystem::path& destination) {
#ifdef _WIN32
    if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "replace transaction file");
    }
#else
    std::filesystem::rename(temporary, destination);
    const auto directory = destination.has_parent_path() ? destination.parent_path() : std::filesystem::path(".");
    const auto fd = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY);
    if (fd >= 0) {
        static_cast<void>(::fsync(fd));
        ::close(fd);
    }
#endif
}

}

void atomic_write(const std::filesystem::path& path, std::string_view contents, bool preserve_primary) {
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
    auto temporary = path;
    temporary += ".tmp";
    auto backup = path;
    backup += ".bak";
    auto backup_temp = backup;
    backup_temp += ".tmp";
    try {
        write_durable(temporary, contents);
        if (preserve_primary) {
            std::ifstream previous(path, std::ios::binary);
            if (!previous) throw std::runtime_error("open previous primary for backup");
            std::string prior{std::istreambuf_iterator<char>(previous), std::istreambuf_iterator<char>()};
            if (previous.bad()) throw std::runtime_error("read previous primary for backup");
            write_durable(backup_temp, prior);
            replace(backup_temp, backup);
        }
        replace(temporary, path);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        std::filesystem::remove(backup_temp, ignored);
        throw;
    }
}

}
