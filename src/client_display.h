#pragma once
#include <stdint.h>
#include <cstdio>
#include <ctime>
#include <string>

namespace ClientDisplay {
inline std::string connectedDate(uint32_t timestamp) {
    if (!timestamp) return "Date unknown";
    time_t value = timestamp;
    struct tm date{};
    if (!gmtime_r(&value, &date)) return "Date unknown";
    char text[32];
    std::snprintf(text, sizeof(text), "Connected %04d-%02d-%02d %02d:%02d UTC",
        date.tm_year + 1900, date.tm_mon + 1, date.tm_mday, date.tm_hour, date.tm_min);
    return text;
}
}
