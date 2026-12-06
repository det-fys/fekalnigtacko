#pragma once

#include <cstddef>
#include <cstdint>

inline uint64_t FNV1a(const void* data, size_t len)
{
    auto p = static_cast<const uint8_t*>(data);
    uint64_t hash = 14695981039346656037ULL;

    for (size_t i = 0; i < len; i++)
    {
        hash ^= p[i];
        hash *= 1099511628211ULL;
    }

    return hash;
}
