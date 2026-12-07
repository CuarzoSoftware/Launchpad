#include <Nodes/ZoomScene.h>
#include <CZ/AK/Events/AKRenderEvent.h>
#include <CZ/AK/AKLog.h>
#include <CZ/Ream/RSurface.h>
#include <CZ/Ream/RPass.h>
#include <CZ/AK/Events/AKBakeEvent.h>
#include <algorithm>

void ZoomScene::setZoom(SkScalar zoom) noexcept
{
    zoom = std::max(1.f, zoom);

    if (zoom == m_zoom)
        return;

    const bool wasZoomed { m_zoom != 1.f };
    m_zoom = zoom;

    if (zoom != 1.f)
    {
        // Where the picture was empty or opaque, it isn't anymore
        invisibleRegion.setEmpty();
        opaqueRegion.setEmpty();
    }
    else if (wasZoomed)
        addChange(AKRenderable::CHSize); // Baked from scratch: those regions are found again

    addDamage(AK_IRECT_INF);
}

void ZoomScene::bakeEvent(const AKBakeEvent &event)
{
    bakeChildren(event);

    if (m_zoom == 1.f)
        return;

    // As in setZoom(): what changed in the picture shows up elsewhere, larger
    invisibleRegion.setEmpty();
    event.opaque.setEmpty();

    if (!event.damage.isEmpty())
        event.damage.setRect(AK_IRECT_INF);
}

void ZoomScene::renderEvent(const AKRenderEvent &e)
{
    if (m_zoom == 1.f)
    {
        AKSubScene::renderEvent(e);
        return;
    }

    const auto surface { this->surface() };

    if (!surface)
        return;

    // The middle of the picture, over the whole node
    const SkRect whole { surface->geometry().dst };
    const SkScalar w { whole.width() / m_zoom }, h { whole.height() / m_zoom };

    RDrawImageInfo info {};
    info.image = surface->image();
    info.src = SkRect::MakeXYWH(whole.centerX() - w * 0.5f, whole.centerY() - h * 0.5f, w, h);
    info.srcTransform = surface->geometry().transform;
    info.dst = e.rect;
    e.pass->getPainter()->drawImage(info, &e.damage);
}
