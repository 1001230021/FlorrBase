#pragma once
#include "Engine/console.h"

struct SCompletionSnapshot
{
    std::vector<std::string> players;
    std::vector<std::string> world_ids;
    std::vector<std::string> world_ids_and_maps;
    std::vector<std::string> entity_ref_stubs; // "12:"
    std::vector<std::string> entity_refs;      // "12:345"
};

SCompletionSnapshot CaptureConsoleTargets();
std::vector<std::string> ConsoleMatches(CConsole& console, const std::string& line, size_t cursor,
                                        const SCompletionSnapshot& snapshot);
