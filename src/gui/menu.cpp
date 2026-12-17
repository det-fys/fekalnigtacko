#include "menu.hpp"

#include <cstring>

namespace
{
using namespace gui;

float DrawClippedText(Context& ctx, std::string_view text, const glm::vec2& pos, float max_width, uint32_t color,
                      bool slide, float slide_time, bool align_right = false)
{
    const auto text_size = ctx.MeasureText(text);
    const auto text_y = pos.y - text_size.y * 0.5f;

    // text fits, draw normally
    if (text_size.x <= max_width)
    {
        ctx.DrawText(text, glm::vec2(align_right ? (pos.x + max_width - text_size.x) : pos.x, text_y), color);
        return text_size.x;
    }

    // text doesnt fit, but slide is disabled, draw with "..."
    if (!slide)
    {
        constexpr std::string_view ellipsis = "…";
        auto ellipsis_size = ctx.MeasureText(ellipsis);
        ctx.DrawText(ellipsis, glm::vec2(pos.x + max_width - ellipsis_size.x, text_y), color);

        // clip text
        ctx.PushClipRect(pos - glm::vec2(0.0f, text_size.y), pos + glm::vec2(max_width - ellipsis_size.x, text_size.y));
        ctx.DrawText(text, glm::vec2(pos.x, text_y), color);
        ctx.PopClipRect();
        return max_width;
    }

    constexpr float slide_speed = 50.0f; // pixels per second
    constexpr float slide_space = 50.0f; // pixels of space between repeated text
    constexpr float slide_delay = 0.5f;  // seconds to wait before sliding

    float slide_offset = glm::mod(glm::max(slide_time - slide_delay, 0.0f) * slide_speed, text_size.x + slide_space);

    ctx.PushClipRect(pos - glm::vec2(0.0f, text_size.y), pos + glm::vec2(max_width, text_size.y));
    ctx.DrawText(text, glm::vec2(pos.x - slide_offset, text_y), color);
    if (slide_offset > (text_size.x - max_width))
    {
        ctx.DrawText(text, glm::vec2(pos.x - slide_offset + text_size.x + slide_space, text_y), color);
    }
    ctx.PopClipRect();

    return max_width;
}

} // namespace

// Menu

static constexpr float menu_title_height = 50.0f;

void gui::Menu::Clear()
{
    items_.clear();
    focus_ = 0;
    UpdateScroll();
}

void gui::Menu::Draw(Context& ctx, const glm::vec2& pos) const
{
    // background
    auto size = MeasureSize();
    ctx.DrawRect(pos, pos + size, 0x88000000);

    // draw title
    glm::vec2 title_size(size.x, menu_title_height);
    ctx.DrawRect(pos, pos + title_size, 0x55000000);
    ctx.DrawTextAligned(title_, pos + title_size * 0.5f, glm::vec2(-0.5f));

    auto res_itemsize = itemsize_;

    // draw scrollbar
    if (items_.size() > max_items_)
    {
        glm::vec2 scrollbar_size(5.0f, size.y - title_size.y);
        glm::vec2 scrollbar_pos(pos.x + size.x - scrollbar_size.x, pos.y + title_size.y);

        // scrollbar background
        ctx.DrawRect(scrollbar_pos, scrollbar_pos + scrollbar_size, 0x55000000);

        // scroll box
        float y0 = static_cast<float>(scroll_) / static_cast<float>(items_.size());
        float y1 = y0 + static_cast<float>(max_items_) / static_cast<float>(items_.size());
        glm::vec2 scrollbox_p0(scrollbar_pos.x, scrollbar_pos.y + y0 * scrollbar_size.y);
        glm::vec2 scrollbox_p1(scrollbar_pos.x + scrollbar_size.x, scrollbar_pos.y + y1 * scrollbar_size.y);
        ctx.DrawRect(scrollbox_p0, scrollbox_p1, 0x44FFFFFF);

        res_itemsize.x -= scrollbar_size.x;
    }

    // draw items
    DrawMenuItemArgs args(ctx);
    args.size = res_itemsize;
    args.pos.x = pos.x;
    args.focus_time = focus_switch_time_;

    size_t end = glm::min(items_.size(), scroll_ + max_items_);
    for (size_t i = scroll_; i < end; ++i)
    {
        args.focused = focus_ == i;
        args.pos.y = pos.y + menu_title_height + static_cast<float>(i - scroll_) * res_itemsize.y;

        items_[i]->Draw(args);
    }
}

void gui::Menu::Input(MenuInput in, float time)
{
    switch (in)
    {
    case MI_UP:
        SwitchFocus(-1, time);
        break;

    case MI_DOWN:
        SwitchFocus(1, time);
        break;

    case MI_BACK:
        OnExit();
        break;

    default:
        if (!items_.empty())
            items_[focus_]->Input(in, time);
        break;
    }
}

void gui::Menu::SetTitle(std::string title)
{
    title_ = std::move(title);
}

void gui::Menu::SetFocusedItemIndex(size_t idx)
{
    if (idx >= items_.size())
        return;

    focus_ = idx;
    UpdateScroll();
}

glm::vec2 gui::Menu::MeasureSize() const
{
    return glm::vec2(itemsize_.x,
                     menu_title_height + itemsize_.y * static_cast<float>(glm::min(items_.size(), max_items_)));
}

void gui::Menu::SwitchFocus(int dir, float time)
{
    if (items_.empty())
        return;

    size_t old_focus = focus_;

    if (items_.empty())
        focus_ = 0;
    else
        focus_ = (focus_ + items_.size() + dir) % items_.size();

    if (focus_ != old_focus)
    {
        focus_switch_time_ = time;
        OnFocusChanged();
        UpdateScroll();
    }
}

