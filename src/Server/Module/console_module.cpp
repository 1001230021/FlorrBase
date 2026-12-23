#include "console_module.h"
#include "Engine/logger.h"
#include "console_completion.h"
#include "console_line.h"
#include <algorithm>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

struct IConsoleModule::Terminal
{
    CConsoleLine line;
    bool interactive = false, eof = false, overflow = false;
    std::string pending, escape;
#ifdef _WIN32
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE), output = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD oldMode{};
    UINT oldCodePage{};
    wchar_t high{};
#else
    termios original{};
#endif

    Terminal()
    {
#ifdef _WIN32
        DWORD mode{};
        if (GetConsoleMode(input, &mode) && GetConsoleMode(output, &oldMode))
        {
            oldCodePage = GetConsoleOutputCP();
            interactive = SetConsoleMode(output, oldMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
            if (interactive) SetConsoleOutputCP(CP_UTF8);
        }
#else
        if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO) && tcgetattr(STDIN_FILENO, &original) == 0)
        {
            auto mode = original;
            mode.c_lflag &= ~(ICANON | ECHO | ISIG);
            mode.c_iflag &= ~IXON;
            mode.c_cc[VMIN] = 0;
            mode.c_cc[VTIME] = 0;
            interactive = tcsetattr(STDIN_FILENO, TCSANOW, &mode) == 0;
        }
#endif
        if (interactive) Draw();
    }

    ~Terminal()
    {
        if (!interactive) return;
        CLogger::UpdatePrompt({});
#ifdef _WIN32
        SetConsoleMode(output, oldMode);
        SetConsoleOutputCP(oldCodePage);
#else
        tcsetattr(STDIN_FILENO, TCSANOW, &original);
#endif
    }

    void Read()
    {
        if (eof) return;
        char buffer[512];
#ifdef _WIN32
        if (!interactive)
        {
            DWORD count = 0;
            if (GetFileType(input) == FILE_TYPE_PIPE)
            {
                if (!PeekNamedPipe(input, nullptr, 0, nullptr, &count, nullptr))
                {
                    eof = true;
                    return;
                }
                if (!count) return;
            } else if (GetFileType(input) != FILE_TYPE_DISK) return;
            if (!ReadFile(input, buffer, sizeof(buffer), &count, nullptr) || !count) eof = true;
            else pending.append(buffer, count);
            return;
        }
        DWORD count = 0;
        INPUT_RECORD events[64];
        if (!GetNumberOfConsoleInputEvents(input, &count) || !count ||
            !ReadConsoleInputW(input, events, std::min(count, 64UL), &count))
            return;
        for (DWORD i = 0; i < count; ++i)
        {
            const auto& key = events[i].Event.KeyEvent;
            if (events[i].EventType != KEY_EVENT || !key.bKeyDown) continue;
            std::string bytes;
            switch (key.wVirtualKeyCode)
            {
            case VK_UP:
                bytes = "\033[A";
                break;
            case VK_DOWN:
                bytes = "\033[B";
                break;
            case VK_RIGHT:
                bytes = "\033[C";
                break;
            case VK_LEFT:
                bytes = "\033[D";
                break;
            case VK_HOME:
                bytes = "\033[H";
                break;
            case VK_END:
                bytes = "\033[F";
                break;
            case VK_DELETE:
                bytes = "\033[3~";
                break;
            case VK_TAB:
                bytes = key.dwControlKeyState & SHIFT_PRESSED ? "\033[Z" : "\t";
                break;
            default:
                const auto c = key.uChar.UnicodeChar;
                if (!c) continue;
                if (c >= 0xd800 && c <= 0xdbff)
                {
                    high = c;
                    continue;
                }
                const wchar_t chars[]{ high, c };
                const int n = WideCharToMultiByte(CP_UTF8, 0, high ? chars : chars + 1, high ? 2 : 1, buffer,
                                                  sizeof(buffer), nullptr, nullptr);
                high = 0;
                bytes.assign(buffer, n);
            }
            for (int j = 0; j < std::min<int>(key.wRepeatCount, 32); ++j)
                pending += bytes;
        }
#else
        pollfd item{ STDIN_FILENO, POLLIN, 0 };
        if (poll(&item, 1, 0) <= 0) return;
        const auto count = read(STDIN_FILENO, buffer, sizeof(buffer));
        if (count > 0) pending.append(buffer, static_cast<size_t>(count));
        else if (count == 0 || (errno != EINTR && errno != EAGAIN)) eof = true;
#endif
    }

    void Draw()
    {
        // Limit the display to one terminal row, reserving two cells per non-ASCII code point.
        int width = 80;
#ifdef _WIN32
        CONSOLE_SCREEN_BUFFER_INFO info{};
        if (GetConsoleScreenBufferInfo(output, &info)) width = info.srWindow.Right - info.srWindow.Left + 1;
#else
        winsize size{};
        if (!ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) && size.ws_col) width = size.ws_col;
