#ifndef LAUNCHPADSURFACE_H
#define LAUNCHPADSURFACE_H

#include <Nodes/ItemView.h>
#include <Nodes/ZoomScene.h>
#include <CZ/Marco/Roles/MLayerSurface.h>
#include <CZ/Marco/Roles/MDND.h>
#include <CZ/AK/Nodes/AKImageFrame.h>
#include <CZ/AK/Nodes/AKBlurImage.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKCoreTextEditor.h>
#include <CZ/AK/Nodes/AKRoundSolidColor.h>
#include <CZ/AK/Nodes/AKSearchField.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKSubScene.h>
#include <CZ/Core/CZLinearAnimation.h>
#include <CZ/Core/CZTimer.h>
#include <chrono>
#include <memory>
#include <unordered_map>
#include <vector>

/**
 * @brief Launchpad's window: a layer surface covering the screen (overlay layer, keyboard
 *        exclusive) while shown.
 *
 * From back to front: Desk's picture, blurred here (the compositor's blur isn't used: what's
 * behind is the desktop's windows), a dim, the pages of apps and groups (Model::Columns x
 * Model::Rows each), the search field at the top, the page dots at the bottom, and the open
 * group's panel.
 *
 * - Each page is a scene of its own (an AKSubScene): its apps are drawn once into its picture,
 *   and changing page only moves the pictures. An item on its way to another page isn't in any
 *   (it would be cut off at the page's edge) until it gets there. Only the current page and the
 *   ones next to it keep their picture.
 * - Showing fades everything in (the picture already blurred), the apps coming from larger than the
 *   screen to their size (see ZoomScene). Hiding is the inverse.
 * - Pages: two finger horizontal scrolling (they follow the fingers), the wheel, Ctrl + Left /
 *   Right, Page Up / Down, the arrows while the search field is empty, or the dots.
 * - Typing searches: the matching apps replace the pages. Enter opens the first one.
 * - Clicking an app opens it, a group shows its apps in a panel (its name, above, can be edited).
 * - Dragging an item moves it: the others make room. Held over an app or a group for a moment,
 *   it's added to the group (or one is made with both). Held at the screen's left or right edge,
 *   the page changes. Dragged out of a group's panel, it goes back to the page.
 * - An app is dragged as a real drag & drop (its desktop file, `text/uri-list`): it can be dropped
 *   on other clients, e.g. Shelf's dock pins it. Here it's still moved as described above (the
 *   surface follows the drag instead of the pointer). Dropped elsewhere, it stays where it was.
 *   Search results are dragged the same way, only to other clients (they aren't moved here).
 * - Escape closes the group, then clears the search, then hides. Clicking outside the apps hides too.
 */
class LaunchpadSurface final : public MLayerSurface
{
public:
    /// The size (in points) of the grid's icons when it's @p size points (the whole screen it shows on).
    static SkScalar IconSize(SkISize size) noexcept;

    static constexpr UInt32 ShowMs { 380 };
    static constexpr UInt32 HideMs { 260 };

    LaunchpadSurface() noexcept;
    ~LaunchpadSurface() noexcept;

    /// Fades in on @p screen (nullptr: the compositor chooses).
    void show(MScreen *screen) noexcept;

    /// Fades out.
    void hide() noexcept;

    /// Shown or showing (false while fading out).
    bool shown() const noexcept { return m_shown; }

protected:
    void render() noexcept override;
    void suggestedSizeChanged() override;
    void pointerButtonEvent(const CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZPointerMoveEvent &e) override;
    void pointerScrollEvent(const CZPointerScrollEvent &e) override;
    void keyboardKeyEvent(const CZKeyboardKeyEvent &e) override;
    bool eventFilter(const CZEvent &event, CZObject &target) noexcept override;

private:
    using Clock = std::chrono::steady_clock;

    // Where things go, for the surface's size
    struct Metrics
    {
        SkScalar width { 0.f }, height { 0.f };
        SkPoint grid {};        // The pages' grid: its top left corner
        SkSize slot {};         // A place in it
        SkSize cell {};         // A view (icon and name), centered in its slot
        SkScalar icon { 0.f };
        size_t folderColumns { 5 };
        SkRect panel {};        // The open group's panel
        SkScalar panelPad { 0.f };
    };

    // An item being dragged
    struct Drag
    {
        bool active { false };
        bool dnd { false };                 // A drag & drop session carries it (see startDND())
        bool dndShown { false };            // Its icon is on screen: the view is hidden
        bool result { false };              // A search result: only dragged out, to other clients (see startResultDrag())
        bool hasHome { false };             // It was a page's item: where (it goes back if dropped elsewhere)
        size_t homePage { 0 }, homeIndex { 0 };
        bool inFolder { false };            // Over its group's panel: placed among its apps
        ItemRef item;                       // Not in the model meanwhile
        ItemView *view {};
        std::unique_ptr<ItemView> owned;    // The view, while it's a group's app (not a page item's)
        SkPoint grab {};                    // From the view's corner to the pointer
        size_t gapPage { 0 }, gapIndex { 0 }; // The place kept for it
        size_t slot { size_t(-1) };         // The place it's over, and since when
        Clock::time_point slotSince {};
        Item *over {};                      // The item it's held over
        Clock::time_point overSince {};
        bool group { false };               // Held long enough: dropping it adds it to `over`
        int edge { 0 };                     // At the left (-1) or right (1) edge
        Clock::time_point edgeSince {};
    };

