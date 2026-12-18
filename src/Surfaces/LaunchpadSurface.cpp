#include <CZ/Core/Events/CZColorSchemeEvent.h>
#include <Surfaces/LaunchpadSurface.h>
#include <Core/Launchpad.h>
#include <Core/Log.h>
#include <CZ/Marco/MScreen.h>
#include <CZ/XDG/XDGKit.h>
#include <CZ/XDG/XDGDesktopEntry.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/AK/Effects/AKBackgroundEffect.h>
#include <CZ/Core/CZEase.h>
#include <CZ/Core/CZKeymap.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/skia/modules/skparagraph/include/TextStyle.h>
#include <linux/input-event-codes.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>

using namespace skia::textlayout;

static constexpr SkScalar BlurRadius { 42.f };      // Of the picture, once shown
static constexpr SkScalar DimOpacity { 0.26f };     // Over it
static constexpr SkScalar FolderDim { 0.82f };      // How much the pages fade behind an open group
static constexpr SkScalar SearchWidth { 260.f };
static constexpr SkScalar DotSize { 8.f };
static constexpr SkScalar DotGap { 14.f };
static constexpr SkScalar LabelRoom { 30.f };       // Below an icon: its name
static constexpr SkScalar DragThreshold { 6.f };
static constexpr SkScalar DragScale { 1.15f };
static constexpr SkScalar EdgeWidth { 56.f };       // Holding a dragged item there changes the page
static constexpr Int64 EdgeMs { 650 };
static constexpr Int64 GroupMs { 450 };             // Held over an item to group them
// Private MIME type of a dragged app (no data: the surface knows which one). Others get its
// desktop file as a text/uri-list.
static constexpr const char *AppMimeType { "application/x-cz-launchpad-app" };
static constexpr SkScalar ShowZoom { 1.22f };       // The apps while hidden: they shrink to their size showing up
static constexpr UInt32 ZoomMs { 260 };             // An opened app's icon growing in place, fading out
static constexpr SkScalar ZoomScale { 2.6f };
static constexpr double MaxShowStepMs { 34.0 };     // Of the fade, per frame (see m_showAnim)
static constexpr Int64 ReflowMs { 280 };            // Held between items before the others make room
static constexpr SkScalar OverZone { 0.42f };       // Of an icon's size, from its center: dropping there groups
static constexpr SkScalar KeepOverZone { 0.62f };   // Once over it: until this far (it doesn't flicker at the border)
static constexpr SkScalar SwipePx { 48.f };         // Scrolled this far with two fingers: the next page
static constexpr Int64 WheelMs { 220 };             // A page per wheel step, not faster
static constexpr UInt32 FingersEndMs { 140 };       // No more scrolling: the page settles
static constexpr SkScalar FlickSpeed { 0.35f };     // Dragging the pages this fast (px per ms) when let go: the next page
static constexpr size_t FolderRows { 3 };           // Of a group's panel, at most (it scrolls)
static constexpr double MoveTime { 0.075 };         // Items reach their places (time constant, seconds)
static constexpr double FolderTime { 0.06 };

// Below the grid: the page dots, then room for the dock (it stays over the surface, and a client
// can't know its size)
static SkScalar BottomRoom(SkScalar height) noexcept
{
    return std::round(std::clamp(height * 0.125f, 104.f, 160.f));
}

static void Fill(AKNode &node) noexcept
{
    node.layout().setPositionType(YGPositionTypeAbsolute);
    node.layout().setPosition(YGEdgeLeft, 0.f);
    node.layout().setPosition(YGEdgeTop, 0.f);
    node.layout().setWidthPercent(100.f);
    node.layout().setHeightPercent(100.f);
}

static Int64 MsSince(std::chrono::steady_clock::time_point since) noexcept
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - since).count();
}

LaunchpadSurface::LaunchpadSurface() noexcept
{
    setColor(CZAdaptiveColor(0));
    setBlurMaterial(std::nullopt);
    setBorderRadius(CZBorderRadius::Make(0));
    setScope("cz-launchpad");
    setLayer(Layer::Overlay);
    setKeyboardInteractivity(KeyboardInteractivity::Exclusive); // Typing searches
    setAnchor(CZEdgeTop | CZEdgeRight | CZEdgeBottom | CZEdgeLeft);
    setExclusiveZone(-1); // The whole screen, like the picture behind

    // Shown on the screen the compositor chose: its scale is known once it's on it
    onEnteredScreen.subscribe(this, [this](MScreen &){ applyBackground(); });
    requestAvailableWidth();
    requestAvailableHeight();

    // Light text over the dimmed picture, whatever the system's appearance
    pinColorScheme(CZColorScheme::Dark);

    for (AKNode *node : std::initializer_list<AKNode*>{ &m_background, &m_dim, &m_pagesScene, &m_resultsLayer, &m_dragLayer })
    {
        node->setPassive();
        Fill(*node);
    }

    // The pages side by side, moved with the scroll (see applyScroll())
    m_pagesLayer.setPassive();
    m_pagesLayer.layout().setPositionType(YGPositionTypeAbsolute);
    m_pagesLayer.layout().setPosition(YGEdgeTop, 0.f);
    m_pagesLayer.layout().setHeightPercent(100.f);
    m_resultsLayer.setVisible(false);

    m_search.layout().setPositionType(YGPositionTypeAbsolute);
    m_search.layout().setWidth(SearchWidth);
    // Its own color scheme, as the picture behind it asks (see applyBackground()), never the
    // system's nor the surface's: kept if something else changes it
    m_search.setFillColor({ 0x80FFFFFF, 0x2EFFFFFF });
    m_search.onTextChanged.subscribe(this, [this](const std::string &){ searchChanged(); });
    m_search.editor.installEventFilter(this);

    m_dotsBox.setPassive();
    m_dotsBox.layout().setPositionType(YGPositionTypeAbsolute);
    m_dotsBox.layout().setPosition(YGEdgeLeft, 0.f);
    m_dotsBox.layout().setWidthPercent(100.f);
    m_dotsBox.layout().setHeight(DotSize);
    m_dotsBox.layout().setJustifyContent(YGJustifyCenter);
    m_dotsBox.layout().setGap(YGGutterColumn, DotGap);

    // The group's panel (see layoutChrome() and applyFolder())
    m_folderScene.setPassive();
    m_folderPanel.setPassive();
    m_folderContent.setPassive();
    m_folderScene.layout().setPositionType(YGPositionTypeAbsolute);
    Fill(m_folderPanel);
    m_folderContent.layout().setPositionType(YGPositionTypeAbsolute);
    m_folderScene.setVisible(false);

    // Its name, above
    m_titleBox.setPassive();
    m_titleBox.layout().setPositionType(YGPositionTypeAbsolute);
    m_titleBox.layout().setPosition(YGEdgeLeft, 0.f);
    m_titleBox.layout().setWidthPercent(100.f);
    m_titleBox.layout().setJustifyContent(YGJustifyCenter);
    m_titleBox.setVisible(false);

    TextStyle style { theme()->DefaultTextStyle };
    SkPaint paint;
    paint.setColor(SK_ColorWHITE);
    paint.setAntiAlias(true);
    style.setColor(SK_ColorWHITE);
    style.setForegroundPaint(paint);
    style.setFontSize(26.f);
    style.setFontStyle(SkFontStyle(SkFontStyle::kSemiBold_Weight, SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant));
    style.resetShadows();
    m_title.setTextStyle(style);
    m_title.setTextColor(CZAdaptiveColor(0xFFFFFFFF));
    m_title.setEditable(true);
    m_title.setMaxLines(1);
    m_title.setCursor(CZCursorShape::Text);
    m_title.onTextChanged.subscribe(this, [this]{
        if (!m_folder || m_title.text() == m_folder->name)
            return;

        // The group keeps its name while the field is empty
        if (m_title.text().find_first_not_of(' ') == std::string::npos)
            return;

        m_folder->name = m_title.text();
        m_folder->category.clear(); // Named by the user: not a category's group anymore
        m_titleEdited = true;

        if (auto it { m_views.find(m_folder.get()) }; it != m_views.end())
            it->second->refresh();
    });
    m_title.onSubmit.subscribe(this, [this]{ m_search.editor.setKeyboardFocus(true); });

    // Only a ticker: the progress is counted here, a frame's worth at most per update. The first
    // frames after mapping are slow (the icons and the picture are loaded): timed by the clock
    // alone, the fade would be over before anything was seen.
    m_showAnim.setDuration(3600000);
    m_showAnim.onUpdate.subscribe(this, [this](CZAnimation*){
        const auto now { Clock::now() };
        const double dt { std::min(std::chrono::duration<double, std::milli>(now - m_showLast).count(), MaxShowStepMs) };
        m_showLast = now;

        // Fading in: not before its first (transparent) frames were drawn
        if (m_showTo > m_showFrom && m_framesSinceMap < 2)
        {
            update();
            return;
        }

        m_showT = std::min(1.0, m_showT + dt / std::max<double>(1.0, m_showMs));
        m_show = m_showFrom + (m_showTo - m_showFrom) * SkScalar(CZEase::OutCubic(m_showT));
        applyShow();

        if (m_showT < 1.0)
            return;

        m_showAnim.pause();
        m_show = m_showTo;
        applyShow();

        if (m_shown)
            return;

        // Hidden: as it starts the next time
        setMapped(false);
        closeFolder(false);
        m_search.clear();
        m_zoom.reset();
    });

    onDNDEnter.subscribe(this, [this](MDNDOffer &offer, const SkPoint &pos){ dndMoved(offer, pos); });
    onDNDMotion.subscribe(this, [this](MDNDOffer &offer, const SkPoint &pos){ dndMoved(offer, pos); });
    onDNDLeave.subscribe(this, [this](MDNDOffer&){
        m_dndInside = false;

        if (m_drag.active && m_drag.dnd)
            setOver(nullptr);
    });
    onDNDDrop.subscribe(this, [this](MDNDOffer &offer, const SkPoint &pos){
        if (!m_drag.active || !m_drag.dnd || m_drag.result || !offer.hasMimeType(AppMimeType))
            return;

        // Complete the session (there's no data to read), then it's placed as usual
        dndMoved(offer, pos);

        if (const Int32 fd { offer.receive(AppMimeType) }; fd >= 0)
            close(fd);

        offer.finish();
        m_dndInside = false;
        m_drag.view->setViewOpacity(1.f);
        m_drag.dnd = false; // Over as far as the item goes: the source's events find nothing to do
        drop();
    });

    m_zoomAnim.setDuration(ZoomMs);
    m_zoomAnim.onUpdate.subscribe(this, [this](CZAnimation *a){ applyZoom(a->value()); });
    m_zoomAnim.onFinish.subscribe(this, [this](CZAnimation*){ m_zoom.reset(); update(); });

    m_tick.setDuration(3600000);
    m_tick.onUpdate.subscribe(this, [this](CZAnimation*){ tick(); });

    // Held still, nothing else tells it to look again (edges, grouping, making room)
    m_dragHold.setCallback([this](CZTimer*){ updateDrag(); });
    m_fingersEnd.setCallback([this](CZTimer*){
        if (!m_fingers)
            return;

        // A short swipe is enough for the next page
        m_fingers = false;
        const SkScalar moved { m_scroll - m_fingersFrom };
        const SkScalar pageWidth { std::max(1.f, m_m.width) };
        Int64 page { Int64(std::round(m_fingersFrom / pageWidth)) };

        if (std::abs(moved) > std::min(SwipePx, pageWidth * 0.05f))
            page += moved > 0.f ? 1 : -1;

        setPage(page);
    });

    applyShow();
}

