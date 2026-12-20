#include <Core/Launchpad.h>
#include <Core/Images.h>
#include <Core/Log.h>
#include <Surfaces/LaunchpadSurface.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Marco/MScreen.h>
#include <CZ/XDG/XDGKit.h>
#include <CZ/XDG/XDGDesktopEntry.h>
#include <CZ/AssetBroker/ABCore.h>
#include <CZ/AssetBroker/ABIconPluginManager.h>
#include <CZ/AssetBroker/ABUtils.h>
#include <CZ/AssetBroker/ABIconKey.h>
#include <CZ/Core/CZBus.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Core/CZTimer.h>
#include <algorithm>
#include <systemd/sd-bus.h>
#include <cstring>

namespace fs = std::filesystem;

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

    initIconPlugins();

    // Apps get their own systemd scope, like those launched from the dock (it knows they run)
    XDGDesktopEntry::SetScopeLauncher("cuarzo");

    apps.scan(*xdgkit, true);
    model.load(apps);
    surface = std::make_unique<LaunchpadSurface>();
    initBus();

    // Its icons load right away, while hidden, so they're there when it shows
    preloadIcons();
    marco->onScreenPlugged.subscribe(this, [this](MScreen &screen){ watchScreen(screen); preloadIcons(); });

    for (MScreen *screen : marco->screens())
        watchScreen(*screen);
}

void Launchpad::watchScreen(MScreen &screen) noexcept
{
    screen.onPropsChanged.subscribe(this, [this](MScreen &, CZBitset<MScreen::Changes> changes){
        if (changes.has(MScreen::Scale) || changes.has(MScreen::Modes) || changes.has(MScreen::LogicalSize) || changes.has(MScreen::Transform))
            preloadIcons();
    });
}

void Launchpad::preloadIcons() noexcept
{
    // The size the grid draws them at on each screen (sizes already loaded aren't loaded again)
    std::vector<Int32> sizes;

    for (MScreen *screen : marco->screens())
    {
        const SkISize size { screen->logicalSize() };

        if (size.isEmpty())
            continue;

        const Int32 pixels { Int32(LaunchpadSurface::IconSize(size)) * std::max(1, screen->props().scale) };

        if (std::find(sizes.begin(), sizes.end(), pixels) == sizes.end())
            sizes.emplace_back(pixels);
    }

    // In the order they're seen: the first page's first
    for (Int32 pixels : sizes)
    {
        for (const auto &page : model.pages)
            for (const ItemRef &item : page)
            {
                if (!item->folder)
                    requestIcon(item->appId, pixels);
                else
                    for (const std::string &appId : item->apps)
                        requestIcon(appId, pixels);
            }

        // Those that aren't on a page (shown when searching)
        for (const auto &[appId, app] : apps.all())
            requestIcon(appId, pixels);
    }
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

    // Apps installed or removed meanwhile (the icons of the removed ones are let go)
    if (apps.scan(*xdgkit))
    {
        std::erase_if(m_icons, [this](const auto &icon){ return !apps.find(icon.first); });

        if (model.sync(apps))
            model.save();
    }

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
    const auto entry { xdgkit ? xdgkit->desktopEntry(appId) : nullptr };

    if (!entry || entry->exec.empty())
    {
        hide();
        Log(CZWarning, CZLN, "Can't launch {}: no desktop entry with an Exec key", appId);
        return;
    }

    // It may be already running: the token lets it come forward. Asked for before hiding (the
    // compositor checks we have the focus)
    MApp::Get()->requestActivationToken([entry](const std::string &token){ entry->launch(entry->exec, {}, nullptr, token); }, appId);
    hide();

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
    return [appId](Int32 pixels, Int32) -> std::shared_ptr<RImage> {
        Launchpad *launchpad { GetLaunchpad() };
        return launchpad ? launchpad->requestIcon(appId, std::max(1, pixels)) : nullptr;
    };
}

std::shared_ptr<RImage> Launchpad::requestIcon(const std::string &appId, Int32 pixels) noexcept
{
    std::shared_ptr<RImage> other;

    if (const auto it { m_icons.find(appId) }; it != m_icons.end())
    {
        for (const auto &[size, image] : it->second)
            if (size == pixels)
                return image;

        // Meanwhile, the biggest one there is (scaled to fit)
        Int32 best { 0 };

        for (const auto &[size, image] : it->second)
            if (image && size > best)
            {
                best = size;
                other = image;
            }
    }

    const std::pair<std::string, Int32> request { appId, pixels };

    if (std::find(m_iconQueue.begin(), m_iconQueue.end(), request) == m_iconQueue.end())
        m_iconQueue.emplace_back(request);

    scheduleIconLoads();
    return other;
}

