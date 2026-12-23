#include "server_gui_module.h"
#include "Shared/game_config.h"
#include "console_line.h"
#include <algorithm>

bool IServerGuiModule::Init()
{
#ifdef _WIN32
    if (game_config::gui_console_enabled) StartGuiThread();
#endif
    return true;
}

void IServerGuiModule::StartGuiThread()
{
    if (m_thread.joinable()) return;

    m_stop_requested = false;
    m_thread_exited = false;
    RefreshCompletionSnapshot();
    // 日志接收器只入队，排版由界面线程完成；先安装接收器再启动线程。
    if (m_log_sink_id == 0)
    {
        m_log_sink_id = CLogger::AddSink([this](const std::string& sender, ELogPriority priority,
                                                const std::string& msg) { PushLine(sender, priority, msg); });
    }
    const WindowSettings settings{ game_config::gui_console_window_width,   game_config::gui_console_window_height,
                                   game_config::gui_console_character_size, game_config::gui_console_framerate_limit,
                                   game_config::gui_console_input_height,   game_config::gui_console_max_lines };
    m_thread = std::thread([this, settings]() { ThreadLoop(settings); });
}

void IServerGuiModule::StopGuiThread()
{
    if (m_log_sink_id != 0)
    {
        CLogger::RemoveSink(m_log_sink_id);
        m_log_sink_id = 0;
    }
    if (m_thread.joinable())
    {
        m_stop_requested = true;
        m_thread.join();
    }
    m_thread_exited = false;
}

void IServerGuiModule::Tick(float dt)
{
#ifndef _WIN32
    (void)dt;
#else
    if (!game_config::gui_console_enabled)
    {
        StopGuiThread();
        return;
    }

    if (m_thread_exited)
    {
        StopGuiThread();
        game_config::gui_console_enabled = false;
        return;
    }

    if (!m_thread.joinable()) StartGuiThread();

    // 界面命令由游戏线程执行，与系统控制台一致。
    std::vector<std::string> commands;
    {
        std::lock_guard<std::mutex> lock(m_pending_commands_mutex);
        commands.swap(m_pending_commands);
    }
    for (const std::string& line : commands)
    {
        m_console.ExecuteLine(line);
    }

    m_snapshot_refresh_timer -= dt;
    if (m_snapshot_refresh_timer <= 0.f)
    {
        RefreshCompletionSnapshot();
        m_snapshot_refresh_timer = 1.f;
    }
#endif
}

void IServerGuiModule::RefreshCompletionSnapshot()
{
    auto snapshot = CaptureConsoleTargets();
    std::lock_guard<std::mutex> lock(m_snapshot_mutex);
    m_completion_snapshot = std::move(snapshot);
}

void IServerGuiModule::ShutDown() { StopGuiThread(); }

