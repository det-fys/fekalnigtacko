#pragma once

#include <cstdint>
#include <tuple>
#include <glm/glm.hpp>
#include "net/defs.hpp"

namespace game
{

inline net::ObjNum EncodeChunkObjNum(glm::ivec2 chunk_coord, uint16_t obj_idx)
{
    uint8_t cx = static_cast<uint8_t>(chunk_coord.x + 128);
    uint8_t cy = static_cast<uint8_t>(chunk_coord.y + 128);

    return (static_cast<net::ObjNum>(cx) << 24) | (static_cast<net::ObjNum>(cy) << 16) | obj_idx;
}

inline std::tuple<glm::ivec2, uint16_t> DecodeChunkObjNum(net::ObjNum objnum)
{
    uint8_t cx = static_cast<uint8_t>((objnum >> 24) & 0xFF);
    uint8_t cy = static_cast<uint8_t>((objnum >> 16) & 0xFF);
    uint16_t obj_idx = static_cast<uint16_t>(objnum & 0xFFFF);
    glm::ivec2 chunk_coord(static_cast<int>(cx) - 128, static_cast<int>(cy) - 128);
    return {chunk_coord, obj_idx};
}

} // namespace game
