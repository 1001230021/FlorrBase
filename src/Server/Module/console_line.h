#pragma once
#include <algorithm>
#include <string>
#include <vector>

// Cursor offsets are UTF-8 byte offsets, always on a code point boundary.
class CConsoleLine
{
    std::vector<std::string> history, matches;
    std::string draft, query;
    size_t position = 0, match = 0;
    bool searching = false;
    void Recall(size_t i)
    {
        position = i;
        text = i == history.size() ? draft : history[i];
        cursor = text.size();
        matches.clear();
    }

  public:
    std::string text;
    size_t cursor = 0;
    void Changed()
    {
        matches.clear();
        position = history.size();
        searching = false;
    }
    void Clear()
    {
        text.clear();
        cursor = 0;
        Changed();
    }
    void Previous()
    {
        if (position == history.size()) draft = text;
        if (position) Recall(position - 1);
        searching = false;
    }
    void Next()
    {
        if (position < history.size()) Recall(position + 1);
        searching = false;
    }
    void Search()
    {
        if (!searching)
        {
            draft = query = text;
            position = history.size();
            searching = true;
        }
        for (size_t i = position; i > 0; --i)
            if (history[i - 1].find(query) != std::string::npos)
            {
                Recall(i - 1);
                break;
            }
    }
    void Remember()
    {
        // Never keep configuration writes, credentials or authentication commands.
        auto lower = text;
        for (auto& c : lower)
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        const auto first = lower.find_first_not_of(" \t");
        if (first != std::string::npos && lower.compare(first, 3, "set") != 0 && lower.find("pass") == text.npos &&
            lower.find("token") == text.npos && lower.find("secret") == text.npos && lower.find("auth") == text.npos &&
            lower.find("login") == text.npos && lower.find("key") == text.npos &&
            (history.empty() || history.back() != text))
        {
            if (history.size() == 128) history.erase(history.begin());
            history.push_back(text);
        }
        Clear();
    }
    static size_t Left(const std::string& s, size_t i)
    {
        if (i) --i;
        while (i && (s[i] & 0xc0) == 0x80)
            --i;
        return i;
    }
    static size_t Right(const std::string& s, size_t i)
    {
        if (i < s.size()) ++i;
        while (i < s.size() && (s[i] & 0xc0) == 0x80)
            ++i;
        return i;
    }
    void Backspace()
    {
        const auto start = Left(text, cursor);
        text.erase(start, cursor - start);
        cursor = start;
        Changed();
    }
    void DeleteWord()
    {
        while (cursor && text[cursor - 1] == ' ')
            Backspace();
        while (cursor && text[cursor - 1] != ' ')
            Backspace();
    }
    template <typename Candidates> void Complete(Candidates candidates, bool backwards = false)
    {
        if (matches.empty())
        {
            matches = candidates();
            if (matches.empty()) return;
            match = backwards ? matches.size() - 1 : 0;
        } else match = (match + (backwards ? matches.size() - 1 : 1)) % matches.size();
        size_t start = cursor ? text.rfind(' ', cursor - 1) + 1 : 0;
        text.replace(start, text.find(' ', start) - start, matches[match]);
        cursor = start + matches[match].size();
        position = history.size();
        searching = false;
    }
};
