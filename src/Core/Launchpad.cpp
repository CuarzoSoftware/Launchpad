#include <Core/Launchpad.h>
#include <Core/Images.h>
#include <Core/Log.h>
#include <Surfaces/LaunchpadSurface.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Marco/MScreen.h>
#include <CZ/XDG/XDGKit.h>
#include <CZ/XDG/XDGDesktopEntry.h>
#include <CZ/AssetBroker/ABCore.h>
#include <CZ/AssetBroker/ABIconKey.h>
#include <CZ/Core/CZBus.h>
#include <systemd/sd-bus.h>
#include <cstring>

namespace fs = std::filesystem;

// Cuarzo's icon theme first (like the dock), then what it lacks
#define LAUNCHPAD_ICON_THEME "WhiteSur-light"
#define LAUNCHPAD_FALLBACK_ICON_THEME "WhiteSur"

static Launchpad *_launchpad;

Launchpad *GetLaunchpad() noexcept { return _launchpad; }

Launchpad::Launchpad() noexcept
{
    _launchpad = this;
    marco = MApp::Make();

    if (!marco)
        return;

    xdgkit = XDGKit::Make();

    // Icons through the cz-asset-broker service if it's running, else loaded here
    ab = ABCore::GetOrMake();

    if (ab)
        ab->setXDGKit(xdgkit);

    // Apps get their own systemd scope, like those launched from the dock (it knows they run)
    XDGDesktopEntry::SetScopeLauncher("cuarzo");

    apps.scan(*xdgkit, true);
    model.load(apps);
    surface = std::make_unique<LaunchpadSurface>();
    initBus();
}

Launchpad::~Launchpad() noexcept
{
    sd_bus_slot_unref(m_exposeMatch);
    sd_bus_slot_unref(m_workspaceMatch);
    sd_bus_slot_unref(m_object);
    surface.reset();
    _launchpad = nullptr;
}

/* ------------------------------------------- Bus ------------------------------------------- */

static int ShowMethod(sd_bus_message *m, void *, sd_bus_error *)
{
    const char *screen { "" };
    sd_bus_message_read(m, "s", &screen);

    if (GetLaunchpad())
        GetLaunchpad()->show(screen ? screen : "");

    return sd_bus_reply_method_return(m, "");
}

static int ToggleMethod(sd_bus_message *m, void *, sd_bus_error *)
{
    const char *screen { "" };
    sd_bus_message_read(m, "s", &screen);

    if (GetLaunchpad())
        GetLaunchpad()->toggle(screen ? screen : "");

    return sd_bus_reply_method_return(m, "");
}

