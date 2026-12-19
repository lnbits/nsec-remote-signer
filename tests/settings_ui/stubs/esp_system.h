#pragma once
#include <cstddef>
#include <cstdint>

// Make hardware RNG calls observable in the storage tests.
inline unsigned randomCalls = 0;
inline void esp_fill_random(void* data, size_t len) {
    ++randomCalls;
    for (size_t i = 0; i < len; ++i)
        static_cast<uint8_t*>(data)[i] = uint8_t(i + randomCalls);
}