LaunchpadSurface::~LaunchpadSurface() noexcept
{
    m_search.editor.removeEventFilter(this);
}

/* ---------------------------------------- Show / hide ---------------------------------------- */

void LaunchpadSurface::show(MScreen *screen) noexcept
{
    if (m_shown)
        return;

    m_shown = true;

    // Still fading out on another screen: it starts over on this one
    if (mapped() && screen && screen != this->screen())
    {
        m_showAnim.pause();
        setMapped(false);
    }

    if (!mapped())
    {
        if (screen)
            setScreen(screen);

        // Transparent before it's mapped: it fades in from nothing
        m_show = 0.f;
        m_framesSinceMap = 0;
        m_zoomAnim.pause();
        m_zoom.reset();
        applyShow();
        closeFolder(false);
        m_search.clear();
        setMapped(true);
    }

    m_page = std::clamp<Int64>(m_page, 0, Int64(GetLaunchpad()->model.pages.size()) - 1);
    m_backgroundSize = {}; // The picture may be another one
    updateMetrics();
    applyBackground();
    layoutChrome();
    rebuildDots();
    layoutPages(true);
    setPage(m_page, false);
    setKeyboardInteractivity(KeyboardInteractivity::Exclusive);
    m_search.editor.setKeyboardFocus(true);
    animateShow(1.f, ShowMs);
}

void LaunchpadSurface::hide() noexcept
{
    if (!m_shown)
        return;

    if (m_drag.active)
        drop();

    m_shown = false;
    m_pressed = false;
    m_pressedView = nullptr;

    if (m_mouseSwipe)
        endMouseSwipe();

    if (m_titleEdited)
    {
        m_titleEdited = false;
        GetLaunchpad()->model.save();
    }

    // The windows get the keyboard back right away (an app opened from here shows up meanwhile)
    setKeyboardInteractivity(KeyboardInteractivity::None);
    animateShow(0.f, HideMs);
}

void LaunchpadSurface::animateShow(SkScalar to, UInt32 ms) noexcept
{
    // From where it is (e.g. hidden while still fading in)
    m_showFrom = m_show;
    m_showTo = to;
    m_showMs = ms;
    m_showT = 0.0;
    m_showLast = Clock::now();
    m_showAnim.pause();
    m_showAnim.reset();
    m_showAnim.start();
}

void LaunchpadSurface::applyShow() noexcept
{
    // Always fully blurred: it only fades
    m_background.setBlurRadius(BlurRadius);
    m_background.setOpacity(m_show);
    m_dim.setOpacity(DimOpacity * m_show);
    // The apps: from larger than the screen (only how their picture is drawn, see ZoomScene)
    const SkScalar zoom { 1.f + (ShowZoom - 1.f) * (1.f - m_show) };
    m_pagesScene.setZoom(zoom);
    m_folderScene.setZoom(zoom);
    m_search.setTreeOpacity(m_show);
    m_dotsBox.setTreeOpacity(m_show);
    applyFolder();
    updateDots();
    update();
}

void LaunchpadSurface::applyFolder() noexcept
{
    m_pagesScene.setOpacity(m_show * (1.f - FolderDim * m_folderT));
    m_folderScene.setOpacity(m_show * m_folderT);
    m_title.setOpacity(m_show * m_folderT);
    const bool visible { m_folder && m_folderT > 0.f };
    m_folderScene.setVisible(visible);
    m_titleBox.setVisible(visible);
}

/* ------------------------------------------ Layout ------------------------------------------ */

SkPoint LaunchpadSurface::pointer() const noexcept
{
    const SkIRect world { worldRect() };
    return (m_drag.active && m_drag.dnd ? m_dndPos : AKApp::Get()->pointer().pos()) - SkPoint::Make(world.x(), world.y());
}

// The grid: between the search field and the dots, not wider than it's comfortable
static SkScalar GridTop(SkScalar height) noexcept
{
    return std::round(std::clamp(height * 0.065f, 28.f, 80.f)) + AKSearchField::Height + std::round(std::clamp(height * 0.04f, 16.f, 48.f));
}

static SkSize SlotSize(SkScalar width, SkScalar height) noexcept
{
    const SkScalar gridWidth { std::min(width * 0.86f, height * 1.6f) };
    const SkScalar gridHeight { std::max(1.f, height - GridTop(height) - BottomRoom(height)) };
    return SkSize::Make(std::floor(gridWidth / Model::Columns), std::floor(gridHeight / Model::Rows));
}

static SkScalar SlotIconSize(SkSize slot) noexcept
{
    return std::round(std::clamp(std::min(slot.width() * 0.48f, slot.height() - LabelRoom - 28.f), 32.f, 104.f));
}

