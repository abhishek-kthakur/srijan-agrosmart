#pragma once
// Fake Arduino.h for host (PC) tests. Provides just enough of the Arduino API
// for firmware logic modules to compile unchanged. Tests control time through
// g_millis (defined by each test) and feed UART bytes through FakeSerial::feed.
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <string>

#define SERIAL_8N1 0

extern uint32_t g_millis;
inline uint32_t millis()
{
    return g_millis;
}

struct FakeSerial {
    std::string rx;  // bytes waiting to be read
    size_t pos   = 0;
    bool verbose = false;

    void feed(const char *s) { rx += s; }
    void clear()
    {
        rx.clear();
        pos = 0;
    }

    void setRxBufferSize(int) {}
    void begin(...) {}
    int available() { return (int)(rx.size() - pos); }
    int read() { return pos < rx.size() ? (unsigned char)rx[pos++] : -1; }

    void printf(const char *fmt, ...)
    {
        if (!verbose) return;
        va_list ap;
        va_start(ap, fmt);
        vprintf(fmt, ap);
        va_end(ap);
    }
    void println(const char *s)
    {
        if (verbose) ::printf("%s\n", s);
    }
};

extern FakeSerial Serial;
extern FakeSerial Serial1;