void gui::Menu::UpdateScroll()
{
    const size_t num_items = items_.size();

    if (scroll_ + max_items_ > num_items)
    {
        if (num_items > max_items_)
            scroll_ = num_items - max_items_;
        else
            scroll_ = 0;
    }

    if (focus_ >= scroll_ + max_items_)
    {
        scroll_ = focus_ - max_items_ + 1;
    }
    else if (focus_ < scroll_)
    {
        scroll_ = focus_;
    }
}

// ButtonMenuItem

gui::ButtonMenuItem::ButtonMenuItem(std::string text) : text_(std::move(text)) {}

void gui::ButtonMenuItem::Draw(const DrawMenuItemArgs& args) const
{
    Super::Draw(args);

    uint32_t text_color = args.focused ? COLOR_FOCUSED : COLOR_INACTIVE;
    uint32_t arrow_color = 0xFFFFFFFF;

    float padding = 30.0f;
    bool draw_centered = false;
    if (centered_ && text2_.empty())
    {
        auto center_padding = (args.size.x - args.ctx.MeasureText(text_).x) * 0.5f;
        if (center_padding > padding)
        {
            // only draw centered if it fits
            padding = center_padding;
            draw_centered = true;
        }
    }

    glm::vec2 text_pos = args.pos + glm::vec2(padding, args.size.y * 0.5f);

    float cursor_x = args.pos.x + args.size.x - padding;

    // text 2
    if (!text2_.empty())
    {
        const float max_width = args.size.x * 0.4f;
        cursor_x -= DrawClippedText(args.ctx, text2_, glm::vec2(cursor_x - max_width, text_pos.y), max_width,
                                    text_color, args.focused, args.ctx.GetTime() - args.focus_time, true);
        cursor_x -= 10.0f; // spacing
    }

    // text 1
    float text_size_x = 0.0f;
    if (!text_.empty())
    {
        auto max_width = cursor_x - text_pos.x;
        if (draw_centered)
            max_width += 10.0f; // make it not actually clip as it is tight
        text_size_x += DrawClippedText(args.ctx, text_, text_pos, max_width, text_color, args.focused,
                                       args.ctx.GetTime() - args.focus_time, false);
    }

    // hover arrows
    if (args.focused)
    {
        auto arrow_size = args.ctx.MeasureText("» ");

        // left arrow
        args.ctx.DrawText("» ", text_pos + arrow_size * glm::vec2(-1.0f, -0.5f), arrow_color);

        // right arrow
        glm::vec2 right_arrow_pos(text2_.empty() ? (text_pos.x + text_size_x) : (args.pos.x + args.size.x - padding),
                                  text_pos.y);
        args.ctx.DrawText(" «", right_arrow_pos + arrow_size * glm::vec2(0.0f, -0.5f), arrow_color);
    }
}

void gui::ButtonMenuItem::Input(MenuInput in, float time)
{
    if (in == MI_ENTER && click_cb_)
        click_cb_();
}

void gui::ButtonMenuItem::SetClickCallback(std::function<void()> click_cb)
{
    click_cb_ = std::move(click_cb);
}

// SelectMenuItem

gui::SelectMenuItem::SelectMenuItem(std::string text) : ButtonMenuItem(std::move(text)) {}

void gui::SelectMenuItem::Draw(const DrawMenuItemArgs& args) const
{
    // Super::Draw(args);
    uint32_t text_color = args.focused ? COLOR_FOCUSED : COLOR_INACTIVE2;
    uint32_t option_color = args.focused ? COLOR_FOCUSED : COLOR_INACTIVE;
    uint32_t arrow_color = 0xFFFFFFFF;

    glm::vec2 center = args.pos + glm::vec2(10.0f, args.size.y * 0.5f);

    auto text_size = args.ctx.MeasureText(select_text_);

    glm::vec2 cursor = args.pos + glm::vec2(args.size.x - 10.0f, args.size.y * 0.5f);
    cursor.y -= text_size.y * 0.5f; // centered

    float arrow_width = 0.0f;
    if (args.focused)
    {
        arrow_width = args.ctx.MeasureText("<").x;
        cursor.x -= arrow_width;
        args.ctx.DrawText(">", cursor, arrow_color);
    }

    const auto max_selection_width = args.size.x * 0.45f;
    auto slide_time = args.ctx.GetTime() - glm::max(switch_time_, args.focus_time);
    cursor.x -= DrawClippedText(args.ctx, select_text_, cursor + glm::vec2(-max_selection_width, text_size.y * 0.5f),
                                max_selection_width, option_color, args.focused, slide_time, true);

    if (args.focused)
    {
        cursor.x -= arrow_width;
        args.ctx.DrawText("<", cursor, arrow_color);
    }

    // draw main text
    cursor.x -= 10.0f; // spacing
    DrawClippedText(args.ctx, text_, center, cursor.x - center.x, text_color, args.focused,
                    args.ctx.GetTime() - args.focus_time);
}

void gui::SelectMenuItem::Input(MenuInput in, float time)
{
    switch (in)
    {
    case MI_LEFT:
    case MI_RIGHT:
        if (switch_cb_)
        {
            if (switch_cb_(in == MI_LEFT ? -1 : 1))
            {
                switch_time_ = time;
            }
        }

        break;

    default:
        Super::Input(in, time);
        break;
    }
}

void gui::SelectMenuItem::SetSwitchCallback(std::function<bool(int)> switch_cb)
{
    switch_cb_ = std::move(switch_cb);
}