SkScalar LaunchpadSurface::IconSize(SkISize size) noexcept
{
    return SlotIconSize(SlotSize(SkScalar(size.width()), SkScalar(size.height())));
}

void LaunchpadSurface::updateMetrics() noexcept
{
    Metrics &m { m_m };
    m.width = SkScalar(suggestedSize().width());
    m.height = SkScalar(suggestedSize().height());

    if (m.width <= 0.f || m.height <= 0.f)
    {
        m.width = layout().calculatedWidth();
        m.height = layout().calculatedHeight();
    }

    m.slot = SlotSize(m.width, m.height);
    m.grid = SkPoint::Make(std::round((m.width - m.slot.width() * Model::Columns) * 0.5f), GridTop(m.height));
    m.icon = SlotIconSize(m.slot);
    m.cell = SkSize::Make(m.slot.width(), m.icon + LabelRoom);

    // The group's panel: in the middle, as many columns as fit
    m.panelPad = std::round(m.icon * 0.3f);
    m.folderColumns = std::clamp<size_t>(size_t((m.width * 0.8f - 2 * m.panelPad) / m.slot.width()), 2, 6);
    const size_t count { m_folder ? m_folder->apps.size() + (m_drag.active && m_drag.inFolder ? 1 : 0) : 1 };
    const size_t rows { std::clamp<size_t>((count + m.folderColumns - 1) / m.folderColumns, 1, FolderRows) };
    const SkScalar panelWidth { m.folderColumns * m.slot.width() + 2 * m.panelPad };
    const SkScalar panelHeight { rows * (m.cell.height() + m.panelPad * 0.5f) + 1.5f * m.panelPad };
    m.panel = SkRect::MakeXYWH(std::round((m.width - panelWidth) * 0.5f), std::round((m.height - panelHeight) * 0.5f), panelWidth, std::round(panelHeight));
}

SkPoint LaunchpadSurface::slotPos(size_t slot) const noexcept
{
    const size_t column { slot % Model::Columns }, row { slot / Model::Columns };
    return SkPoint::Make(m_m.grid.x() + column * m_m.slot.width(),
                         m_m.grid.y() + row * m_m.slot.height() + std::round((m_m.slot.height() - m_m.cell.height()) * 0.5f));
}

SkPoint LaunchpadSurface::folderSlotPos(size_t slot) const noexcept
{
    const size_t column { slot % m_m.folderColumns }, row { slot / m_m.folderColumns };
    return SkPoint::Make(m_m.panelPad + column * m_m.slot.width(), m_m.panelPad + row * (m_m.cell.height() + m_m.panelPad * 0.5f));
}

SkScalar LaunchpadSurface::folderContentHeight() const noexcept
{
    const size_t count { m_folderViews.size() + (m_drag.active && m_drag.inFolder ? 1 : 0) };
    const size_t rows { std::max<size_t>(1, (count + m_m.folderColumns - 1) / m_m.folderColumns) };
    return rows * (m_m.cell.height() + m_m.panelPad * 0.5f) + 1.5f * m_m.panelPad;
}

SkScalar LaunchpadSurface::maxFolderScroll() const noexcept
{
    return std::max(0.f, folderContentHeight() - m_m.panel.height());
}

void LaunchpadSurface::applyBackground() noexcept
{
    // Only while shown, on a known screen: the one asked for, or the one the compositor chose (see
    // onEnteredScreen). Decoded for another scale, the picture would be another copy, not the
    // desktop's
    MScreen *on { screen() ? screen() : screens().empty() ? nullptr : *screens().begin() };

    if (!m_shown || !on)
        return;

    // The screen's pixels, though it's only seen blurred: the same picture, fitted the same way
    // (Desk's settings), that the desktop and the lock screen show (shared through the
    // AssetBroker, see AKDesktopBackground::image())
    const Int32 scale { std::max(1, on->props().scale) };
    const SkISize size { std::max(1, Int32(m_m.width) * scale), std::max(1, Int32(m_m.height) * scale) };

    if (m_m.width <= 0.f || m_m.height <= 0.f || size == m_backgroundSize)
        return;

    m_backgroundSize = size;
    Launchpad *launchpad { GetLaunchpad() };
    const AKDesktopBackground &bg { launchpad->deskBackground() };
    m_background.setBackgroundColor(bg.color);
    m_background.setSizeMode(bg.fit);
    m_background.setImage(launchpad->backgroundImage(size));
}

void LaunchpadSurface::layoutChrome() noexcept
{
    const Metrics &m { m_m };
    m_search.layout().setPosition(YGEdgeLeft, std::round((m.width - SearchWidth) * 0.5f));
    m_search.layout().setPosition(YGEdgeTop, std::round(std::clamp(m.height * 0.065f, 28.f, 80.f)));
    m_dotsBox.layout().setPosition(YGEdgeTop, std::round(m.height - BottomRoom(m.height) + 14.f));

    m_folderScene.layout().setPosition(YGEdgeLeft, m.panel.x());
    m_folderScene.layout().setPosition(YGEdgeTop, m.panel.y());
    m_folderScene.layout().setWidth(m.panel.width());
    m_folderScene.layout().setHeight(m.panel.height());
    m_folderContent.layout().setPosition(YGEdgeLeft, 0.f);
    m_folderContent.layout().setWidth(m.panel.width());
    m_titleBox.layout().setPosition(YGEdgeTop, std::round(m.panel.y() - 52.f));
}

void LaunchpadSurface::layoutPages(bool jump) noexcept
{
    Model &model { GetLaunchpad()->model };
    m_pagesLayer.layout().setWidth(m_m.width * std::max<size_t>(1, model.pages.size()));

    while (m_pageScenes.size() < model.pages.size())
        m_pageScenes.emplace_back();

    syncPageScenes();

    // Views of items that are gone (the dragged one isn't in a page meanwhile)
    std::erase_if(m_views, [&](const auto &pair){
        size_t page, index;
        return !(m_drag.active && m_drag.item.get() == pair.first) && !model.find(pair.first, page, index);
    });

    for (size_t p = 0; p < model.pages.size(); p++)
    {
        const bool gap { m_drag.active && !m_drag.inFolder && m_drag.gapPage == p };

        for (size_t i = 0; i < model.pages[p].size(); i++)
        {
            const ItemRef &item { model.pages[p][i] };
            auto &view { m_views[item.get()] };
            bool created { false };

            if (!view)
            {
                view = std::make_unique<ItemView>(item, &m_pagesLayer);
                created = true;
            }
            else if (view->parent() == &m_dragLayer)
                continue; // Being dragged (kept in the model in some cases): placed when dropped

            // One doesn't fit while a place is kept for the dragged item: it waits in the next page
            size_t slot { i + (gap && i >= m_drag.gapIndex ? 1 : 0) };
            size_t page { p };

            if (slot >= Model::PageSize)
            {
                slot -= Model::PageSize;
                page++;
            }

            view->setMetrics(m_m.cell, m_m.icon);
            view->setTarget(slotPos(slot) + SkPoint::Make(page * m_m.width, 0.f), jump || created);
            view->targetPage = page < m_pageScenes.size() ? Int64(page) : -1;

            // In its page's scene right away if it's there already (or appears there). Otherwise
            // it travels over the pages, and enters the scene once there (see tick())
            if (jump || created || view->pos() == view->target())
                placeView(*view, view->targetPage);
            else if (view->scenePage != view->targetPage)
                placeView(*view, -1);
        }
    }

    // Pages that are gone (their views were placed elsewhere above, or are gone too)
    while (m_pageScenes.size() > std::max<size_t>(1, model.pages.size()))
    {
        for (auto &[item, view] : m_views)
            if (view->scenePage == Int64(m_pageScenes.size()) - 1)
                placeView(*view, -1);

        m_pageScenes.pop_back();
    }

    if (!jump)
        startTick();

    update();
}

