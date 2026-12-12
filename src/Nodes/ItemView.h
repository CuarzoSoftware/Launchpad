#ifndef LAUNCHPAD_ITEMVIEW_H
#define LAUNCHPAD_ITEMVIEW_H

#include <Core/Model.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKImageFrame.h>
#include <CZ/AK/Nodes/AKActivityIndicator.h>
#include <CZ/AK/Nodes/AKRoundSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/skia/core/SkPoint.h>
#include <CZ/skia/core/SkRect.h>
#include <memory>
#include <vector>

/**
 * @brief An app or a group in the grid: its icon and, below, its name.
 *
 * A group's icon is a translucent rounded tile with its first apps' icons, small. An app's can
 * show that tile behind it too (setTileShown(): another app is being dragged over it, dropping
 * it there groups them).
 *
 * Icons load in the background (see Launchpad::iconProvider()): until there's one, a spinner
 * turns where it goes.
 *
 * It takes no input: the surface knows where each one is (see iconRect()). Placed by the surface
 * too, moving towards its target (see setTarget() and step()).
 */
class ItemView final : public AKContainer
{
public:
    /// The view of a page's item.
    ItemView(ItemRef item, AKNode *parent) noexcept;

    /// The view of an app alone (in a group's panel, or a search result).
    ItemView(const std::string &appId, AKNode *parent) noexcept;

    ItemRef item;       ///< nullptr: an app alone
    std::string appId;  ///< The app (empty for a group)

    /// The size of its cell, and of the icon in it (at the top, centered).
    void setMetrics(SkSize cell, SkScalar icon) noexcept;
    SkScalar iconSize() const noexcept { return m_icon; }

    /// Reads the item again (a group's name and apps).
    void refresh() noexcept;

    /// Where it goes (its cell's top left corner, in its parent).
    void setTarget(SkPoint pos, bool jump = false) noexcept;
    SkPoint target() const noexcept { return m_target; }
    SkPoint pos() const noexcept { return m_pos; }

    /// Where its parent is, in the space of those positions (e.g. a page among the pages: the
    /// positions stay the same whatever the parent, see LaunchpadSurface's page scenes).
    void setOrigin(SkPoint origin) noexcept;

    /// The page whose scene it's in (-1: none), and the one it goes to. The surface's.
    Int64 scenePage { -1 }, targetPage { -1 };

    /// Moves towards the target. @p k: how much of the way (0 to 1). False once there.
    bool step(SkScalar k) noexcept;

    /// The icon's rect, in its parent.
    SkRect iconRect() const noexcept;

    /// The icon's rect on the screen (as drawn).
    SkIRect iconWorldRect() const noexcept { return m_frame.worldRect(); }

    /// The icon grows by this factor, around its center (e.g. while dragged).
    void setIconScale(SkScalar scale) noexcept;

    /// The group tile behind an app's icon (see the class description).
    void setTileShown(bool shown) noexcept;

    void setLabelShown(bool shown) noexcept { m_label.setVisible(shown); }

    /// Opacity of the whole view.
    void setViewOpacity(SkScalar opacity) noexcept;

private:
    void init() noexcept;
    void apply() noexcept;
    void layoutIcon() noexcept;
    void updateSpinner() noexcept;
    void iconLoaded(const std::string &appId) noexcept;
    void applyPos() noexcept;

    AKRoundSolidColor m_tile { 0x38FFFFFF, CZBorderRadius::Make(20), this };
    AKImageFrame m_frame { this };
    std::vector<std::unique_ptr<AKImageFrame>> m_minis; // A group's apps
    AKActivityIndicator m_spinner { 16, this };          // While its icon (or a group's first ones) loads
    AKContainer m_labelBox { YGFlexDirectionRow, false, this };
    AKText m_label { "", &m_labelBox };
    SkSize m_cell { 120.f, 130.f };
    SkScalar m_icon { 80.f }, m_scale { 1.f };
    SkPoint m_pos {}, m_target {}, m_origin {};
    bool m_tileShown { false };
};

#endif // LAUNCHPAD_ITEMVIEW_H