void Launchpad::scheduleIconLoads() noexcept
{
    if (m_iconsScheduled)
        return;

    m_iconsScheduled = true;
    CZTimer::OneShot(1, [](CZTimer*){
        if (Launchpad *launchpad { GetLaunchpad() })
            launchpad->loadIcons();
    });
}

void Launchpad::initIconPlugins() noexcept
{
    if (!ab)
        return;

    iconPlugins = ABIconPluginManager::GetOrMake();

    if (!iconPlugins)
        return;

    // Its icon drawn again (or another one now): the sizes shown are loaded again, the old ones
    // shown meanwhile
    for (auto *signal : { &iconPlugins->onPluginAdded, &iconPlugins->onPluginRemoved, &iconPlugins->onIconChanged })
        signal->subscribe(this, [this](const std::string &appId){
            const auto it { m_icons.find(appId) };

            if (it == m_icons.end())
                return;

            if (ab)
                ab->forgetAppIcon(appId);

            for (const auto &[size, image] : it->second)
                if (const std::pair<std::string, Int32> request { appId, size };
                    std::find(m_iconQueue.begin(), m_iconQueue.end(), request) == m_iconQueue.end())
                    m_iconQueue.emplace_back(request);

            scheduleIconLoads();
        });
}

void Launchpad::loadIcons() noexcept
{
    // A few milliseconds at a time: frames go on being drawn in between
    static constexpr UInt64 BudgetUs { 6000 };
    static constexpr size_t SizesKept { 4 };
    const UInt64 start { CZTime::Us() };
    std::vector<std::string> loaded;
    size_t done { 0 };

    m_iconsScheduled = false;

    while (done < m_iconQueue.size() && (done == 0 || CZTime::Us() - start < BudgetUs))
    {
        const auto &[appId, pixels] { m_iconQueue[done++] };
        std::shared_ptr<RImage> image;

        // Drawn by the app itself, unless the user picked another icon (as the dock shows it)
        if (iconPlugins && iconPlugins->has(appId) && !(xdgkit && ABUtils::AppIconPicked(*xdgkit, appId)))
            image = iconPlugins->icon(appId, pixels);

        // Cached by the ABCore (and shared with the other apps through the service)
        if (!image && ab)
            image = ab->icon(ABIconKey::App(appId, 256), { pixels, pixels }); // As the dock shows it

        // Loaded again (see initIconPlugins()): replaces the old one
        auto &sizes { m_icons[appId] };
        std::erase_if(sizes, [pixels](const auto &size){ return size.first == pixels; });
        sizes.emplace_back(pixels, std::move(image));

        if (sizes.size() > SizesKept)
            sizes.erase(sizes.begin());

        if (std::find(loaded.begin(), loaded.end(), appId) == loaded.end())
            loaded.emplace_back(appId);
    }

    m_iconQueue.erase(m_iconQueue.begin(), m_iconQueue.begin() + Int64(done));

    if (!m_iconQueue.empty())
        scheduleIconLoads();

    for (const std::string &appId : loaded)
        onIconLoaded.notify(appId);
}

static Int64 Stamp(const fs::path &path) noexcept
{
    std::error_code ec;
    const auto time { fs::last_write_time(path, ec) };
    return ec ? 0 : Int64(time.time_since_epoch().count());
}

const AKDesktopBackground &Launchpad::deskBackground() noexcept
{
    const Int64 stamp { Stamp(AKDesktopBackground::SettingsPath()) };

    // Edited, or its night picture's turn came (or went, see AKDesktopBackground::stale())
    if (stamp != m_backgroundStamp || m_background.stale())
    {
        m_backgroundStamp = stamp;
        m_background = AKDesktopBackground::Load();
    }

    return m_background;
}

std::shared_ptr<RImage> Launchpad::backgroundImage(SkISize pixels) noexcept
{
    const AKDesktopBackground &bg { deskBackground() };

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
        // Its lightness isn't measured for now (nothing uses it, see backgroundIsLight()): give
        // image() a bitmap and pass it to Images::UpperLightness() to measure it again
        m_backgroundLightness.reset();
        m_backgroundImage = bg.image(pixels);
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