void LaunchpadSurface::layoutFolder(bool jump) noexcept
{
    const bool gap { m_drag.active && m_drag.inFolder };

    for (size_t i = 0; i < m_folderViews.size(); i++)
    {
        m_folderViews[i]->setMetrics(m_m.cell, m_m.icon);
        m_folderViews[i]->setTarget(folderSlotPos(i + (gap && i >= m_drag.gapIndex ? 1 : 0)), jump);
    }

    m_folderScroll = std::clamp(m_folderScroll, 0.f, maxFolderScroll());
    m_folderContent.layout().setHeight(folderContentHeight());
    m_folderContent.layout().setPosition(YGEdgeTop, -std::round(m_folderScroll));

    if (!jump)
        startTick();

    update();
}

void LaunchpadSurface::layoutResults() noexcept
{
    for (size_t i = 0; i < m_resultViews.size(); i++)
    {
        m_resultViews[i]->setMetrics(m_m.cell, m_m.icon);
        m_resultViews[i]->setTarget(slotPos(i), true);
    }

    update();
}

void LaunchpadSurface::rebuildDots() noexcept
{
    const size_t pages { GetLaunchpad()->model.pages.size() };

    if (m_dots.size() != pages)
    {
        m_dots.resize(pages);

        for (auto &dot : m_dots)
        {
            if (dot)
                continue;

            dot = std::make_unique<AKRoundSolidColor>(SK_ColorWHITE, CZBorderRadius::Make(Int32(DotSize / 2)), &m_dotsBox);
            dot->setPassive();
            dot->layout().setWidth(DotSize);
            dot->layout().setHeight(DotSize);
        }
    }

    updateDots();
}

void LaunchpadSurface::updateDots() noexcept
{
    // A single page has no dots, searching neither
    const bool visible { m_dots.size() > 1 && !m_searching };

    for (size_t i = 0; i < m_dots.size(); i++)
    {
        m_dots[i]->setVisible(visible);
        m_dots[i]->setOpacity(Int64(i) == m_page ? 1.f : 0.35f); // And m_dotsBox's
    }
}

void LaunchpadSurface::suggestedSizeChanged()
{
    MLayerSurface::suggestedSizeChanged();
    updateMetrics();
    applyBackground();
    layoutChrome();
    layoutPages(true);
    layoutFolder(true);
    layoutResults();
    setPage(m_page, false);
}

void LaunchpadSurface::render() noexcept
{
    MLayerSurface::render();

    if (m_framesSinceMap < 2)
        m_framesSinceMap++;
}

/* ------------------------------------------- Pages ------------------------------------------- */

void LaunchpadSurface::setPage(Int64 page, bool animated) noexcept
{
    m_page = std::clamp<Int64>(page, 0, Int64(GetLaunchpad()->model.pages.size()) - 1);
    updateDots();

    if (animated)
        startTick();
    else
    {
        m_scroll = m_page * m_m.width;
        applyScroll();
        trimPageScenes();
    }

    update();
}

void LaunchpadSurface::applyScroll() noexcept
{
    m_pagesLayer.layout().setPosition(YGEdgeLeft, -std::round(m_scroll));
    update();
}

// In @p page's scene, or in none (-1: over the pages). Where it's shown doesn't change
void LaunchpadSurface::placeView(ItemView &view, Int64 page) noexcept
{
    if (page >= Int64(m_pageScenes.size()))
        page = -1;

    AKNode *parent { page < 0 ? static_cast<AKNode*>(&m_pagesLayer) : m_pageScenes[page].get() };

    if (view.parent() != parent)
        view.setParent(parent);

    view.setOrigin(SkPoint::Make(page < 0 ? 0.f : page * m_m.width, 0.f));
    view.scenePage = page;
}

// A scene per page, side by side
void LaunchpadSurface::syncPageScenes() noexcept
{
    for (size_t p = 0; p < m_pageScenes.size(); p++)
    {
        auto &scene { m_pageScenes[p] };

        if (!scene)
        {
            scene = std::make_unique<AKSubScene>(&m_pagesLayer);
            scene->setPassive();
            scene->layout().setPositionType(YGPositionTypeAbsolute);
            scene->layout().setPosition(YGEdgeTop, 0.f);
            scene->layout().setHeightPercent(100.f);
        }

        scene->layout().setPosition(YGEdgeLeft, std::round(p * m_m.width));
        scene->layout().setWidth(m_m.width);
    }

    for (auto &[item, view] : m_views)
        if (view->scenePage >= 0)
            view->setOrigin(SkPoint::Make(view->scenePage * m_m.width, 0.f));
}

// A page's picture is as large as the screen: those of the pages far from the current one are
// let go (a scene keeps its own until destroyed: they're made again, drawn when shown)
void LaunchpadSurface::trimPageScenes() noexcept
{
    bool trimmed { false };

    for (Int64 p = 0; p < Int64(m_pageScenes.size()); p++)
    {
        if (std::abs(p - m_page) <= 1 || !m_pageScenes[p] || !m_pageScenes[p]->surface())
            continue;

        m_pageScenes[p].reset();
        trimmed = true;
    }

    if (!trimmed)
        return;

    // Their views, without a parent meanwhile
    syncPageScenes();

    for (auto &[item, view] : m_views)
        if (view->scenePage >= 0 && view->parent() != m_pageScenes[view->scenePage].get())
            view->setParent(m_pageScenes[view->scenePage].get());
}

void LaunchpadSurface::startTick() noexcept
{
    if (m_tick.isRunning())
        return;

    m_lastTick = Clock::now();
    m_tick.reset();
    m_tick.start();
}

void LaunchpadSurface::tick() noexcept
{
    const auto now { Clock::now() };
    const double dt { std::min(0.05, std::chrono::duration<double>(now - m_lastTick).count()) };
    m_lastTick = now;
    const SkScalar k { SkScalar(1.0 - std::exp(-dt / MoveTime)) };
    bool busy { false };

    for (auto &[item, view] : m_views)
    {
        if (m_drag.active && m_drag.view == view.get())
            continue;

        if (view->step(k))
            busy = true;
        else if (view->scenePage != view->targetPage && view->parent() == &m_pagesLayer)
            placeView(*view, view->targetPage); // Got to its page
    }

    for (auto &view : m_folderViews)
        busy |= view->step(k);

    // The page settles
    if (!m_fingers)
    {
        const SkScalar target { m_page * m_m.width };

        if (m_scroll != target)
        {
            m_scroll = std::abs(target - m_scroll) < 0.5f ? target : m_scroll + (target - m_scroll) * SkScalar(1.0 - std::exp(-dt / 0.09));
            applyScroll();
            busy = true;

            if (m_scroll == target)
                trimPageScenes();
        }
    }

    // The group's panel
    if (m_folderT != m_folderTo)
    {
        const SkScalar kf { SkScalar(1.0 - std::exp(-dt / FolderTime)) };
        m_folderT = std::abs(m_folderTo - m_folderT) < 0.01f ? m_folderTo : m_folderT + (m_folderTo - m_folderT) * kf;

        if (m_folderT == 0.f && m_folderTo == 0.f)
        {
            m_folderViews.clear();
            m_folder.reset();
        }

        applyFolder();
        busy = true;
    }

    // Not the dragged item: it follows the pointer (and m_dragHold its waits) without a
    // frame each time, also while it's over another surface (e.g. the dock)
    update();

    if (!busy)
        m_tick.pause();
}

/* ------------------------------------------- Search ------------------------------------------- */

void LaunchpadSurface::searchChanged() noexcept
{
    // A result being dragged out is about to go
    if (m_drag.active && m_drag.result)
        drop();

    const std::string query { Apps::Lower(m_search.text()) };
    m_searching = query.find_first_not_of(' ') != std::string::npos;
    m_resultViews.clear();

    if (m_searching)
    {
        closeFolder(false);
        auto found { GetLaunchpad()->apps.search(query) };

        if (found.size() > Model::PageSize)
            found.resize(Model::PageSize);

        for (const AppInfo *app : found)
            m_resultViews.emplace_back(std::make_unique<ItemView>(app->id, &m_resultsLayer));
    }

    m_pagesLayer.setVisible(!m_searching);
    m_resultsLayer.setVisible(m_searching);
    layoutResults();
    updateDots();
}

/* ------------------------------------------- Groups ------------------------------------------- */