void IServerGuiModule::PushLine(std::string sender, ELogPriority priority, std::string text)
{
    std::string formatted = CLogger::FormatLine(sender, priority, text);
    std::lock_guard<std::mutex> lock(m_pending_lines_mutex);
    if (m_pending_lines.size() >= 4096) m_pending_lines.erase(m_pending_lines.begin());
    m_pending_lines.push_back({ priority, std::move(formatted) });
}

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <richedit.h>
#include <windows.h>
namespace
{
std::wstring Wide(std::string_view s)
{
    const auto n = static_cast<int>(s.size());
    std::wstring out(MultiByteToWideChar(CP_UTF8, 0, s.data(), n, nullptr, 0), L'\0');
    if (!out.empty()) MultiByteToWideChar(CP_UTF8, 0, s.data(), n, out.data(), static_cast<int>(out.size()));
    return out;
}
std::string Utf8(std::wstring_view s)
{
    const auto n = static_cast<int>(s.size());
    std::string out(WideCharToMultiByte(CP_UTF8, 0, s.data(), n, nullptr, 0, nullptr, nullptr), '\0');
    if (!out.empty())
        WideCharToMultiByte(CP_UTF8, 0, s.data(), n, out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}
struct ConsoleWindow
{
    HWND output{}, input{};
    int inputHeight;
    static LRESULT CALLBACK Procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
    {
        auto* self = reinterpret_cast<ConsoleWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self && msg == WM_SIZE && w != SIZE_MINIMIZED)
        {
            const int top = std::max(0, HIWORD(l) - self->inputHeight);
            MoveWindow(self->output, 0, 0, LOWORD(l), top, TRUE);
            MoveWindow(self->input, 0, top, LOWORD(l), self->inputHeight, TRUE);
            return 0;
        }
        if (self && msg == WM_SETFOCUS) SetFocus(self->input);
        return DefWindowProcW(hwnd, msg, w, l);
    }
    void Append(ELogPriority level, const std::string& text, int limit)
    {
        CHARRANGE selection{};
        SendMessageW(output, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
        POINT scroll{};
        SendMessageW(output, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
        SCROLLINFO info{ sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS };
        GetScrollInfo(output, SB_VERT, &info);
        const bool follow = info.nPos + static_cast<int>(info.nPage) >= info.nMax && selection.cpMin == selection.cpMax;
        SendMessageW(output, EM_SETSEL, -1, -1);
        CHARFORMATW style{};
        style.cbSize = sizeof(style);
        style.dwMask = CFM_COLOR;
        switch (level)
        {
        case ELogPriority::Debug:
            style.crTextColor = RGB(70, 105, 155);
            break;
        case ELogPriority::Info:
            style.crTextColor = RGB(74, 84, 98);
            break;
        case ELogPriority::Warning:
            style.crTextColor = RGB(170, 112, 20);
            break;
        case ELogPriority::Error:
            style.crTextColor = RGB(190, 72, 38);
            break;
        case ELogPriority::Fatal:
            style.crTextColor = RGB(220, 0, 0);
            break;
        }
        SendMessageW(output, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&style));
        const auto line = Wide(text) + L"\r\n";
        SendMessageW(output, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(line.c_str()));
        const int extra = static_cast<int>(SendMessageW(output, EM_GETLINECOUNT, 0, 0)) - limit - 1;
        if (extra > 0)
        {
            const auto count = static_cast<LONG>(SendMessageW(output, EM_LINEINDEX, extra, 0));
            SendMessageW(output, EM_SETSEL, 0, count);
            SendMessageW(output, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
            selection.cpMin = std::max(0L, selection.cpMin - count);
            selection.cpMax = std::max(0L, selection.cpMax - count);
        }
        if (follow)
        {
            SendMessageW(output, EM_SETSEL, -1, -1);
            SendMessageW(output, EM_SCROLLCARET, 0, 0);
        } else
        {
            SendMessageW(output, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&selection));
            SendMessageW(output, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
        }
    }
};
} // namespace
#endif

void IServerGuiModule::ThreadLoop([[maybe_unused]] WindowSettings settings)
{
#ifdef _WIN32
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = ConsoleWindow::Procedure;
    cls.lpszClassName = L"FlorrBtConsole";
    cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    const auto rich = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto atom = RegisterClassW(&cls);
    HWND window = rich && atom ? CreateWindowExW(0, cls.lpszClassName, L"FlorrBt Server GUI Console",
                                                 WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                                                 settings.width, settings.height, nullptr, nullptr, instance, nullptr)
                               : nullptr;
    ConsoleWindow ui{};
    HFONT font{};
    if (window)
    {
        ui.inputHeight = std::clamp(static_cast<int>(settings.input_height), 24, 200);
        ui.output = CreateWindowExW(0, L"RICHEDIT50W", L"",
                                    WS_VISIBLE | WS_CHILD | WS_VSCROLL | ES_READONLY | ES_MULTILINE | ES_AUTOVSCROLL, 0,
                                    0, 0, 0, window, nullptr, instance, nullptr);
        ui.input = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_VISIBLE | WS_CHILD | ES_AUTOHSCROLL, 0, 0, 0, 0,
                                   window, nullptr, instance, nullptr);
    }
    if (!ui.output || !ui.input) LOG_ERROR("graphical", "Could not create native console window");
    else
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&ui));
        font = CreateFontW(-static_cast<int>(settings.character_size), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
        for (auto h : { ui.output, ui.input })
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(ui.input, EM_SETLIMITTEXT, 4096, 0);
        SendMessageW(ui.output, EM_EXLIMITTEXT, 0, 0x7fffffff);
        ShowWindow(window, SW_SHOW);
        SetFocus(ui.input);
        CConsoleLine line;
        PushLine("graphical", ELogPriority::Info, "Tab / Shift+Tab: complete    Up / Down: history    Ctrl+R: search");
        while (!m_stop_requested && IsWindow(window))
        {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (msg.hwnd == ui.input && msg.message == WM_KEYDOWN)
                {
                    const auto key = msg.wParam;
                    const bool search = key == 'R' && GetKeyState(VK_CONTROL) < 0;
                    if (key == VK_RETURN || key == VK_TAB || key == VK_UP || key == VK_DOWN || key == VK_ESCAPE ||
                        search)
                    {
                        wchar_t buffer[4097]{};
                        GetWindowTextW(ui.input, buffer, 4097);
                        DWORD end = 0;
                        SendMessageW(ui.input, EM_GETSEL, 0, reinterpret_cast<LPARAM>(&end));
                        auto value = Utf8(buffer);
                        const auto cursor = Utf8(std::wstring_view(buffer).substr(0, end)).size();
                        if (value != line.text || line.cursor != cursor)
                        {
                            line.text = std::move(value);
                            line.cursor = cursor;
                            line.Changed();
                        }
                        if (key == VK_RETURN && !line.text.empty())
                        {
                            std::lock_guard lock(m_pending_commands_mutex);
                            m_pending_commands.push_back(line.text);
                            line.Remember();
                        } else if (key == VK_ESCAPE) line.Clear();
                        else if (search) line.Search();
                        else if (key == VK_UP) line.Previous();
                        else if (key == VK_DOWN) line.Next();
                        else if (key == VK_TAB)
                            line.Complete(
                                [&] {
                                    SCompletionSnapshot snapshot;
                                    {
                                        std::lock_guard lock(m_snapshot_mutex);
                                        snapshot = m_completion_snapshot;
                                    }
                                    return ConsoleMatches(m_console, line.text, line.cursor, snapshot);
                                },
                                GetKeyState(VK_SHIFT) < 0);
                        SetWindowTextW(ui.input, Wide(line.text).c_str());
                        const auto caret = Wide(line.text.substr(0, line.cursor)).size();
                        SendMessageW(ui.input, EM_SETSEL, caret, caret);
                        continue;
                    }
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!IsWindow(window)) break;
            std::vector<pending_log_line> pending;
            {
                std::lock_guard lock(m_pending_lines_mutex);
                pending.swap(m_pending_lines);
            }
            for (const auto& item : pending)
                ui.Append(item.priority, item.formatted, static_cast<int>(settings.max_lines));
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 1000 / std::clamp(settings.frame_rate, 10u, 120u),
                                      QS_ALLINPUT);
        }
    }
    if (IsWindow(window)) DestroyWindow(window);
    if (font) DeleteObject(font);
    if (atom) UnregisterClassW(cls.lpszClassName, instance);
    if (rich) FreeLibrary(rich);
#endif
    m_thread_exited = true;
}
