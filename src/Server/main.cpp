#include "Game/entities/pack_catalog.h"
#include "Game/entities/pack_tools.h"
#include "Game/entities/mob_content.h"
#include "../Engine/logger.h"
#include "../Shared/game_config.h"
#include "../Shared/version.h"
#include "Persistence/account_migration.h"
#include "Game/modes/mode_catalog.h"
#include "DevTools/content_manifest.h"
#include "Game/entities/petals/petal_content.h"
#include <charconv>
#include "server.h"
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

std::string GetLastServerCrashContext();

namespace
{
bool LooksLikeServerRoot(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::exists(path / game_config::lobby_map_path, ec);
}

std::optional<std::filesystem::path> FindServerRootFrom(std::filesystem::path path)
{
    std::error_code ec;
    path = std::filesystem::absolute(path, ec);
    if (ec) return std::nullopt;
    if (std::filesystem::is_regular_file(path, ec)) path = path.parent_path();

    for (;;)
    {
        if (LooksLikeServerRoot(path)) return path;
        std::filesystem::path parent = path.parent_path();
        if (parent.empty() || parent == path) break;
        path = parent;
    }
    return std::nullopt;
}

#ifdef _WIN32
std::optional<std::filesystem::path> ServerExecutablePath()
{
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;)
    {
        DWORD written = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (written == 0) return std::nullopt;
        if (written < buffer.size() - 1)
        {
            buffer.resize(written);
            return std::filesystem::path(buffer);
        }
        buffer.resize(buffer.size() * 2);
    }
}
#endif

void NormalizeServerWorkingDirectory()
{
    if (LooksLikeServerRoot(std::filesystem::current_path())) return;

    if (auto root = FindServerRootFrom(std::filesystem::current_path()))
    {
        std::filesystem::current_path(*root);
        return;
    }

#ifdef _WIN32
    if (auto exe_path = ServerExecutablePath())
    {
        if (auto root = FindServerRootFrom(*exe_path))
        {
            std::filesystem::current_path(*root);
            return;
        }
    }
#endif
}

std::string CrashTimestamp()
{
    auto now = std::chrono::system_clock::now();
    auto time = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    std::tm local_time{};
#ifdef _WIN32
    localtime_s(&local_time, &time);
#else
    localtime_r(&time, &local_time);
#endif

    std::ostringstream oss;
    oss << std::put_time(&local_time, "%Y-%m-%d %H:%M:%S") << '.' << std::setw(3) << std::setfill('0') << ms.count();
    return oss.str();
}

void AppendCrashRecord(const std::string& message)
{
    std::string line = "[crash][FATAL] " + CrashTimestamp() + ": " + message;
    std::cerr << line << std::endl;

    std::ofstream file(game_config::server_log_path, std::ios::app | std::ios::binary);
    if (file) file << line << std::endl;
}

void LogTerminate()
{
    try
    {
        auto exception = std::current_exception();
        if (exception) std::rethrow_exception(exception);
        AppendCrashRecord("Server terminated without an active exception; last_context={" +
                          GetLastServerCrashContext() + "}");
        LOG_FATAL("server", "Server terminated without an active exception");
    } catch (const std::exception& e)
    {
        std::string message =
            std::string("Server terminated: ") + e.what() + "; last_context={" + GetLastServerCrashContext() + "}";
        AppendCrashRecord(message);
        LOG_FATAL("server", message);
    } catch (...)
    {
        std::string message =
            "Server terminated with an unknown exception; last_context={" + GetLastServerCrashContext() + "}";
        AppendCrashRecord(message);
        LOG_FATAL("server", message);
    }
    std::abort();
}

#ifdef _WIN32
std::string SehCodeName(DWORD code)
{
    switch (code)
    {
    case EXCEPTION_ACCESS_VIOLATION:
        return "EXCEPTION_ACCESS_VIOLATION";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case EXCEPTION_DATATYPE_MISALIGNMENT:
        return "EXCEPTION_DATATYPE_MISALIGNMENT";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:
        return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
    case EXCEPTION_ILLEGAL_INSTRUCTION:
        return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
        return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case EXCEPTION_STACK_OVERFLOW:
        return "EXCEPTION_STACK_OVERFLOW";
    default:
        return "UNKNOWN_SEH_EXCEPTION";
    }
}