void LaunchpadSurface::openFolder(const ItemRef &folder) noexcept
{
    if (!folder || !folder->folder)
        return;

    m_folderViews.clear();
    m_folder = folder;
    m_folderScroll = 0.f;

    for (const auto &id : folder->apps)
        m_folderViews.emplace_back(std::make_unique<ItemView>(id, &m_folderContent));

    m_title.setText(folder->name);
    updateMetrics();
    layoutChrome();
    layoutFolder(true);
    m_folderTo = 1.f;
    applyFolder();
    startTick();
}

void LaunchpadSurface::closeFolder(bool animated) noexcept
{
    if (!m_folder)
        return;

    if (m_title.hasKeyboardFocus())
        m_search.editor.setKeyboardFocus(true);

    if (m_titleEdited)
    {
        m_titleEdited = false;
        GetLaunchpad()->model.save();
    }

    m_folderTo = 0.f;

    if (animated)
    {
        startTick();
        return;
    }

    m_folderT = 0.f;
    m_folderViews.clear();
    m_folder.reset();
    applyFolder();
}

/* ------------------------------------------- Input ------------------------------------------- */

ItemView *LaunchpadSurface::viewAt(SkPoint pos) noexcept
{
    // The icon and the name below it
    const auto hit { [](ItemView &view, SkPoint p){
        SkRect rect { view.iconRect() };
        rect.outset(8.f, 6.f);
        rect.fBottom += LabelRoom - 8.f;
        return rect.contains(p.x(), p.y());
    }};

    if (m_folder && m_folderTo > 0.f)
    {
        if (!m_m.panel.contains(pos.x(), pos.y()))
            return nullptr;

        const SkPoint local { pos - SkPoint::Make(m_m.panel.x(), m_m.panel.y() - m_folderScroll) };

        for (auto &view : m_folderViews)
            if (hit(*view, local))
                return view.get();

        return nullptr;
    }

    if (m_searching)
    {
        for (auto &view : m_resultViews)
            if (hit(*view, pos))
                return view.get();

        return nullptr;
    }

    const SkPoint local { pos + SkPoint::Make(m_scroll, 0.f) };
    const auto &pages { GetLaunchpad()->model.pages };

    if (m_page < Int64(pages.size()))
        for (const auto &item : pages[m_page])
            if (auto it { m_views.find(item.get()) }; it != m_views.end() && hit(*it->second, local))
                return it->second.get();

    return nullptr;
}

void LaunchpadSurface::activate(ItemView &view) noexcept
{
    if (view.item && view.item->folder)
        openFolder(view.item);
    else
    {
        // Its icon grows in place while fading out (like Desk's when opened), as everything hides
        const SkIRect origin { worldRect() };
        m_zoomFrom = SkRect::Make(view.iconWorldRect().makeOffset(-origin.x(), -origin.y()));
        m_zoom = std::make_unique<AKImageFrame>(this);
        m_zoom->setPassive();
        m_zoom->layout().setPositionType(YGPositionTypeAbsolute);
        m_zoom->setSizeMode(AKImageFrame::SizeMode::Contain);
        m_zoom->setImageProvider(GetLaunchpad()->iconProvider(view.appId));
        applyZoom(0.0);
        m_zoomAnim.pause();
        m_zoomAnim.reset();
        m_zoomAnim.start();
        GetLaunchpad()->launch(view.appId);
    }
}

void LaunchpadSurface::applyZoom(Float64 t) noexcept
{
    if (!m_zoom)
        return;

    const SkScalar e { SkScalar(CZEase::OutCubic(t)) };
    const SkScalar s { 1.f + (ZoomScale - 1.f) * e };
    const SkScalar w { m_zoomFrom.width() * s }, h { m_zoomFrom.height() * s };
    m_zoom->layout().setPosition(YGEdgeLeft, m_zoomFrom.centerX() - w * 0.5f);
    m_zoom->layout().setPosition(YGEdgeTop, m_zoomFrom.centerY() - h * 0.5f);
    m_zoom->layout().setWidth(w);
    m_zoom->layout().setHeight(h);
    const SkScalar left { SkScalar(1.0 - t) };
    m_zoom->setOpacity(left * left);
    update();
}

void LaunchpadSurface::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    MLayerSurface::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || !m_shown)
        return;

    const SkPoint pos { pointer() };
    const SkPoint world { AKApp::Get()->pointer().pos() };
    const bool onSearch { SkRect::Make(m_search.worldRect()).contains(world.x(), world.y()) };
    const bool onTitle { m_folder && SkRect::Make(m_title.worldRect()).makeOutset(12.f, 6.f).contains(world.x(), world.y()) };

    if (e.pressed)
    {
        m_pressed = !onSearch && !onTitle;
        m_press = std::static_pointer_cast<CZPointerButtonEvent>(e.copy());
        m_pressPos = pos;
        m_pressedView = m_pressed ? viewAt(pos) : nullptr;
    }
    else if (m_drag.active)
    {
        drop();
        m_pressed = false;
        m_pressedView = nullptr;
    }
    else if (m_mouseSwipe)
    {
        // The pages were dragged: they settle (nothing is clicked, it doesn't hide)
        m_pressed = false;
        m_pressedView = nullptr;
        endMouseSwipe();
    }
    else if (m_pressed)
    {
        ItemView *pressed { m_pressedView };
        m_pressed = false;
        m_pressedView = nullptr;

        if (pressed)
        {
            if (viewAt(pos) == pressed)
                activate(*pressed);
        }
        else if (m_folder && m_folderTo > 0.f)
        {
            if (!m_m.panel.contains(pos.x(), pos.y()))
                closeFolder();
        }
        else
        {
            // A dot: its page. Elsewhere: nothing to open, it hides
            for (size_t i = 0; i < m_dots.size(); i++)
                if (m_dots[i]->visible() && SkRect::Make(m_dots[i]->worldRect()).makeOutset(DotGap * 0.5f, 10.f).contains(world.x(), world.y()))
                {
                    setPage(Int64(i));
                    return;
                }

            GetLaunchpad()->hide();
            return;
        }
    }

    // A press outside a text field takes its focus: typing keeps searching
    if (!onTitle && !m_title.hasKeyboardFocus())
        m_search.editor.setKeyboardFocus(true);
    else if (!onTitle && !e.pressed)
        m_search.editor.setKeyboardFocus(true);
}

void LaunchpadSurface::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    MLayerSurface::pointerMoveEvent(e);

    if (m_drag.active)
    {
        updateDrag();
        return;
    }

    if (m_mouseSwipe)
    {
        moveMouseSwipe();
        return;
    }

    if (!m_pressed || !m_shown)
        return;

    const SkPoint moved { pointer() - m_pressPos };

    // A search result: dragged out only (e.g. to the dock)
    if (m_searching)
    {
        if (m_pressedView && (std::abs(moved.x()) > DragThreshold || std::abs(moved.y()) > DragThreshold))
            startResultDrag(*m_pressedView);

        return;
    }

    if (m_pressedView)
    {
        if (std::abs(moved.x()) > DragThreshold || std::abs(moved.y()) > DragThreshold)
            startDrag(*m_pressedView);

        return;
    }

    // From where there's no app (and no group open): dragging sideways moves the pages
    if ((m_folder && m_folderTo > 0.f) || m_fingers || GetLaunchpad()->model.pages.size() < 2)
        return;

    if (std::abs(moved.x()) > DragThreshold && std::abs(moved.x()) >= std::abs(moved.y()))
    {
        m_mouseSwipe = true;
        m_fingers = true; // The page doesn't settle meanwhile (see tick())
        m_mouseSwipeFrom = m_scroll;
        m_mouseSwipeVel = 0.f;
        m_mouseSwipeLastX = pointer().x();
        m_mouseSwipeLast = Clock::now();
        moveMouseSwipe();
    }
}