#endif
        size_t start = line.cursor, end = line.cursor;
        int remaining = width - 7;
        while (start && remaining > 1)
        {
            start = line.Left(line.text, start);
            remaining -= static_cast<unsigned char>(line.text[start]) < 128 ? 1 : 2;
        }
        while (end < line.text.size() && remaining > 1)
        {
            remaining -= static_cast<unsigned char>(line.text[end]) < 128 ? 1 : 2;
            end = line.Right(line.text, end);
        }
        const std::string prompt = start ? "...> " : "fbt> ";
        CLogger::UpdatePrompt(prompt + line.text.substr(start, line.cursor - start) + "\033[s" +
                              line.text.substr(line.cursor, end - line.cursor) + "\033[u");
    }

    void Complete(CConsole& console, bool backwards)
    {
        line.Complete(
            [&] {
                // Command names come from the registry alone. Do not scan live worlds for them.
                if (line.text.find(' ') >= line.cursor) return ConsoleMatches(console, line.text, line.cursor, {});
                return ConsoleMatches(console, line.text, line.cursor, CaptureConsoleTargets());
            },
            backwards);
    }

    void Process(CConsole& console)
    {
        if (pending.empty()) Read();
        if (pending.empty() && eof && !interactive && !line.text.empty()) pending = "\n";
        if (pending.empty()) return;
        size_t processed = 0;
        int commands = 0;
        while (processed < pending.size() && commands < 16)
        {
            const unsigned char c = pending[processed++];
            if (c == '\r' || c == '\n')
            {
                escape.clear();
                if (interactive)
                {
                    Draw();
                    CLogger::UpdatePrompt({}, true);
                }
                if (overflow) LOG_WARN("console", "Rejected command longer than 4096 bytes");
                else if (!line.text.empty())
                {
                    const auto command = line.text;
                    if (interactive) line.Remember();
                    console.ExecuteLine(command);
                    ++commands;
                }
                line.Clear();
                overflow = false;
                continue;
            }
            if (overflow && interactive && (c == 21 || c == 3))
            {
                overflow = false;
                line.Clear();
            }
            if (overflow) continue;
            if (interactive && (c == 27 || !escape.empty()))
            {
                escape += static_cast<char>(c);
                if (escape == "\033" || escape == "\033[" || escape == "\033O") continue;
                if (escape.size() == 2)
                {
                    escape.clear();
                    --processed;
                    continue;
                }
                if (escape.size() < 16 && c >= 0x20 && c <= 0x3f) continue;
                if (escape == "\033[A") line.Previous();
                else if (escape == "\033[B") line.Next();
                else if (escape == "\033[Z") Complete(console, true);
                else
                {
                    if (escape == "\033[D") line.cursor = line.Left(line.text, line.cursor);
                    if (escape == "\033[C") line.cursor = line.Right(line.text, line.cursor);
                    if (escape == "\033[H" || escape == "\033OH" || escape == "\033[1~") line.cursor = 0;
                    if (escape == "\033[F" || escape == "\033OF" || escape == "\033[4~") line.cursor = line.text.size();
                    if (escape == "\033[3~")
                        line.text.erase(line.cursor, line.Right(line.text, line.cursor) - line.cursor);
                    line.Changed();
                }
                escape.clear();
                continue;
            }
            if (!interactive || (c >= 32 && c != 127))
            {
                if (line.text.size() >= 4096)
                {
                    overflow = true;
                    continue;
                }
                line.text.insert(line.cursor++, 1, static_cast<char>(c));
                line.Changed();
            } else if (c == '\t') Complete(console, false);
            else if (c == 18) line.Search();
            else if (c == 8 || c == 127) line.Backspace();
            else if (c == 23) line.DeleteWord();
            else if (c == 21 || c == 3) line.Clear();
            else if (c == 1 || c == 5)
            {
                line.cursor = c == 1 ? 0 : line.text.size();
                line.Changed();
            } else if (c == 11)
            {
                line.text.erase(line.cursor);
                line.Changed();
            }
        }
        pending.erase(0, processed);
        if (interactive) Draw();
    }
};

IConsoleModule::IConsoleModule(CConsole& console) : m_console(console) {}
IConsoleModule::~IConsoleModule() = default;
bool IConsoleModule::Init()
{
    m_console.InstallCommands();
    m_terminal = std::make_unique<Terminal>();
    return true;
}
void IConsoleModule::Tick(float)
{
    if (m_terminal) m_terminal->Process(m_console);
}
void IConsoleModule::ShutDown() { m_terminal.reset(); }
