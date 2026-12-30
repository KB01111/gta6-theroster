#include "host/phone_app.h"
#include "host/vicehook_backend.h"

#ifdef SHELLCO_VISE
#include <vise.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>
#include <stdexcept>

namespace shellco::host {
namespace {

HMODULE module_handle{};
constexpr auto build_poll_limit = std::chrono::seconds(30);

std::filesystem::path module_path(HMODULE module) {
    std::wstring name(32768, L'\0');
    const auto length = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
    if (!length || length >= name.size()) return {};
    name.resize(length);
    return name;
}

std::filesystem::path configured_mods() {
    std::wstring path(32768, L'\0');
    const auto count = GetEnvironmentVariableW(L"SHELLCO_MODS_DIR", path.data(), static_cast<DWORD>(path.size()));
    if (!count || count >= path.size()) return {};
    path.resize(count);
    return path;
}

std::filesystem::path resolve_mod_directory() {
    const auto own = module_path(module_handle);
    const auto hook = GetModuleHandleW(
#ifdef SHELLCO_VISE
        L"vise_core.dll"
#else
        L"ViceHook.dll"
#endif
    );
    const auto core = hook ? module_path(hook).parent_path() : std::filesystem::path{};
    const auto runner = module_path(nullptr).parent_path();
    std::array candidates{configured_mods(), own.parent_path(), core, core / "mods", core / "plugins",
                          runner / "mods", runner / "plugins"};
    for (const auto& candidate : candidates) {
        if (candidate.empty() || !candidate.is_absolute()) continue;
        const auto folder = candidate.filename().wstring();
        if (candidate != candidates.front() && _wcsicmp(folder.c_str(), L"mods") != 0 &&
            _wcsicmp(folder.c_str(), L"plugins") != 0) continue;
        std::error_code error;
        const auto plugin = candidate / (std::string(config::id) + ".asi");
        if (std::filesystem::is_regular_file(plugin, error) && !error) return candidate / config::id;
    }
    throw std::runtime_error("Unable to resolve deployed mods directory. Set SHELLCO_MODS_DIR to its absolute path.");
}

class DataLock {
public:
    explicit DataLock(const std::filesystem::path& directory) {
        std::filesystem::create_directories(directory);
        const auto path = directory / "company.lock";
        handle_ = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "open exclusive company writer lock");
        }
    }
    ~DataLock() { CloseHandle(handle_); }
    DataLock(const DataLock&) = delete;
    DataLock& operator=(const DataLock&) = delete;

private:
    HANDLE handle_{INVALID_HANDLE_VALUE};
};

struct Runtime {
    explicit Runtime(const std::filesystem::path& root)
        : logger(root / "data" / (std::string(config::id) + ".log")), lock(root / "data"), backend(logger),
          phone(logger, module_handle), company(backend, root) {
        backend.phone(&phone);
        const auto initial = company.snapshot();
        logger.write("INFO", std::string(config::name) + " " + config::version + " started with " +
            std::to_string(initial->catalog.size()) + " properties, " + std::to_string(initial->state.members.size()) +
            " crew, treasury $" + std::to_string(initial->state.treasury));
        logger.write("INFO", "F6 panel, F7 recruit, F8 follow, F9 buy nearby, F10 capture, F11 prepare unload");
    }
    bool prepare_on_fiber() noexcept {
        const auto world = backend.cleanup();
        const auto ui = phone.shutdown();
        if (!world || !ui) return false;
        prepared = true;
        showNotification("Company saved. Ready to unload or reload.");
        logger.write("INFO", "Ready to unload: ped, marker, and phone cleanup complete");
        return true;
    }
    void stop_off_fiber() noexcept {
        phone.release_overlay();
        company.flush();
        if (!prepared) logger.write("WARN", "Host unloaded outside the script fiber before Prepare Unload; game object cleanup could not run");
        else logger.write("INFO", "Plugin teardown completed");
    }

    Logger logger;
    DataLock lock;
    ViceHookBackend backend;
    NativePhone phone;
    Company company;
    bool prepared{};
};

// Only the registered script callback and its unload handler own this pointer.
Runtime* runtime{};
std::mutex keys_mutex;
std::array<KeyPress, 32> pending_keys{};
std::size_t active_keys{};
bool keyboard_active{};
#ifdef SHELLCO_VISE
const vise_host_api_v1* registered_host{};
#endif

void on_key(DWORD key, WORD, BYTE, BOOL, BOOL alt, BOOL was_down, BOOL is_up) noexcept {
    if (alt || was_down || is_up) return;
    try {
        std::scoped_lock lock(keys_mutex);
        if (keyboard_active && active_keys < pending_keys.size()) {
            pending_keys[active_keys++] = {key, GetKeyState(VK_SHIFT) < 0};
        }
    } catch (...) {}
}

