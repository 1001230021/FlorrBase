#pragma once
#include "extension.h"
#include <memory>

class IPlayerDirectory
{
  public:
    virtual ~IPlayerDirectory() = default;
    virtual const std::vector<std::unique_ptr<CPlayer>>& GetPlayers() const = 0;
    virtual CPlayer* FindPlayerById(std::uint32_t id) const = 0;
};
