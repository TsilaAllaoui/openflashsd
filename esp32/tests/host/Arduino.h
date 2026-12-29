#pragma once

// The host protocol tests don't have an Arduino USB console.
struct host_console
{
    template <typename... Args> void print(Args...)
    {
    }
    template <typename... Args> void println(Args...)
    {
    }
};

inline host_console Serial;
