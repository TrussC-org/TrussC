#pragma once

#include "tcMod.h"
#include "tcRectNode.h"

namespace trussc {

// =============================================================================
// Layout direction
// =============================================================================
enum class LayoutDirection {
    Vertical,    // VStack: top to bottom
    Horizontal   // HStack: left to right
};
TC_ENUM_LABELS(LayoutDirection, "Vertical", "Horizontal")

// =============================================================================
// Axis sizing mode
// =============================================================================
enum class AxisMode {
    None,      // Don't change size (default)
    Fill,      // Stretch children to fill parent
    Content    // Resize parent to fit children
};
TC_ENUM_LABELS(AxisMode, "None", "Fill", "Content")

// =============================================================================
// LayoutMod - Automatic layout for child nodes
//
// Automatically arranges child RectNodes in vertical or horizontal stack.
// Only works with RectNode (nodes with size).
//
// Axis modes:
//   - CrossAxis: perpendicular to layout direction
//     VStack: width, HStack: height
//   - MainAxis: along layout direction
//     VStack: height, HStack: width
//
// Usage:
//   auto container = make_shared<RectNode>();
//   container->addMod<LayoutMod>(LayoutDirection::Vertical, 10.0f)
//       ->setCrossAxis(AxisMode::Fill)     // children width = parent width
//       ->setMainAxis(AxisMode::Content);  // parent height = sum of children
//
// =============================================================================

class LayoutMod : public Mod {
public:
    LayoutMod(LayoutDirection direction = LayoutDirection::Vertical, float spacing = 0.0f)
        : direction_(direction), spacing_(spacing) {}

    // -------------------------------------------------------------------------
    // Direction & Spacing
    // -------------------------------------------------------------------------

    LayoutDirection getDirection() const { return direction_; }
    LayoutMod& setDirection(LayoutDirection dir) {
        direction_ = dir;
        updateLayout();
        return *this;
    }

    float getSpacing() const { return spacing_; }
    LayoutMod& setSpacing(float spacing) {
        spacing_ = spacing;
        updateLayout();
        return *this;
    }

    // -------------------------------------------------------------------------
    // Axis modes
    // -------------------------------------------------------------------------

    AxisMode getCrossAxis() const { return crossAxis_; }
    LayoutMod& setCrossAxis(AxisMode mode) {
        crossAxis_ = mode;
        updateLayout();
        return *this;
    }

    AxisMode getMainAxis() const { return mainAxis_; }
    LayoutMod& setMainAxis(AxisMode mode) {
        mainAxis_ = mode;
        updateLayout();
        return *this;
    }

    // -------------------------------------------------------------------------
    // Padding
    // -------------------------------------------------------------------------

    float getPaddingLeft() const { return paddingLeft_; }
    float getPaddingTop() const { return paddingTop_; }
    float getPaddingRight() const { return paddingRight_; }
    float getPaddingBottom() const { return paddingBottom_; }

    LayoutMod& setPadding(float padding) {
        paddingLeft_ = paddingTop_ = paddingRight_ = paddingBottom_ = padding;
        updateLayout();
        return *this;
    }

    LayoutMod& setPadding(float vertical, float horizontal) {
        paddingTop_ = paddingBottom_ = vertical;
        paddingLeft_ = paddingRight_ = horizontal;
        updateLayout();
        return *this;
    }

    LayoutMod& setPadding(float top, float right, float bottom, float left) {
        paddingTop_ = top;
        paddingRight_ = right;
        paddingBottom_ = bottom;
        paddingLeft_ = left;
        updateLayout();
        return *this;
    }

    LayoutMod& setPaddingLeft(float v) { paddingLeft_ = v; updateLayout(); return *this; }
    LayoutMod& setPaddingTop(float v) { paddingTop_ = v; updateLayout(); return *this; }
    LayoutMod& setPaddingRight(float v) { paddingRight_ = v; updateLayout(); return *this; }
    LayoutMod& setPaddingBottom(float v) { paddingBottom_ = v; updateLayout(); return *this; }

    // -------------------------------------------------------------------------
    // Reflection
    // -------------------------------------------------------------------------
    // Every value re-runs the layout through its setter on edit.
    TC_REFLECT(LayoutMod, Mod) {
        TC_VALUE(direction, getDirection, setDirection)
        TC_VALUE(spacing, getSpacing, setSpacing)
        TC_VALUE(crossAxis, getCrossAxis, setCrossAxis)
        TC_VALUE(mainAxis, getMainAxis, setMainAxis)
        TC_VALUE(paddingLeft, getPaddingLeft, setPaddingLeft)
        TC_VALUE(paddingTop, getPaddingTop, setPaddingTop)
        TC_VALUE(paddingRight, getPaddingRight, setPaddingRight)
        TC_VALUE(paddingBottom, getPaddingBottom, setPaddingBottom)
    }

    // -------------------------------------------------------------------------
    // Manual layout trigger
    // -------------------------------------------------------------------------

