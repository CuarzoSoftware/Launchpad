#ifndef LAUNCHPAD_H
#define LAUNCHPAD_H

#include <Core/Apps.h>
#include <Core/Model.h>
#include <Core/DeskBackground.h>
#include <CZ/Core/CZObject.h>
#include <CZ/AK/Nodes/AKImageFrame.h>
#include <CZ/skia/core/SkSize.h>
#include <memory>
#include <optional>
#include <string>

namespace CZ { class MApp; class MScreen; class XDGKit; class ABCore; class CZBus; class RImage; }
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
    Apps apps;
    Model model;
    std::unique_ptr<LaunchpadSurface> surface;

    void show(const std::string &screen = {}) noexcept;
    void hide() noexcept;
    void toggle(const std::string &screen = {}) noexcept;

    /// Launches it (and hides).
    void launch(const std::string &appId) noexcept;

    /// The app's icon at the size it's drawn at (see AKImageFrame::setImageProvider()).
    AKImageFrame::ImageProvider iconProvider(const std::string &appId) noexcept;

    /// Desk's background, read again if its settings changed.
    /// A background lighter than this (0 to 1) counts as light (see backgroundIsLight()).
    static constexpr float LightBackground { 0.62f };

    const DeskBackground &deskBackground() noexcept;

    /// Desk's picture for @p pixels (nullptr: none, just the color). Kept until the picture or the size changes.
    std::shared_ptr<RImage> backgroundImage(SkISize pixels) noexcept;

    /// Whether what's behind the top of Launchpad is light (the picture's upper part, see
    /// Images::Load(), or the color without one). After backgroundImage().
    bool backgroundIsLight() noexcept;

    MScreen *screenNamed(const std::string &name) const noexcept;

private:
    void initBus() noexcept;
    std::shared_ptr<CZBus> m_bus;
    sd_bus_slot *m_exposeMatch {}, *m_workspaceMatch {}, *m_object {};
    DeskBackground m_background;
    Int64 m_backgroundStamp { -1 };
    std::shared_ptr<RImage> m_backgroundImage;
    std::optional<float> m_backgroundLightness;
    SkISize m_backgroundSize {};
    std::filesystem::path m_backgroundPicture;
};

/// The Launchpad instance (made in main()).
Launchpad *GetLaunchpad() noexcept;

#endif // LAUNCHPAD_H