static int HideMethod(sd_bus_message *m, void *, sd_bus_error *)
{
    if (GetLaunchpad())
        GetLaunchpad()->hide();

    return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable LaunchpadVTable[] {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Toggle", "s", "", ToggleMethod, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Show", "s", "", ShowMethod, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Hide", "", "", HideMethod, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("AppLaunched", "s", 0),
    SD_BUS_VTABLE_END
};

void Launchpad::initBus() noexcept
{
    m_bus = CZBus::GetOrMakeUser();

    if (!m_bus)
    {
        Log(CZWarning, CZLN, "No session bus: Launchpad can't be toggled from other apps");
        return;
    }

    int r { sd_bus_add_object_vtable(m_bus->bus(), &m_object, BusPath, BusName, LaunchpadVTable, nullptr) };

    if (r >= 0)
        r = sd_bus_request_name(m_bus->bus(), BusName, 0);

    if (r < 0)
        Log(CZWarning, CZLN, "Can't own {} on the session bus: {}", BusName, strerror(-r));

    // Exposé shown, or another workspace: it hides
    sd_bus_match_signal_async(m_bus->bus(), &m_exposeMatch, nullptr, "/org/cuarzo/Crystals", "org.cuarzo.Crystals", "ExposeChanged",
        [](sd_bus_message *m, void *, sd_bus_error *) -> int {
            int shown { 0 };
            const char *output {};

            if (sd_bus_message_read(m, "bs", &shown, &output) >= 0 && shown && GetLaunchpad())
                GetLaunchpad()->hide();

            return 0;
        }, nullptr, nullptr);

    sd_bus_match_signal_async(m_bus->bus(), &m_workspaceMatch, nullptr, "/org/cuarzo/Crystals", "org.cuarzo.Crystals", "WorkspaceChanged",
        [](sd_bus_message *, void *, sd_bus_error *) -> int {
            if (GetLaunchpad())
                GetLaunchpad()->hide();

            return 0;
        }, nullptr, nullptr);
}

/* ---------------------------------------- Show / hide ---------------------------------------- */

MScreen *Launchpad::screenNamed(const std::string &name) const noexcept
{
    if (marco && !name.empty())
        for (MScreen *s : marco->screens())
            if (s->props().name == name)
                return s;

    return nullptr;
}

void Launchpad::show(const std::string &screen) noexcept
{
    if (!surface || surface->shown())
        return;

    // Apps installed or removed meanwhile
    if (apps.scan(*xdgkit) && model.sync(apps))
        model.save();

    surface->show(screenNamed(screen));
}

void Launchpad::hide() noexcept
{
    if (surface)
        surface->hide();
}

void Launchpad::toggle(const std::string &screen) noexcept
{
    if (surface && surface->shown())
        hide();
    else
        show(screen);
}

void Launchpad::launch(const std::string &appId) noexcept
{
    hide();
    const auto entry { xdgkit ? xdgkit->desktopEntry(appId) : nullptr };

    if (!entry || !entry->launch())
    {
        Log(CZWarning, CZLN, "Can't launch {}", appId);
        return;
    }

    // The user launched it: Crystals shows its first window, wherever it opens
    if (m_bus)
    {
        sd_bus_emit_signal(m_bus->bus(), BusPath, BusName, "AppLaunched", "s", appId.c_str());

        // Its windows' app id, if it's another one (Crystals matches it against theirs)
        if (!entry->startupWMClass.empty() && entry->startupWMClass != appId)
            sd_bus_emit_signal(m_bus->bus(), BusPath, BusName, "AppLaunched", "s", entry->startupWMClass.c_str());

        sd_bus_flush(m_bus->bus());
    }
}

/* ------------------------------------------- Assets ------------------------------------------- */

AKImageFrame::ImageProvider Launchpad::iconProvider(const std::string &appId) noexcept
{
    ABIconKey key;
    key.size = 256;
    key.themes = { LAUNCHPAD_ICON_THEME, LAUNCHPAD_FALLBACK_ICON_THEME, "" };

    if (const AppInfo *app { apps.find(appId) }; app && !app->icon.empty())
        key.names.emplace_back(app->icon);

    key.names.emplace_back(appId);
    key.names.emplace_back("application-default-icon");
    key.names.emplace_back("application-x-executable");

    // Cached by the ABCore (and shared with the other apps through the service)
    return [key](Int32 pixels, Int32) -> std::shared_ptr<RImage> {
        Launchpad *launchpad { GetLaunchpad() };

        if (!launchpad || !launchpad->ab)
            return {};

        return launchpad->ab->icon(key, { std::max(1, pixels), std::max(1, pixels) });
    };
}

static Int64 Stamp(const fs::path &path) noexcept
{
    std::error_code ec;
    const auto time { fs::last_write_time(path, ec) };
    return ec ? 0 : Int64(time.time_since_epoch().count());
}

static fs::path DeskSettingsPath() noexcept
{
    fs::path dir;

    if (const char *config { getenv("XDG_CONFIG_HOME") }; config && config[0] == '/')
        dir = config;
    else if (const char *home { getenv("HOME") })
        dir = fs::path(home) / ".config";

    return dir / "cz-desk" / "desk.conf";
}

const DeskBackground &Launchpad::deskBackground() noexcept
{
    const Int64 stamp { Stamp(DeskSettingsPath()) };

    if (stamp != m_backgroundStamp)
    {
        m_backgroundStamp = stamp;
        m_background = DeskBackground::Load();
    }

    return m_background;
}

std::shared_ptr<RImage> Launchpad::backgroundImage(SkISize pixels) noexcept
{
    const DeskBackground &bg { deskBackground() };

    if (bg.picture.empty())
    {
        m_backgroundImage.reset();
        m_backgroundLightness.reset();
        m_backgroundPicture.clear();
        return {};
    }

    // The same file may be another picture (Desk keeps a copy with a fixed name): its time too
    const fs::path key { bg.picture.string() + '@' + std::to_string(Stamp(bg.picture)) };

    if (!m_backgroundImage || m_backgroundSize != pixels || m_backgroundPicture != key)
    {
        // Its lightness isn't measured for now (nothing uses it, see backgroundIsLight()): pass
        // &m_backgroundLightness as the last argument to measure it again
        m_backgroundLightness.reset();
        m_backgroundImage = Images::Load(bg.picture, pixels, bg.fit);
        m_backgroundSize = pixels;
        m_backgroundPicture = key;
    }

    return m_backgroundImage;
}

bool Launchpad::backgroundIsLight() noexcept
{
    // Not known for a picture (e.g. an SVG): dark, as most are once dimmed
    const float lightness { m_backgroundImage ? m_backgroundLightness.value_or(0.f) : Images::Lightness(deskBackground().color) };
    return lightness > LightBackground;
}