void LaunchpadSurface::moveMouseSwipe() noexcept
{
    const SkScalar x { pointer().x() };
    const auto now { Clock::now() };
    const SkScalar dtMs { SkScalar(std::chrono::duration<double, std::milli>(now - m_mouseSwipeLast).count()) };

    // The speed, smoothed over the latest moves (a pause restarts it)
    if (dtMs > 0.5f)
    {
        const SkScalar instant { (m_mouseSwipeLastX - x) / dtMs };
        m_mouseSwipeVel = dtMs < 80.f ? m_mouseSwipeVel * 0.4f + instant * 0.6f : instant;
        m_mouseSwipeLastX = x;
        m_mouseSwipeLast = now;
    }

    // The pages follow the pointer; past the first and last ones they resist
    const SkScalar min { 0.f }, max { SkScalar(Int64(GetLaunchpad()->model.pages.size()) - 1) * m_m.width };
    SkScalar scroll { m_mouseSwipeFrom - (x - m_pressPos.x()) };

    if (scroll < min)
        scroll = min - std::min((min - scroll) * 0.35f, m_m.width * 0.25f);
    else if (scroll > max)
        scroll = max + std::min((scroll - max) * 0.35f, m_m.width * 0.25f);

    m_scroll = scroll;
    applyScroll();
}

void LaunchpadSurface::endMouseSwipe() noexcept
{
    m_mouseSwipe = false;
    m_fingers = false;

    // Let go after resting: no flick
    if (MsSince(m_mouseSwipeLast) > 80)
        m_mouseSwipeVel = 0.f;

    // A flick goes on to the next page that way; else the page the pointer left showing the most of
    const SkScalar pageWidth { std::max(1.f, m_m.width) };
    const Int64 from { Int64(std::round(m_mouseSwipeFrom / pageWidth)) };
    Int64 page { Int64(std::round(m_scroll / pageWidth)) };

    if (std::abs(m_mouseSwipeVel) > FlickSpeed)
        page = from + (m_mouseSwipeVel > 0.f ? 1 : -1);

    setPage(page);
}

void LaunchpadSurface::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    MLayerSurface::pointerScrollEvent(e);

    if (!m_shown)
        return;

    const SkPoint pos { pointer() };

    // The group's apps
    if (m_folder && m_folderTo > 0.f)
    {
        if (e.hasY && m_m.panel.contains(pos.x(), pos.y()))
        {
            const SkScalar speed { e.source == CZPointerScrollEvent::Finger || e.source == CZPointerScrollEvent::Continuous ? 1.5f : 6.f };
            m_folderScroll = std::clamp(m_folderScroll + e.axes.y() * speed, 0.f, maxFolderScroll());
            m_folderContent.layout().setPosition(YGEdgeTop, -std::round(m_folderScroll));
            update();
        }

        return;
    }

    if (m_searching || m_drag.active)
        return;

    const Int64 last { Int64(GetLaunchpad()->model.pages.size()) - 1 };

    // Two fingers: the pages follow them, then settle (see m_fingersEnd)
    if (e.source == CZPointerScrollEvent::Finger || e.source == CZPointerScrollEvent::Continuous)
    {
        if (!e.hasX)
            return;

        if (e.axes.x() == 0.f)
        {
            // Lifted
            if (m_fingers)
            {
                m_fingersEnd.stop();
                m_fingersEnd.callback()(&m_fingersEnd);
            }

            return;
        }

        if (!m_fingers)
        {
            m_fingers = true;
            m_fingersFrom = m_page * m_m.width;
        }

        // Past the first and last pages it resists
        const SkScalar min { 0.f }, max { last * m_m.width };
        SkScalar delta { e.axes.x() * 2.2f };

        if (m_scroll < min || m_scroll > max)
            delta *= 0.35f;

        m_scroll = std::clamp(m_scroll + delta, min - m_m.width * 0.25f, max + m_m.width * 0.25f);
        applyScroll();
        m_fingersEnd.start(FingersEndMs);
        return;
    }

    // The wheel: a page per step
    const SkScalar amount { e.hasY && e.axes.y() != 0.f ? e.axes.y() : e.axes.x() };

    if (amount == 0.f || MsSince(m_lastWheel) < WheelMs)
        return;

    m_lastWheel = Clock::now();
    setPage(m_page + (amount > 0.f ? 1 : -1));
}

bool LaunchpadSurface::handleKey(const CZKeyboardKeyEvent &e, bool fromTitle) noexcept
{
    if (!e.isPressed || !m_shown)
        return false;

    // Once per event (it reaches the surface from the search field's filter and as its parent)
    const bool repeated { e.us == m_lastKeyUs && e.code == m_lastKeyCode };
    m_lastKeyUs = e.us;
    m_lastKeyCode = e.code;

    const bool empty { m_search.text().empty() };
    const bool ctrl { CZKeymap::CtrlHeld() };

    switch (e.code)
    {
    case KEY_ESC:
        if (repeated)
            return true;

        if (m_drag.active)
            drop();
        else if (m_folder && m_folderTo > 0.f)
            closeFolder();
        else if (!empty)
            m_search.clear();
        else
            GetLaunchpad()->hide();

        return true;
    case KEY_ENTER:
    case KEY_KPENTER:
        if (fromTitle)
            return false;

        if (!repeated && m_searching && !m_resultViews.empty())
            GetLaunchpad()->launch(m_resultViews.front()->appId);

        return true;
    case KEY_PAGEUP:
    case KEY_PAGEDOWN:
        if (!repeated && !m_searching && !m_folder)
            setPage(m_page + (e.code == KEY_PAGEDOWN ? 1 : -1));

        return true;
    case KEY_LEFT:
    case KEY_RIGHT:
        // The arrows move the caret while there's text
        if (fromTitle || (!ctrl && !empty) || m_searching || m_folder)
            return false;

        if (!repeated)
            setPage(m_page + (e.code == KEY_RIGHT ? 1 : -1));

        return true;
    default:
        return false;
    }
}

bool LaunchpadSurface::eventFilter(const CZEvent &event, CZObject &target) noexcept
{
    if (&target == &m_search.editor && event.type() == CZEvent::Type::KeyboardKey &&
        handleKey(static_cast<const CZKeyboardKeyEvent&>(event), false))
        return true;

    return MLayerSurface::eventFilter(event, target);
}

void LaunchpadSurface::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    MLayerSurface::keyboardKeyEvent(e);
    handleKey(e, m_title.hasKeyboardFocus());
}

/* -------------------------------------------- Drag -------------------------------------------- */

void LaunchpadSurface::startDrag(ItemView &view) noexcept
{
    Launchpad *launchpad { GetLaunchpad() };
    Model &model { launchpad->model };
    const SkPoint pos { pointer() };
    m_drag = {};

    if (m_folder && m_folderTo > 0.f)
    {
        // One of the group's apps
        const auto it { std::find_if(m_folderViews.begin(), m_folderViews.end(), [&view](const auto &v){ return v.get() == &view; }) };

        if (it == m_folderViews.end())
            return;

        const size_t index { size_t(it - m_folderViews.begin()) };
        const SkPoint corner { view.pos() + SkPoint::Make(m_m.panel.x(), m_m.panel.y() - m_folderScroll) };
        m_drag.inFolder = true;
        m_drag.gapIndex = index;
        m_drag.item = std::make_shared<Item>();
        m_drag.item->appId = view.appId;
        m_drag.owned = std::move(*it);
        m_drag.view = m_drag.owned.get();
        m_folderViews.erase(it);
        m_folder->apps.erase(m_folder->apps.begin() + index);
        m_drag.grab = pos - corner;
    }
    else
    {
        size_t page, index;

        if (!view.item || !model.find(view.item.get(), page, index))
            return;

        const SkPoint corner { view.pos() - SkPoint::Make(m_scroll, 0.f) };
        m_drag.item = view.item;
        m_drag.view = &view;
        m_drag.gapPage = page;
        m_drag.gapIndex = index;
        m_drag.hasHome = true;
        m_drag.homePage = page;
        m_drag.homeIndex = index;
        model.pages[page].erase(model.pages[page].begin() + index);
        m_drag.grab = pos - corner;
    }

    const SkIRect iconRect { view.iconWorldRect() };
    m_drag.active = true;
    m_pressedView = nullptr;
    m_drag.view->setParent(&m_dragLayer);
    m_drag.view->setOrigin({});
    m_drag.view->scenePage = m_drag.view->targetPage = -1;
    m_drag.view->setIconScale(DragScale);
    m_drag.view->setLabelShown(false);
    m_drag.view->setTarget(pos - m_drag.grab, true);
    startTick();

    if (!m_drag.item->folder)
        startDND(iconRect);
}

