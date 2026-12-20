#ifndef LAUNCHPAD_H
#define LAUNCHPAD_H

#include <Core/Apps.h>
#include <Core/Model.h>
#include <CZ/AK/AKDesktopBackground.h>
#include <CZ/Core/CZObject.h>
#include <CZ/Core/CZSignal.h>
#include <CZ/AK/Nodes/AKImageFrame.h>
#include <CZ/skia/core/SkSize.h>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace CZ { class MApp; class MScreen; class XDGKit; class ABCore; class ABIconPluginManager; class CZBus; class RImage; }
struct sd_bus_slot;

class LaunchpadSurface;

/**
 * @brief The app launcher: every app, in pages, over the blurred desktop picture.
 *
 * It keeps running hidden. Shown and hidden through `org.cuarzo.Launchpad` (at
 * `/org/cuarzo/Launchpad`): `Toggle(s screen)`, `Show(s screen)` (the screen's name, e.g. `DP-1`;
 * empty or not found: the one the compositor chooses) and `Hide()`. Running `cz-launchpad` again
 * calls Toggle (see main()).
 *
 * Opening Exposé or switching workspaces (Crystals' ExposeChanged and WorkspaceChanged signals)
 * hides it.
 */
class Launchpad final : public CZObject
{
public:
    static constexpr const char *BusName { "org.cuarzo.Launchpad" };
    static constexpr const char *BusPath { "/org/cuarzo/Launchpad" };

    Launchpad() noexcept;
    ~Launchpad() noexcept;

    std::shared_ptr<MApp> marco;
    std::shared_ptr<XDGKit> xdgkit;
    std::shared_ptr<ABCore> ab;
    std::shared_ptr<ABIconPluginManager> iconPlugins; // Icons apps draw themselves (e.g. Calendar's, today's date)
    Apps apps;
    Model model;
    std::unique_ptr<LaunchpadSurface> surface;

    void show(const std::string &screen = {}) noexcept;
    void hide() noexcept;
    void toggle(const std::string &screen = {}) noexcept;

    /// Launches it (and hides).
    void launch(const std::string &appId) noexcept;

    /**
     * @brief The app's icon at the size it's drawn at (see AKImageFrame::setImageProvider()).
     *
     * Icons load in the background: a size not loaded yet is queued (and the app's icon at
     * another size is given meanwhile, if there's one, else nullptr). Loading takes a few
     * milliseconds at a time between frames (ABCore is used from the main thread only), so the
     * pages show right away and their icons appear as they load. onIconLoaded tells the views to
     * ask again.
     */
    AKImageFrame::ImageProvider iconProvider(const std::string &appId) noexcept;

    /// Whether the app has an icon loaded, at any size (or none could be found for it).
    bool iconLoaded(const std::string &appId) const noexcept { return m_icons.contains(appId); }

    /// An app's icon loaded at a size: the views showing it set their provider again.
    CZSignal<const std::string &> onIconLoaded;

    /// A background lighter than this (0 to 1) counts as light (see backgroundIsLight()).
    static constexpr float LightBackground { 0.62f };

    /// Desk's background, read again if its settings changed.
    const AKDesktopBackground &deskBackground() noexcept;

    /// Desk's picture for @p pixels (nullptr: none, just the color). Kept until the picture or the size changes.
    std::shared_ptr<RImage> backgroundImage(SkISize pixels) noexcept;

    /// Whether what's behind the top of Launchpad is light (the picture's upper part, see
    /// Images::UpperLightness(), or the color without one). After backgroundImage().
    bool backgroundIsLight() noexcept;

    MScreen *screenNamed(const std::string &name) const noexcept;

private:
    std::shared_ptr<RImage> requestIcon(const std::string &appId, Int32 pixels) noexcept;
    void loadIcons() noexcept;
    void scheduleIconLoads() noexcept;
    void initIconPlugins() noexcept;
    void preloadIcons() noexcept;
    void watchScreen(MScreen &screen) noexcept;
    void initBus() noexcept;

    // Per app, the sizes loaded (the latest last, a few kept: the grid's, a group's minis…).
    // A failed load is kept too (nullptr), so it isn't tried again
    std::unordered_map<std::string, std::vector<std::pair<Int32, std::shared_ptr<RImage>>>> m_icons;
    std::vector<std::pair<std::string, Int32>> m_iconQueue; // In the order asked for
    bool m_iconsScheduled { false };
    std::shared_ptr<CZBus> m_bus;
    sd_bus_slot *m_exposeMatch {}, *m_workspaceMatch {}, *m_object {};
    AKDesktopBackground m_background;
    Int64 m_backgroundStamp { -1 };
    std::shared_ptr<RImage> m_backgroundImage;
    std::optional<float> m_backgroundLightness;
    SkISize m_backgroundSize {};
    std::filesystem::path m_backgroundPicture;
};

/// The Launchpad instance (made in main()).
Launchpad *GetLaunchpad() noexcept;

#endif // LAUNCHPAD_H