LONG WINAPI LogUnhandledSehException(EXCEPTION_POINTERS* pointers)
{
    DWORD code = 0;
    void* address = nullptr;
    if (pointers && pointers->ExceptionRecord)
    {
        code = pointers->ExceptionRecord->ExceptionCode;
        address = pointers->ExceptionRecord->ExceptionAddress;
    }

    std::ostringstream oss;
    oss << "Unhandled SEH exception " << SehCodeName(code) << " code=0x" << std::hex << std::uppercase << code
        << " address=0x" << reinterpret_cast<std::uintptr_t>(address) << std::dec << "; last_context={"
        << GetLastServerCrashContext() << "}";
    AppendCrashRecord(oss.str());
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif
}

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i)
    {
        if (argv[i] && std::string_view(argv[i]) == "--version")
        {
            std::cout << florrbt::version_label << '\n';
            return 0;
        }
    }

    if (argc >= 2 && std::string_view(argv[1]) == "--packs")
    {
        const bool custom = argc >= 3 && std::string_view(argv[2]) == "--root";
        if (custom && argc < 5) { std::cerr << "Usage: --packs --root <directory> <action>\n"; return 2; }
        if (!custom) NormalizeServerWorkingDirectory();
        const auto result = pack_tools::Run(custom ? argv[3] : "data/packs",
                                            {argv + (custom ? 4 : 2), argv + argc}, false);
        (result.ok ? std::cout : std::cerr) << result.text << '\n';
        return result.ok ? 0 : 1;
    }

    const bool trace_packs = argc >= 2 && std::string_view(argv[1]) == "--trace-packs";
    if (trace_packs || (argc >= 2 && std::string_view(argv[1]) == "--check-packs"))
    {
        if (argc > 3) { std::cerr << "Usage: FlorrBt_Server --check-packs|--trace-packs [directory]\n"; return 2; }
        if (argc == 2) NormalizeServerWorkingDirectory();
        const std::filesystem::path root(argc == 3 ? argv[2] : "data/packs");
        CModeCatalog catalog;
        petal_content::Definitions petals;
        mob_content::Definitions mobs;
        mob_content::Tables drops;
        std::string error;
        if (!catalog.Load(root, std::chrono::milliseconds(CModeCatalog::StepMs()), error, true) ||
            !petal_content::Compile(&root, petals, error) || !mob_content::Compile(&root, mobs, error) ||
            !mob_content::CompileDrops(&root, drops, error))
        { std::cerr << error << '\n'; return 1; }
        if (trace_packs)
        {
            for (const auto& petal : petals)
                if (!petal.from_file) std::cout << "petals/" << GetPetalTypeName(petal.id) << " <- static\n";
            for (const auto& mob : mobs)
                if (!mob.from_file) std::cout << "mobs/" << GetMobTypeName(mob.type) << " <- static\n";
            try { pack_catalog::Trace(root, std::cout); }
            catch (const std::exception& ex) { std::cerr << ex.what() << '\n'; return 1; }
        }
        std::cout << "Validated " << petals.size() << " petals, " << mobs.size() << " mobs, "
                  << drops.size() << " drop tables, " << catalog.Entries().size() << " modes\n";
        return 0;
    }

    if (argc >= 2 && std::string_view(argv[1]) == "--check-mobs")
    {
        if (argc > 3) { std::cerr << "Usage: FlorrBt_Server --check-mobs [content-directory]\n"; return 2; }
        if (argc == 2) NormalizeServerWorkingDirectory();
        const std::filesystem::path directory(argc == 3 ? argv[2] : "data/content");
        const bool unified = argc == 2 && pack_catalog::Installed();
        const std::filesystem::path mobs = unified ? "data/packs" : directory / "mobs.json";
        const std::filesystem::path drops = unified ? "data/packs" : directory / "mob_drops.json";
        mob_content::Definitions definitions;
        mob_content::Tables tables;
        std::string error;
        if (!mob_content::Compile(&mobs, definitions, error) || !mob_content::CompileDrops(&drops, tables, error))
        { std::cerr << error << '\n'; return 1; }
        for (const auto& entry : definitions)
            std::cout << GetMobTypeName(entry.type) << (entry.from_file ? " json" : " static") << '\n';
        for (const auto& table : tables)
            std::cout << GetMobTypeName(table.type) << " drops " << table.entries.size() << '\n';
        return 0;
    }

    if (argc >= 2 && std::string_view(argv[1]) == "--check-petals")
    {
        if (argc > 3) { std::cerr << "Usage: FlorrBt_Server --check-petals [file]\n"; return 2; }
        if (argc == 2) NormalizeServerWorkingDirectory();
        const std::filesystem::path path(argc == 3 ? argv[2] : pack_catalog::Installed() ? "data/packs" : petal_content::default_path);
        petal_content::Definitions definitions;
        std::string error;
        if (!petal_content::Compile(&path, definitions, error))
        {
            std::cerr << error << '\n';
            return 1;
        }
        for (const auto& entry : definitions)
            std::cout << GetPetalTypeName(entry.id) << (entry.from_file ? " json" : " static") << '\n';
        return 0;
    }

    if (argc >= 2 && std::string_view(argv[1]) == "--content-manifest")
    {
        NormalizeServerWorkingDirectory();
        return argc == 2 ? PrintContentManifest() : 2;
    }

    if (argc >= 2 && std::string_view(argv[1]) == "--check-modes")
    {
        int step = CModeCatalog::StepMs();
        if (argc == 4)
        {
            const std::string_view value(argv[3]);
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, step);
            if (parsed.ec != std::errc{} || parsed.ptr != end) step = 0;
        }
        if (argc > 4 || step <= 0 || step > 86400000)
        {
            std::cerr << "Usage: FlorrBt_Server --check-modes [directory [step_ms]]\n";
            return 2;
        }
        if (argc == 2) NormalizeServerWorkingDirectory();
        const bool unified = argc < 3 && pack_catalog::Installed();
        const std::filesystem::path directory = argc >= 3 ? argv[2] : unified ? "data/packs" : "data/modes";
        CModeCatalog catalog;
        std::string error;
        if (!catalog.Load(directory, std::chrono::milliseconds(step), error, unified))
        {
            std::cerr << error << '\n';
            return 1;
        }
        for (const auto& [id, definition] : catalog.Entries())
            std::cout << id << " r" << definition->Pack().revision << '\n';
        std::cout << catalog.Entries().size() << " valid mode packs\n";
        return 0;
    }

    NormalizeServerWorkingDirectory();
    // 账号迁移模式只执行迁移，不启动游戏服务。
    if (const std::optional<int> migration_exit = RunAccountMigrationFromArgs(argc, argv))
        return *migration_exit;
    std::set_terminate(LogTerminate);
#ifdef _WIN32
    SetUnhandledExceptionFilter(LogUnhandledSehException);
#endif
    try
    {
        CServer server;
        for (int i = 1; i < argc; ++i)
        {
            const std::string argument = argv[i] ? argv[i] : "";
            if (argument == "--restore" && i + 1 < argc)
            {
                server.SetRestoreSnapshotPath(argv[++i]);
                continue;
            }
            if (argument == "--ready-file" && i + 1 < argc)
            {
                server.SetReadyFilePath(argv[++i]);
                continue;
            }
            LOG_WARN("server", "Ignoring unknown startup argument: " + argument);
        }
        if (server.Init()) server.Run();
        server.ShutDown();
        return server.GetExitCode();
    } catch (const std::exception& e)
    {
        LOG_FATAL("server", std::string("Unhandled server exception: ") + e.what());
    } catch (...)
    {
        LOG_FATAL("server", "Unhandled unknown server exception");
    }
    return 1;
}
