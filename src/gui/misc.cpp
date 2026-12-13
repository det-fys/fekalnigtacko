#include "misc.hpp"

void gui::DrawFade(Context& ctx, float alpha)
{
    auto& size = ctx.GetViewportSize();
    uint32_t color = (static_cast<uint8_t>(alpha * 255.0f) << 24);
    ctx.DrawRect(glm::vec2(0.0f, 0.0f), size, color);
}
