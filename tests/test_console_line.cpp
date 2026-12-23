#include "Server/Module/console_line.h"
#include "test_framework.h"

TEST(ConsoleHistoryPreservesDraftAndFiltersConfiguration)
{
    CConsoleLine line;
    for (auto cmd : { "get tick", "list", "get port", "set email_password value", "login user value" })
    {
        line.text = cmd;
        line.Remember();
    }
    line.text = "get";
    line.Changed();
    line.Previous();
    CHECK(line.text == "get port");
    line.Next();
    CHECK(line.text == "get");
    line.Search();
    CHECK(line.text == "get port");
    line.Search();
    CHECK(line.text == "get tick");
}

TEST(ConsoleCompletionPreservesSuffixAndUtf8Editing)
{
    CConsoleLine line;
    line.text = "go 花 arg";
    line.cursor = std::string("go 花").size();
    auto candidates = [] { return std::vector<std::string>{ "花园", "花朵" }; };
    line.Complete(candidates);
    CHECK(line.text == "go 花园 arg");
    line.Complete(candidates, true);
    CHECK(line.text == "go 花朵 arg");
    line.Backspace();
    CHECK(line.text == "go 花 arg");
    line.DeleteWord();
    CHECK(line.text == "go  arg" && line.cursor == 3);
}
