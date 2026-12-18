// Shows the selected recording's filename in the toolbar.
// Hovering reveals the full path without widening the toolbar.
#pragma once
#include <TrussC.h>
namespace tcx::inputreplay {
class Label : public trussc::RectNode {
public:
    Label() { enableEvents(); setSize(220, 20); }
    void setPath(const std::filesystem::path& path) { path_ = path; }
    void draw() override {
        auto name = trussc::pathToUtf8(path_.filename());
        if (name.empty()) name = "No file";
        if (trussc::getBitmapStringWidth(name) > getWidth() - 8) {
            do {
                auto end = name.size() - 1;
                while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80) --end;
                name.erase(end);
            } while (!name.empty() && trussc::getBitmapStringWidth(name + "...") > getWidth() - 8);
            name += "...";
        }
        trussc::setColor(1.0f);
        trussc::drawBitmapString(name, 4, getHeight() / 2, trussc::Direction::Left, trussc::Direction::Center);
        if (isMouseOver() && !path_.empty()) {
            const auto full = trussc::pathToUtf8(path_);
            const float width = trussc::getBitmapStringWidth(full) + 12;
            const float x = (std::min)(0.0f, float(trussc::getViewportWidth()) - localToGlobal(trussc::Vec3(0, 0, 0)).x - width - 8);
            trussc::setColor(0.12f);
            trussc::drawRectRounded(x, 30, width, 20, 4);
            trussc::setColor(1.0f);
            trussc::drawBitmapString(full, x + 6, 40, trussc::Direction::Left, trussc::Direction::Center);
        }
    }
private:
    std::filesystem::path path_;
};
} // namespace tcx::inputreplay
