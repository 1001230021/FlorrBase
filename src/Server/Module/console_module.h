#pragma once
#include "../../Engine/console.h"
#include "module.h"
#include <memory>

class IConsoleModule : public IModule
{
  public:
    explicit IConsoleModule(CConsole& console);
    ~IConsoleModule() override;
    bool Init() override;
    void Tick(float dt) override;
    void ShutDown() override;
    CConsole& GetConsole() { return m_console; }

  private:
    struct Terminal;
    CConsole& m_console;
    std::unique_ptr<Terminal> m_terminal;
};
