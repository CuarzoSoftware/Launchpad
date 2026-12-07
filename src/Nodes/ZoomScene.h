#ifndef LAUNCHPAD_ZOOMSCENE_H
#define LAUNCHPAD_ZOOMSCENE_H

#include <CZ/AK/Nodes/AKSubScene.h>

using namespace CZ;

/**
 * @brief A sub scene shown larger than it is, around its center (what doesn't fit is cut off).
 *
 * Its children are baked as always (at their size, into the node's own surface): only the part of
 * that picture shown changes (the middle 1 / zoom of it, stretched over the whole node). So
 * zooming costs nothing but drawing the picture again: nothing is laid out or baked anew.
 *
 * Baking also tells the scene where the picture is empty or opaque and where it changed, so it
 * only draws those parts. None of that holds for the zoomed picture (everything is elsewhere):
 * meanwhile it's all drawn, and all damaged when the zoom changes.
 *
 * Launchpad's content while it shows up (from larger than the screen to its size) and goes away.
 */
class ZoomScene final : public AKSubScene
{
public:
    using AKSubScene::AKSubScene;

    /// 1: as it is. Larger: that many times larger.
    void setZoom(SkScalar zoom) noexcept;
    SkScalar zoom() const noexcept { return m_zoom; }

protected:
    void bakeEvent(const AKBakeEvent &event) override;
    void renderEvent(const AKRenderEvent &event) override;

private:
    SkScalar m_zoom { 1.f };
};

#endif // LAUNCHPAD_ZOOMSCENE_H