void on_unload() noexcept {
    try {
        if (!runtime) return;
        keyboardHandlerUnregister(&on_key);
        {
            std::scoped_lock lock(keys_mutex);
            keyboard_active = false;
            active_keys = 0;
        }
#ifndef SHELLCO_VISE
        // Standalone ViceHook runs reload handlers on the script thread.
        runtime->backend.enter_reload_handler();
        if (!runtime->prepared && runtime->company.shutdown()) runtime->prepare_on_fiber();
#endif
        runtime->stop_off_fiber();
        delete runtime;
        runtime = nullptr;
    } catch (...) {
        OutputDebugStringA(SHELLCO_MOD_ID ": unload callback failed\n");
    }
}

void script_main() noexcept {
    using namespace std::chrono;
    try {
        const auto deadline = steady_clock::now() + build_poll_limit;
        while (!ViceHookBackend::supported_build() && steady_clock::now() < deadline) scriptWait(500);
        const auto directory = resolve_mod_directory();
        Logger startup(directory / "data" / (std::string(config::id) + ".log"));
        startup.write("INFO", "Game timestamp " + std::to_string(getGameVersion()) +
            ", hook version " + std::to_string(getHookVersion()));
        if (!ViceHookBackend::supported_build()) {
            startup.write("ERROR", "Unsupported game timestamp or ViceHook ABI; startup stopped");
            return;
        }
        try { runtime = new Runtime(directory); }
        catch (const std::exception& e) { startup.write("ERROR", e.what()); return; }
        unloadHandlerRegister(module_handle, &on_unload);
        keyboardHandlerRegister(&on_key);
        {
            std::scoped_lock lock(keys_mutex);
            keyboard_active = true;
        }
        auto last_tick = steady_clock::time_point{};
        for (;;) {
            if (runtime->company.quiesced()) {
                if (!runtime->prepared) runtime->prepare_on_fiber();
                scriptWait(750);
                continue;
            }
            std::array<KeyPress, 32> batch{};
            std::size_t count{};
            {
                std::scoped_lock lock(keys_mutex);
                count = active_keys;
                std::copy_n(pending_keys.begin(), count, batch.begin());
                active_keys = 0;
            }
            runtime->phone.frame(runtime->company, std::span(batch).first(count));
            const auto settings = runtime->company.snapshot()->state.settings;
            runtime->backend.scan_interiors(settings.entrance_blips && settings.route_blips);
            const auto time = steady_clock::now();
            if (runtime->company.commands().pending() || time - last_tick >= milliseconds(750)) {
                last_tick = time;
                runtime->company.tick(duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
                runtime->backend.prune_looks(runtime->company.snapshot()->state);
            }
            scriptWait(0);
        }
    } catch (const std::exception& e) {
        if (runtime) runtime->logger.write("ERROR", e.what());
        else OutputDebugStringA(e.what());
    } catch (...) {
        if (runtime) runtime->logger.write("ERROR", "Unknown script callback failure");
    }
    if (runtime && runtime->company.shutdown()) runtime->prepare_on_fiber();
    on_unload();
}

}
}

extern "C" BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) noexcept {
    using namespace shellco::host;
    if (reason == DLL_PROCESS_ATTACH) {
        module_handle = module;
#ifndef SHELLCO_VISE
        scriptRegister(module, &script_main);
    } else if (reason == DLL_PROCESS_DETACH) {
        scriptUnregister(module);
#endif
    }
    return TRUE;
}

#ifdef SHELLCO_VISE
VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    using namespace shellco;
    using namespace shellco::host;
    if (!vise_host_compatible(host)) return VISE_ERR_ABI_MISMATCH;
    if (!info || !module_handle) return VISE_ERR_INVALID_ARG;
    if (registered_host) return VISE_ERR_ALREADY_REGISTERED;
    try {
        scriptRegister(module_handle, &script_main);
        registered_host = host;
        *info = {sizeof(*info), VISE_ABI_MAJOR, VISE_ABI_MINOR,
                 {config::id, sizeof(config::id) - 1}, {config::version, sizeof(config::version) - 1},
                 {config::name, sizeof(config::name) - 1}};
        return VISE_OK;
    } catch (...) {
        return VISE_ERR_INTERNAL;
    }
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    using namespace shellco::host;
    if (!registered_host || registered_host != host) return;
    // VISE invokes the compatibility unload hook before calling this shutdown export.
    // Cleanup that needs the game VM belongs to the registered unload handler.
    try { scriptUnregister(module_handle); } catch (...) {}
    registered_host = nullptr;
}
#endif
