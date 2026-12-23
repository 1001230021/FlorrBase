#pragma once
#include "../../Engine/console.h"
#include "../../Engine/logger.h"
#include "console_completion.h"
#include "module.h"
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// 控制台独占界面线程，避免 Windows 拖动/缩放或阻塞显示时冻结游戏模拟。
// 游戏线程只执行命令并发布补全快照。
class IServerGuiModule : public IModule
{
  public:
    explicit IServerGuiModule(CConsole& console) : m_console(console) {}

    bool Init() override;
    void Tick(float dt) override;
    void ShutDown() override;

  private:
    void StartGuiThread();
    void StopGuiThread();
    struct WindowSettings
    {
        unsigned width, height, character_size, frame_rate;
        float input_height;
        size_t max_lines;
    };
    void ThreadLoop(WindowSettings settings);
    void RefreshCompletionSnapshot();
    void PushLine(std::string sender, ELogPriority priority, std::string text);
    struct pending_log_line
    {
        ELogPriority priority;
        std::string formatted;
    };
    CConsole& m_console;
    // 跨线程共享状态。
    std::thread m_thread;
    std::atomic<bool> m_stop_requested{ false };
    std::atomic<bool> m_thread_exited{ false };
    size_t m_log_sink_id = 0; // 仅由游戏线程管理。

    std::mutex m_pending_lines_mutex;
    std::vector<pending_log_line> m_pending_lines;

    std::mutex m_pending_commands_mutex;
    std::vector<std::string> m_pending_commands;

    std::mutex m_snapshot_mutex;
    SCompletionSnapshot m_completion_snapshot;
    float m_snapshot_refresh_timer = 0.f;
};