    // Layout
    void updateMetrics() noexcept;
    void applyBackground() noexcept;
    void layoutChrome() noexcept;
    void layoutPages(bool jump) noexcept;
    void layoutFolder(bool jump) noexcept;
    void layoutResults() noexcept;
    void rebuildDots() noexcept;
    void updateDots() noexcept;
    SkPoint slotPos(size_t slot) const noexcept;        // In a page
    SkPoint folderSlotPos(size_t slot) const noexcept;  // In the group's content
    SkScalar folderContentHeight() const noexcept;
    SkScalar maxFolderScroll() const noexcept;
    SkPoint pointer() const noexcept;                   // In the surface

    // State
    void applyShow() noexcept;
    void animateShow(SkScalar to, UInt32 ms) noexcept;
    void setPage(Int64 page, bool animated = true) noexcept;
    void applyScroll() noexcept;
    void placeView(ItemView &view, Int64 page) noexcept;
    void syncPageScenes() noexcept;
    void trimPageScenes() noexcept;
    void startTick() noexcept;
    void tick() noexcept;
    void searchChanged() noexcept;
    void openFolder(const ItemRef &folder) noexcept;
    void closeFolder(bool animated = true) noexcept;
    void applyFolder() noexcept;
    bool handleKey(const CZKeyboardKeyEvent &e, bool fromTitle) noexcept;
    void activate(ItemView &view) noexcept;
    void applyZoom(Float64 t) noexcept;
    ItemView *viewAt(SkPoint pos) noexcept;

    // Drag
    void startDrag(ItemView &view) noexcept;
    void startResultDrag(ItemView &view) noexcept;
    void startDND(const SkIRect &iconRect) noexcept;
    void dndMoved(MDNDOffer &offer, const SkPoint &pos) noexcept;
    void dndEnded(bool taken) noexcept;
    void updateDrag() noexcept;
    void leaveFolderDrag() noexcept;
    void setOver(Item *item) noexcept;
    void drop() noexcept;

    AKBlurImage m_background { nullptr, this };
    AKSolidColor m_dim { CZAdaptiveColor(0xFF000000), this };
    ZoomScene m_pagesScene { this };
    AKContainer m_pagesLayer { YGFlexDirectionRow, false, &m_pagesScene };
    AKContainer m_resultsLayer { YGFlexDirectionRow, false, &m_pagesScene };
    AKSearchField m_search { "Search", this };
    AKContainer m_dotsBox { YGFlexDirectionRow, false, this };
    std::vector<std::unique_ptr<AKRoundSolidColor>> m_dots;
    ZoomScene m_folderScene { this };
    AKRoundSolidColor m_folderPanel { 0x33FFFFFF, CZBorderRadius::Make(28), &m_folderScene };
    AKContainer m_folderContent { YGFlexDirectionRow, false, &m_folderScene };
    AKContainer m_titleBox { YGFlexDirectionRow, false, this };
    AKCoreTextEditor m_title { "", &m_titleBox };
    AKContainer m_dragLayer { YGFlexDirectionRow, false, this };

    std::vector<std::unique_ptr<AKSubScene>> m_pageScenes;          // A page's items at rest, in m_pagesLayer
    std::unordered_map<Item*, std::unique_ptr<ItemView>> m_views;   // The pages' items
    std::vector<std::unique_ptr<ItemView>> m_folderViews;           // The open group's apps
    std::vector<std::unique_ptr<ItemView>> m_resultViews;           // The apps found

    Metrics m_m;
    SkISize m_backgroundSize {};

    // Showing
    CZLinearAnimation m_showAnim;
    SkScalar m_show { 0.f }, m_showFrom { 0.f }, m_showTo { 0.f };
    bool m_shown { false };
    double m_showT { 0.0 };             // The fade's progress
    UInt32 m_showMs { ShowMs };
    Clock::time_point m_showLast {};
    int m_framesSinceMap { 0 };

    // The icon of the app just opened, growing while it fades out
    std::unique_ptr<AKImageFrame> m_zoom;
    SkRect m_zoomFrom {};
    CZLinearAnimation m_zoomAnim;

    // Pages
    Int64 m_page { 0 };
    SkScalar m_scroll { 0.f };          // The pages layer's offset
    bool m_fingers { false };           // Following the fingers (or the pointer, see m_mouseSwipe)

    // Dragging the pages with the pointer from where there's no app: they follow it
    bool m_mouseSwipe { false };
    SkScalar m_mouseSwipeFrom { 0.f };  // m_scroll when it began
    SkScalar m_mouseSwipeVel { 0.f };   // Pixels per ms, as m_scroll goes
    SkScalar m_mouseSwipeLastX { 0.f };
    Clock::time_point m_mouseSwipeLast {};
    void moveMouseSwipe() noexcept;
    void endMouseSwipe() noexcept;
    SkScalar m_fingersFrom { 0.f };
    CZTimer m_fingersEnd;
    CZTimer m_dragHold;                 // While an item is held still: the waits of updateDrag()
    Clock::time_point m_lastWheel {};

    // Moving things towards their places
    CZLinearAnimation m_tick;
    Clock::time_point m_lastTick {};

    // Group
    ItemRef m_folder;
    SkScalar m_folderT { 0.f }, m_folderTo { 0.f };
    SkScalar m_folderScroll { 0.f };
    bool m_titleEdited { false };

    // Input
    bool m_searching { false };
    bool m_pressed { false };
    ItemView *m_pressedView {};
    SkPoint m_pressPos {};
    Drag m_drag;

    // Dragging an app: the drag & drop session and its icon (see startDND())
    std::shared_ptr<CZPointerButtonEvent> m_press;
    std::unique_ptr<MDND> m_dnd;
    std::unique_ptr<AKImageFrame> m_dndIcon;
    SkPoint m_dndPos {};                // The drag's position (as the pointer's)
    bool m_dndInside { false };         // The drag is over this surface
    UInt64 m_lastKeyUs { 0 };
    UInt32 m_lastKeyCode { 0 };
};

#endif // LAUNCHPADSURFACE_H
