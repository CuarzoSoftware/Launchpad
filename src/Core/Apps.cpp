#include <Core/Apps.h>
#include <Core/Log.h>
#include <CZ/XDG/XDGKit.h>
#include <CZ/XDG/XDGDesktopEntry.h>
#include <CZ/XDG/XDGINI.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

const std::vector<Apps::Category> &Apps::Categories() noexcept
{
    static const std::vector<Category> categories {
        { "Utility",     "Utilities" },
        { "Development", "Development" },
        { "Graphics",    "Graphics" },
        { "Network",     "Internet" },
        { "Office",      "Office" },
        { "AudioVideo",  "Multimedia" },
        { "Audio",       "Multimedia" },
        { "Video",       "Multimedia" },
        { "Game",        "Games" },
        { "Education",   "Education" },
        { "Science",     "Science" },
        { "Settings",    "Settings" },
        { "System",      "System" },
    };
    return categories;
}

std::string Apps::CategoryName(const std::string &key) noexcept
{
    for (const auto &c : Categories())
        if (key == c.key)
            return c.name;

    return key;
}

std::string Apps::Lower(std::string text) noexcept
{
    // ASCII only: other bytes (UTF-8 sequences) are left as they are
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c){ return c < 128 ? char(std::tolower(c)) : char(c); });
    return text;
}

static std::vector<std::string> Split(const std::string &list, char separator) noexcept
{
    std::vector<std::string> parts;
    std::stringstream stream { list };

    for (std::string part; std::getline(stream, part, separator);)
        if (!part.empty())
            parts.emplace_back(std::move(part));

    return parts;
}

static std::vector<fs::path> ApplicationDirs(XDGKit &kit) noexcept
{
    std::vector<fs::path> dirs;

    if (const fs::path own { kit.cuarzoApplicationsDir() }; !own.empty())
        dirs.emplace_back(own);

    if (const char *dataHome { getenv("XDG_DATA_HOME") }; dataHome && dataHome[0] == '/')
        dirs.emplace_back(fs::path(dataHome) / "applications");
    else if (!kit.homeDir().empty())
        dirs.emplace_back(kit.homeDir() / ".local/share/applications");

    for (const auto &dir : kit.dataDirs())
        dirs.emplace_back(dir / "applications");

    return dirs;
}

static Int64 Stamp(const fs::path &dir) noexcept
{
    std::error_code ec;
    const auto time { fs::last_write_time(dir, ec) };
    return ec ? 0 : Int64(time.time_since_epoch().count());
}

// The first main category listed, with the audio and video ones as one
static std::string MainCategory(const std::string &categories) noexcept
{
    for (const auto &category : Split(categories, ';'))
        for (const auto &known : Apps::Categories())
            if (category == known.key)
                return (category == "Audio" || category == "Video") ? "AudioVideo" : category;

    return "Other";
}

bool Apps::scan(XDGKit &kit, bool force) noexcept
{
    const auto dirs { ApplicationDirs(kit) };
    std::vector<std::pair<fs::path, Int64>> stamps;

    for (const auto &dir : dirs)
        stamps.emplace_back(dir, Stamp(dir));

    if (!force && stamps == m_stamps)
        return false;

    m_stamps = std::move(stamps);
    m_apps.clear();

    std::vector<std::string> desktops;

    if (const char *env { getenv("XDG_CURRENT_DESKTOP") })
        desktops = Split(env, ':');

    const auto listsDesktop { [&desktops](const std::string &list){
        for (const auto &name : Split(list, ';'))
            if (std::find(desktops.begin(), desktops.end(), name) != desktops.end())
                return true;

        return false;
    }};

    // The first file of an id wins, even one that isn't shown (it hides the ones after it)
    std::set<std::string> seen;

    for (const auto &dir : dirs)
    {
        std::error_code ec;

        for (fs::recursive_directory_iterator it { dir, fs::directory_options::skip_permission_denied | fs::directory_options::follow_directory_symlink, ec }, end; !ec && it != end; it.increment(ec))
        {
            const fs::path &path { it->path() };

            if (path.extension() != ".desktop" || !it->is_regular_file(ec))
                continue;

            // In a subfolder: its id has dashes for the slashes
            std::string id { path.lexically_relative(dir).replace_extension().string() };
            std::replace(id.begin(), id.end(), '/', '-');

            if (id.empty() || !seen.insert(id).second)
                continue;

            const auto entry { XDGDesktopEntry::Load(path) };

            if (!entry || entry->noDisplay || entry->name.empty())
                continue;

            const auto ini { XDGINI::LoadFile(path) };
            const auto group { ini->find("Desktop Entry") };

            if (group == ini->end())
                continue;

            const auto value { [&group](const char *key) -> std::string {
                const auto it { group->second.find(key) };
                return it == group->second.end() ? std::string() : it->second;
            }};

            if (const auto only { value("OnlyShowIn") }; !only.empty() && !listsDesktop(only))
                continue;

            if (listsDesktop(value("NotShowIn")))
                continue;

            AppInfo app;
            app.id = id;
            app.name = entry->name;
            app.icon = entry->icon;
            app.path = path;
            app.category = MainCategory(value("Categories"));
            app.lowerName = Lower(app.name);
            app.search = app.lowerName + '\n' + Lower(value("GenericName")) + '\n' + Lower(value("Keywords")) + '\n' + Lower(id);
            m_apps.emplace(id, std::move(app));
        }
    }

    Log(CZInfo, CZLN, "{} apps found", m_apps.size());
    return true;
}

const AppInfo *Apps::find(const std::string &id) const noexcept
{
    const auto it { m_apps.find(id) };
    return it == m_apps.end() ? nullptr : &it->second;
}

std::vector<const AppInfo*> Apps::search(const std::string &query) const noexcept
{
    std::vector<std::pair<int, const AppInfo*>> found;

    for (const auto &[id, app] : m_apps)
    {
        int rank;

        if (app.lowerName.starts_with(query))
            rank = 0;
        else if (app.lowerName.find(' ' + query) != std::string::npos)
            rank = 1;
        else if (app.lowerName.find(query) != std::string::npos)
            rank = 2;
        else if (app.search.find(query) != std::string::npos)
            rank = 3;
        else
            continue;

        found.emplace_back(rank, &app);
    }

    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b){
        return a.first != b.first ? a.first < b.first : a.second->lowerName < b.second->lowerName;
    });

    std::vector<const AppInfo*> apps;

    for (const auto &[rank, app] : found)
        apps.push_back(app);

    return apps;
}