void LaunchpadSurface::startResultDrag(ItemView &view) noexcept
{
    m_drag = {};
    m_drag.active = true;
    m_drag.result = true;
    m_drag.item = std::make_shared<Item>();
    m_drag.item->appId = view.appId;
    m_drag.view = &view;
    m_pressedView = nullptr;
    startDND(view.iconWorldRect());

    // Nothing to do without a session (e.g. no desktop file): it stays a press
    if (!m_drag.dnd)
        m_drag = {};
}

void LaunchpadSurface::startDND(const SkIRect &iconRect) noexcept
{
    Launchpad *launchpad { GetLaunchpad() };
    const std::string appId { m_drag.item->appId };
    const auto entry { launchpad->xdgkit ? launchpad->xdgkit->desktopEntry(appId) : nullptr };

    if (!m_press || !entry)
        return;

    if (!m_dnd)
    {
        m_dnd = std::make_unique<MDND>();
        m_dndIcon = std::make_unique<AKImageFrame>(m_dnd.get());
        m_dndIcon->setSizeMode(AKImageFrame::SizeMode::Contain);
        m_dndIcon->layout().setPositionType(YGPositionTypeAbsolute);
        m_dndIcon->layout().setPosition(YGEdgeLeft, 0.f);
        m_dndIcon->layout().setPosition(YGEdgeTop, 0.f);

        // Once its icon is about to be on screen the view hides: never a frame without it
        m_dnd->onWillMap.subscribe(this, [this]{
            if (m_drag.active && m_drag.dnd)
            {
                m_drag.dndShown = true;
                m_drag.view->setViewOpacity(0.f);
                update();
            }
        });
        m_dnd->onFinished.subscribe(this, [this]{ dndEnded(true); });
        m_dnd->onCancelled.subscribe(this, [this]{ dndEnded(false); });
        m_dnd->onSend = [this](const std::string &mimeType, Int32 fd){
            if (mimeType != "text/uri-list" || !m_drag.active || !m_drag.item)
                return;

            Launchpad *launchpad { GetLaunchpad() };
            const auto entry { launchpad->xdgkit ? launchpad->xdgkit->desktopEntry(m_drag.item->appId) : nullptr };

            if (!entry)
                return;

            const std::string uri { "file://" + entry->path.string() + "\r\n" };
            [[maybe_unused]] const auto written { write(fd, uri.data(), uri.size()) };
        };
    }

    // The icon as it's shown dragged (larger, around its center), grabbed where the pointer is
    const Int32 size { Int32(std::lround(m_m.icon * DragScale)) };
    const SkIPoint corner { iconRect.x() + (iconRect.width() - size) / 2, iconRect.y() + (iconRect.height() - size) / 2 };
    const SkPoint world { AKApp::Get()->pointer().pos() };
    m_dndIcon->setImageProvider(launchpad->iconProvider(appId));
    m_dndIcon->layout().setWidth(size);
    m_dndIcon->layout().setHeight(size);
    m_dnd->layout().setWidth(size);
    m_dnd->layout().setHeight(size);
    m_dnd->setHotspot(SkIPoint::Make(std::clamp(Int32(world.x()) - corner.x(), 0, size), std::clamp(Int32(world.y()) - corner.y(), 0, size)));

    if (!m_dnd->start(*this, *m_press, { AppMimeType, "text/uri-list" }, CZBitset<MDNDOffer::Action>(MDNDOffer::Move | MDNDOffer::Copy)))
        return;

    // From now on the surface gets the drag's events, not the pointer's
    m_drag.dnd = true;
    m_dndPos = world;
    m_dndInside = true;
    m_pressed = false;
}

void LaunchpadSurface::dndMoved(MDNDOffer &offer, const SkPoint &pos) noexcept
{
    // Only its own drags (not search results: they go nowhere here)
    if (!m_drag.active || !m_drag.dnd || m_drag.result || !offer.hasMimeType(AppMimeType))
    {
        offer.accept("");
        return;
    }

    offer.accept(AppMimeType);
    offer.setActions(MDNDOffer::Move, MDNDOffer::Move);
    m_dndPos = pos;
    m_dndInside = true;
    updateDrag();
}

void LaunchpadSurface::dndEnded(bool taken) noexcept
{
    // Dropped here: placed already (see onDNDDrop)
    if (!m_drag.active || !m_drag.dnd)
        return;

    // A search result: shown again where it is
    if (m_drag.result)
    {
        drop();
        return;
    }

    // Dropped elsewhere (e.g. pinned to the dock), or nowhere: it stays where it was
    m_drag.dnd = false;
    m_dndInside = false;
    setOver(nullptr);
    m_drag.view->setViewOpacity(1.f);

    if (m_drag.hasHome && !m_drag.inFolder)
    {
        m_drag.gapPage = m_drag.homePage;
        m_drag.gapIndex = m_drag.homeIndex;
    }

    drop();

    // Taken: it's just there again. Else it goes back from where it was let go
    if (taken)
    {
        layoutPages(true);
        layoutFolder(true);
    }
}

void LaunchpadSurface::setOver(Item *item) noexcept
{
    if (m_drag.over == item)
        return;

    if (m_drag.over)
        if (auto it { m_views.find(m_drag.over) }; it != m_views.end())
        {
            it->second->setTileShown(false);
            it->second->setIconScale(1.f);
        }

    m_drag.over = item;
    m_drag.overSince = Clock::now();
    m_drag.group = false;
}

void LaunchpadSurface::leaveFolderDrag() noexcept
{
    Model &model { GetLaunchpad()->model };

    // A page item from now on, with its own view
    const SkPoint pos { m_drag.view->pos() };
    auto view { std::make_unique<ItemView>(m_drag.item, &m_dragLayer) };
    view->setMetrics(m_m.cell, m_m.icon);
    view->setIconScale(DragScale);
    view->setLabelShown(false);
    view->setTarget(pos, true);
    m_drag.view = view.get();
    m_views[m_drag.item.get()] = std::move(view);
    m_drag.owned.reset();
    m_drag.inFolder = false;
    m_drag.gapPage = size_t(m_page);
    m_drag.gapIndex = model.pages[m_drag.gapPage].size();

    // The group it left: its icon without the app, gone if it was the last one
    const ItemRef folder { m_folder };
    closeFolder();

    if (folder)
    {
        if (folder->apps.empty())
            model.normalize();
        else if (auto it { m_views.find(folder.get()) }; it != m_views.end())
            it->second->refresh();
    }

    m_drag.gapPage = std::min(m_drag.gapPage, model.pages.size() - 1);
    m_drag.gapIndex = std::min(m_drag.gapIndex, model.pages[m_drag.gapPage].size());
    m_page = std::min<Int64>(m_page, Int64(model.pages.size()) - 1);
    rebuildDots();
    layoutPages(false);
}

