#include "font.hpp"

#include "assets/cmdfile.hpp"

std::shared_ptr<gui::Font> gui::Font::Load(const std::string& name)
{
    return LoadFromFile("data/" + name + ".font");
}

std::shared_ptr<gui::Font> gui::Font::LoadFromFile(const std::string& path)
{
    auto font = std::make_shared<Font>();

    glm::vec2 size(1.0f);

    auto PxToUv = [&](const glm::vec2& pos_px) { return pos_px / size; };

    assets::LoadCMDFile(path, [&](const std::string& cmd, CmdLineStream& iss) {
        if (cmd == "c")
        {
            int icp = 0;
            glm::vec2 c_pos(0.0f);
            glm::vec2 c_size(0.0f);
            glm::vec3 c_offset(0.0f);
            float xadv = 0.0f;

            iss >> icp >> c_pos.x >> c_pos.y >> c_size.x >> c_size.y >> c_offset.x >> c_offset.y >> xadv;

            if (icp < 0)
                icp = 0;

            auto cp = static_cast<uint32_t>(icp);

            auto& glyph = font->glyphs_.Alloc(cp);
            glyph.uv0 = PxToUv(c_pos);
            glyph.uv1 = PxToUv(c_pos + c_size);
            glyph.offset = c_offset;
            glyph.size = c_size;
            glyph.advance = xadv;
        }
        else if (cmd == "texture")
        {
            std::string tex_name;
            iss >> tex_name >> size.x >> size.y;

            font->texture_ = assets::AssetManager::GetInstance().Get<gfx::Texture>(tex_name);
        }
        else if (cmd == "size")
        {
            iss >> font->line_height_;
        }
    });

    return font;
}
