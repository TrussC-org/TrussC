#pragma once

#include <TrussC.h>

namespace tcx::quadwarp {

class QuadWarp {
public:
    QuadWarp();
    
    void setup();
    void setSourceRect(const trussc::Rect& rect);
    void setTargetRect(const trussc::Rect& rect);
    
    void update();
    void draw();
    
    trussc::Mat4 getMatrix() const;

    // Inverse warp, without clamping. On invalid geometry/results, leaves source unchanged.
    bool screenToSource(const trussc::Vec2& screen, trussc::Vec2& source) const;
    // Forward warp, without clamping. On invalid geometry/results, leaves screen unchanged.
    bool sourceToScreen(const trussc::Vec2& source, trussc::Vec2& screen) const;
    
    // Input control
    void setInputEnabled(bool enabled);
    bool isInputEnabled() const { return inputEnabled_; }
    void toggleInput() { setInputEnabled(!inputEnabled_); }

    // Draw UI (outline and anchors)
    void drawUI();

    // UI Customization
    void setAnchorSize(float size) { anchorSize_ = size; }
    void setUIColor(const trussc::Color& c) { uiColor_ = c; }
    void setUIHoverColor(const trussc::Color& c) { uiHoverColor_ = c; }
    void setUISelectedColor(const trussc::Color& c) { uiSelectedColor_ = c; }

    void save(const std::string& path = "quadwarp.json");
    // Returns false without changing corners if either array is invalid.
    // Missing settings return false silently; existing invalid files warn.
    bool load(const std::string& path = "quadwarp.json");

    trussc::Vec2 srcPoints[4];
    trussc::Vec2 dstPoints[4];

private:
    void onMouseMoved(trussc::MouseMoveEventArgs& e);
    void onMousePressed(trussc::MouseEventArgs& e);
    void onMouseDragged(trussc::MouseDragEventArgs& e);
    void onMouseReleased(trussc::MouseEventArgs& e);
    void onKeyPressed(trussc::KeyEventArgs& e);

    int selectedIndex_ = -1;
    int hoverIndex_ = -1;
    float anchorSize_ = 6.0f;
    float nudgeAmount_ = 0.2f;
    bool inputEnabled_ = false;
    
    trussc::Color uiColor_ = trussc::Color(0.0f, 0.8f, 0.0f);
    trussc::Color uiHoverColor_ = trussc::Color(1.0f, 1.0f, 0.0f);
    trussc::Color uiSelectedColor_ = trussc::Color(1.0f, 0.2f, 0.2f);

    // Event listeners (auto-disconnect on destruction or reset)
    trussc::EventListener mouseMoveListener_;
    trussc::EventListener mousePressListener_;
    trussc::EventListener mouseDragListener_;
    trussc::EventListener mouseReleaseListener_;
    trussc::EventListener keyPressListener_;
};

} // namespace tcx::quadwarp

// Compatibility names are removed in v1.0.0.
namespace tcx { using QuadWarp [[deprecated("Use tcx::quadwarp::QuadWarp. Will be removed in v1.0.0")]] = tcx::quadwarp::QuadWarp; }