void LaunchpadSurface::updateDrag() noexcept
{
    if (!m_drag.active || m_drag.result || (m_drag.dnd && !m_dndInside))
    {
        m_dragHold.stop();
        return;
    }

    // Looked at again while it stays (a few times per edge or group wait, not every frame)
    m_dragHold.start(40);

    Model &model { GetLaunchpad()->model };
    const SkPoint pos { pointer() };
    const SkPoint before { m_drag.view->pos() };
    m_drag.view->setTarget(pos - m_drag.grab, true);

    if (m_drag.dnd && m_drag.dndShown)
        m_drag.view->setViewOpacity(0.f); // Also the view made when leaving a group

    if (m_drag.view->pos() != before)
        update();

    if (m_drag.inFolder)
    {
        // Out of the panel: back to the page
        if (!m_m.panel.makeOutset(12.f, 12.f).contains(pos.x(), pos.y()))
        {
            leaveFolderDrag();
            return;
        }

        const SkPoint local { pos - SkPoint::Make(m_m.panel.x() + m_m.panelPad, m_m.panel.y() + m_m.panelPad - m_folderScroll) };
        const SkScalar rowHeight { m_m.cell.height() + m_m.panelPad * 0.5f };
        const Int64 column { std::clamp<Int64>(Int64(std::floor(local.x() / m_m.slot.width() + 0.5f)), 0, Int64(m_m.folderColumns)) };
        const Int64 row { std::max<Int64>(0, Int64(std::floor(local.y() / rowHeight))) };
        const size_t index { std::min(size_t(row) * m_m.folderColumns + size_t(std::min<Int64>(column, Int64(m_m.folderColumns))), m_folderViews.size()) };

        if (index != m_drag.gapIndex)
        {
            m_drag.gapIndex = index;
            layoutFolder(false);
        }

        return;
    }

    // At an edge for a while: the page there (a new one after the last)
    const int edge { pos.x() < EdgeWidth ? -1 : pos.x() > m_m.width - EdgeWidth ? 1 : 0 };

    if (edge != m_drag.edge)
    {
        m_drag.edge = edge;
        m_drag.edgeSince = Clock::now();
    }
    else if (edge != 0 && MsSince(m_drag.edgeSince) >= EdgeMs)
    {
        m_drag.edgeSince = Clock::now();
        Int64 page { m_page + edge };

        if (page == Int64(model.pages.size()) && !model.pages.back().empty())
            model.pages.emplace_back();

        if (page >= 0 && page < Int64(model.pages.size()))
        {
            setOver(nullptr);
            m_drag.gapPage = size_t(page);
            m_drag.gapIndex = model.pages[page].size();
            rebuildDots();
            setPage(page);
            layoutPages(false);
        }

        return;
    }

    if (edge != 0 || m_fingers || std::abs(m_scroll - m_page * m_m.width) > 1.f)
    {
        setOver(nullptr);
        return;
    }

    // The place under the dragged icon's center (where it would go), not the pointer's: it can
    // be grabbed anywhere
    auto &page { model.pages[size_t(m_page)] };
    const SkRect dragged { m_drag.view->iconRect() };
    const SkPoint probe { dragged.centerX(), dragged.centerY() };
    const SkPoint local { probe - m_m.grid };
    const Int64 column { std::clamp<Int64>(Int64(std::floor(local.x() / m_m.slot.width())), 0, Model::Columns - 1) };
    const Int64 row { std::clamp<Int64>(Int64(std::floor(local.y() / m_m.slot.height())), 0, Model::Rows - 1) };
    const size_t slot { size_t(row) * Model::Columns + size_t(column) };
    const bool gapHere { m_drag.gapPage == size_t(m_page) };
    const size_t gap { gapHere ? m_drag.gapIndex : page.size() };

    // Passing by doesn't move the others: only once it stays over a place
    if (slot != m_drag.slot)
    {
        m_drag.slot = slot;
        m_drag.slotSince = Clock::now();
    }

    // Over the place kept for it: nothing moves
    if (gapHere && slot == gap)
    {
        setOver(nullptr);
        m_drag.slotSince = Clock::now();
        return;
    }

    // The item there (the places after the gap show the item before)
    Item *there {};
    const size_t thereIndex { gapHere && slot > gap ? slot - 1 : slot };

    if (thereIndex < page.size())
        there = page[thereIndex].get();

    // Over its icon: held there, they're grouped (apps only), and nothing moves meanwhile (the
    // group stays where it's aimed at). Beside it: it takes that place
    const SkPoint center { slotPos(slot) + SkPoint::Make(m_m.slot.width() * 0.5f, m_m.icon * 0.5f) };
    const SkScalar zone { m_m.icon * (there && there == m_drag.over ? KeepOverZone : OverZone) };
    const bool overIcon { there && !m_drag.item->folder && std::abs(probe.x() - center.x()) < zone && std::abs(probe.y() - center.y()) < zone };

    if (overIcon)
    {
        setOver(there);

        if (!m_drag.group && MsSince(m_drag.overSince) >= GroupMs)
        {
            m_drag.group = true;

            if (auto it { m_views.find(there) }; it != m_views.end())
            {
                if (there->folder)
                    it->second->setIconScale(1.12f);
                else
                    it->second->setTileShown(true);
            }
        }

        return;
    }

    // Just left an icon: the wait for making room starts now (passing over items moves nothing)
    if (m_drag.over)
        m_drag.slotSince = Clock::now();

    setOver(nullptr);

    // It takes the place under it: the item there moves to where the gap was (towards
    // the end if the gap was before it, towards the start otherwise), so the place it's dragged
    // over is always the one it gets. Past the last item: the end.
    const size_t index { there ? std::min(slot, page.size()) : page.size() };

    if (MsSince(m_drag.slotSince) < ReflowMs)
        return;

    if (!gapHere || index != m_drag.gapIndex)
    {
        m_drag.gapPage = size_t(m_page);
        m_drag.gapIndex = index;
        layoutPages(false);
    }
}

void LaunchpadSurface::drop() noexcept
{
    if (!m_drag.active)
        return;

    Launchpad *launchpad { GetLaunchpad() };
    Model &model { launchpad->model };
    Drag drag { std::move(m_drag) };
    m_drag = {};
    m_dragHold.stop();

    // Still being dragged (e.g. hidden meanwhile): the session ends
    if (drag.dnd)
    {
        drag.view->setViewOpacity(1.f);

        if (m_dnd && m_dnd->dragging())
            m_dnd->cancel();
    }

    // A search result: nothing moved
    if (drag.result)
    {
        drag.view->setViewOpacity(1.f);
        update();
        return;
    }

    if (drag.inFolder && m_folder)
    {
        // Back among the group's apps, where it was dropped
        const size_t index { std::min(drag.gapIndex, m_folder->apps.size()) };
        const SkPoint pos { drag.view->pos() - SkPoint::Make(m_m.panel.x(), m_m.panel.y() - m_folderScroll) };
        m_folder->apps.insert(m_folder->apps.begin() + index, drag.item->appId);
        drag.owned->setParent(&m_folderContent);
        drag.owned->setIconScale(1.f);
        drag.owned->setLabelShown(true);
        drag.owned->setTarget(pos, true);
        m_folderViews.insert(m_folderViews.begin() + index, std::move(drag.owned));
        layoutFolder(false);

        if (auto it { m_views.find(m_folder.get()) }; it != m_views.end())
            it->second->refresh();
    }
    else if (drag.group && drag.over && !drag.item->folder)
    {
        // Into the group it was held over, or a new one with the app there
        size_t page, index;

        if (model.find(drag.over, page, index))
        {
            Item &target { *model.pages[page][index] };

            if (!target.folder)
            {
                const AppInfo *app { launchpad->apps.find(target.appId) };
                target.folder = true;
                target.name = app && app->category != "Other" ? Apps::CategoryName(app->category) : "Group";
                target.apps = { target.appId };
                target.appId.clear();
            }

            target.apps.emplace_back(drag.item->appId);

            if (auto it { m_views.find(drag.over) }; it != m_views.end())
            {
                it->second->appId.clear();
                it->second->setTileShown(false);
                it->second->setIconScale(1.f);
                it->second->refresh();
            }
        }

        m_views.erase(drag.item.get());
    }
    else
    {
        // In the place kept for it
        drag.gapPage = std::min(drag.gapPage, model.pages.size() - 1);
        auto &page { model.pages[drag.gapPage] };
        page.insert(page.begin() + std::min(drag.gapIndex, page.size()), drag.item);

        if (auto it { m_views.find(drag.item.get()) }; it != m_views.end())
        {
            ItemView &view { *it->second };
            const SkPoint pos { view.pos() + SkPoint::Make(m_scroll, 0.f) };
            placeView(view, -1);
            view.setIconScale(1.f);
            view.setLabelShown(true);
            view.setTarget(pos, true);
        }

        if (drag.over)
            if (auto it { m_views.find(drag.over) }; it != m_views.end())
            {
                it->second->setTileShown(false);
                it->second->setIconScale(1.f);
            }
    }

    model.normalize();
    model.save();
    m_page = std::min<Int64>(m_page, Int64(model.pages.size()) - 1);
    rebuildDots();
    layoutPages(false);
    setPage(m_page);
}
