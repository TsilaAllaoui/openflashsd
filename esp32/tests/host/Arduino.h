#pragma once

#include <string>

// The host tests don't have an Arduino USB console. They can check the lines of text instead.
struct host_console
{
    std::string text;

    template <typename... Args> void print(Args...)
    {
    }
    template <typename... Args> void println(Args...)
    {
    }
    void println(const char *line)
    {
        text += line;
        text += '\n';
    }
    void println(char *line)
    {
        println(static_cast<const char *>(line));
    }
};

inline host_console Serial;