    void updateLayout() {
        Node* owner = getOwner();
        if (!owner) return;

        auto* rectOwner = dynamic_cast<RectNode*>(owner);
        if (!rectOwner) return;

        const auto& children = owner->getChildren();

        // Calculate available space
        float availableWidth = rectOwner->getWidth() - paddingLeft_ - paddingRight_;
        float availableHeight = rectOwner->getHeight() - paddingTop_ - paddingBottom_;

        // First pass: calculate total size and apply cross-axis Fill
        float totalMainSize = 0;
        int activeCount = 0;

        for (const auto& child : children) {
            auto* rectChild = dynamic_cast<RectNode*>(child.get());
            if (!rectChild || !child->isActive()) continue;

            activeCount++;

            if (direction_ == LayoutDirection::Vertical) {
                // VStack: cross = width, main = height
                if (crossAxis_ == AxisMode::Fill) {
                    rectChild->setWidth(availableWidth);
                }
                totalMainSize += rectChild->getHeight();
            } else {
                // HStack: cross = height, main = width
                if (crossAxis_ == AxisMode::Fill) {
                    rectChild->setHeight(availableHeight);
                }
                totalMainSize += rectChild->getWidth();
            }
        }

        // Add spacing to total
        if (activeCount > 1) {
            totalMainSize += spacing_ * (activeCount - 1);
        }

        // Main-axis Fill ignores existing child sizes, just like cross-axis Fill.
        double remainingMainSize = 0;
        float mainShare = 0;
        if (mainAxis_ == AxisMode::Fill && activeCount > 0) {
            remainingMainSize = (direction_ == LayoutDirection::Vertical
                ? availableHeight : availableWidth) - spacing_ * (activeCount - 1);
            mainShare = remainingMainSize / activeCount;
        }

        // Apply Fill before measuring cross-axis Content: size hooks may
        // change the cross size when the main size is assigned.
        int remainingCount = activeCount;
        float maxCrossSize = 0;

        for (const auto& child : children) {
            auto* rectChild = dynamic_cast<RectNode*>(child.get());
            if (!rectChild || !child->isActive()) continue;

            if (mainAxis_ == AxisMode::Fill) {
                // The last participating child takes the rounding remainder.
                float mainSize = remainingCount == 1 ? static_cast<float>(remainingMainSize) : mainShare;
                if (direction_ == LayoutDirection::Vertical) {
                    rectChild->setHeight(mainSize);
                } else {
                    rectChild->setWidth(mainSize);
                }
                // Keep the remainder in double to avoid drift with many children.
                remainingMainSize -= static_cast<double>(mainSize);
                --remainingCount;
            }

            maxCrossSize = std::max(maxCrossSize, direction_ == LayoutDirection::Vertical
                ? rectChild->getWidth() : rectChild->getHeight());
        }

        // Apply Content mode to parent (resize parent to fit children)
        if (mainAxis_ == AxisMode::Content) {
            if (direction_ == LayoutDirection::Vertical) {
                rectOwner->setHeight(totalMainSize + paddingTop_ + paddingBottom_);
            } else {
                rectOwner->setWidth(totalMainSize + paddingLeft_ + paddingRight_);
            }
        }

        if (crossAxis_ == AxisMode::Content) {
            if (direction_ == LayoutDirection::Vertical) {
                rectOwner->setWidth(maxCrossSize + paddingLeft_ + paddingRight_);
            } else {
                rectOwner->setHeight(maxCrossSize + paddingTop_ + paddingBottom_);
            }
        }

        // Position children after all sizing is complete.
        float x = paddingLeft_;
        float y = paddingTop_;
        double fillPosition = direction_ == LayoutDirection::Vertical ? paddingTop_ : paddingLeft_;
        for (const auto& child : children) {
            auto* rectChild = dynamic_cast<RectNode*>(child.get());
            if (!rectChild || !child->isActive()) continue;

            if (mainAxis_ == AxisMode::Fill) {
                // Accumulate positions with the same precision as the remainder.
                if (direction_ == LayoutDirection::Vertical) y = static_cast<float>(fillPosition);
                else x = static_cast<float>(fillPosition);
                fillPosition += static_cast<double>(direction_ == LayoutDirection::Vertical
                    ? rectChild->getHeight() : rectChild->getWidth()) + spacing_;
            }
            child->setPos(x, y);

            if (direction_ == LayoutDirection::Vertical) {
                y += rectChild->getHeight() + spacing_;
            } else {
                x += rectChild->getWidth() + spacing_;
            }
        }
    }

protected:
    // -------------------------------------------------------------------------
    // Mod lifecycle
    // -------------------------------------------------------------------------

    void setup() override {
        updateLayout();
    }

    void earlyUpdate() override {
        // Could add auto-relayout on change detection here
    }

    // -------------------------------------------------------------------------
    // Exclusivity - only one LayoutMod per node
    // -------------------------------------------------------------------------

    bool isExclusive() const override { return true; }

    // -------------------------------------------------------------------------
    // Restrict to RectNode
    // -------------------------------------------------------------------------

    bool canAttachTo(Node* node) override {
        return dynamic_cast<RectNode*>(node) != nullptr;
    }

private:
    LayoutDirection direction_ = LayoutDirection::Vertical;
    float spacing_ = 0.0f;
    AxisMode crossAxis_ = AxisMode::None;
    AxisMode mainAxis_ = AxisMode::None;
    float paddingLeft_ = 0.0f;
    float paddingTop_ = 0.0f;
    float paddingRight_ = 0.0f;
    float paddingBottom_ = 0.0f;
};

} // namespace trussc
