#include <Core/Model.h>
#include <Core/Log.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>

namespace fs = std::filesystem;

const std::vector<std::vector<std::string>> &Model::DefaultApps() noexcept
{
    // A placeholder until the list is decided: the usual apps of a desktop
    static const std::vector<std::vector<std::string>> apps {
        { "cz-settings" },
        { "org.mozilla.firefox", "firefox", "google-chrome", "chromium-browser", "org.chromium.Chromium" },
        { "org.gnome.Nautilus" },
        { "org.gnome.Ptyxis", "org.gnome.Console", "org.gnome.Terminal" },
        { "org.gnome.TextEditor", "org.gnome.gedit" },
        { "org.gnome.Calculator" },
        { "org.gnome.Calendar" },
        { "org.gnome.Contacts" },
        { "org.gnome.clocks" },
        { "org.gnome.Weather" },
        { "org.gnome.Maps" },
        { "org.gnome.Loupe", "org.gnome.eog" },
        { "org.gnome.Snapshot" },
        { "com.spotify.Client", "spotify", "org.gnome.Music", "org.gnome.Rhythmbox3" },
        { "org.gnome.Showtime", "org.gnome.Totem", "vlc" },
        { "org.gnome.Papers", "org.gnome.Evince" },
        { "libreoffice-writer" },
        { "libreoffice-calc" },
        { "libreoffice-impress" },
        { "org.mozilla.Thunderbird", "thunderbird" },
        { "com.microsoft.VSCode", "code", "org.qt-project.qtcreator" },
        { "org.gnome.Software" },
        { "org.gnome.SystemMonitor" },
    };
    return apps;
}

fs::path Model::FilePath() noexcept
{
    fs::path dir;

    if (const char *env { getenv("XDG_CONFIG_HOME") }; env && env[0] == '/')
        dir = env;
    else if (const char *home { getenv("HOME") })
        dir = fs::path(home) / ".config";

    return dir / "cz-launchpad" / "layout";
}

void Model::load(const Apps &apps) noexcept
{
    pages.clear();

    if (!parse(FilePath()))
    {
        makeDefault(apps);
        normalize();
        save();
        return;
    }

    if (sync(apps))
        save();
}

bool Model::parse(const fs::path &path) noexcept
{
    std::ifstream in { path };

    if (!in)
        return false;

    ItemRef folder;

    for (std::string line; std::getline(in, line);)
    {
        const bool indented { !line.empty() && line.front() == ' ' };
        line.erase(0, line.find_first_not_of(' '));

        if (line == "page")
        {
            pages.emplace_back();
            folder.reset();
        }
        else if (line.starts_with("app ") && line.size() > 4)
        {
            if (indented && folder)
                folder->apps.emplace_back(line.substr(4));
            else if (!pages.empty())
            {
                auto item { std::make_shared<Item>() };
                item->appId = line.substr(4);
                pages.back().emplace_back(std::move(item));
                folder.reset();
            }
        }
        else if (line.starts_with("folder ") && !pages.empty())
        {
            const auto tab { line.find('\t') };

            if (tab == std::string::npos)
                continue;

            folder = std::make_shared<Item>();
            folder->folder = true;
            folder->category = line.substr(7, tab - 7);
            folder->name = line.substr(tab + 1);

            if (folder->category == "-")
                folder->category.clear();

            pages.back().emplace_back(folder);
        }
    }

    return !pages.empty();
}

void Model::save() const noexcept
{
    const auto path { FilePath() };
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    const auto tmp { path.string() + ".tmp" };
    {
        std::ofstream out { tmp, std::ios::trunc };

        if (!out)
        {
            Log(CZError, CZLN, "Can't write {}", tmp);
            return;
        }

        for (const auto &page : pages)
        {
            out << "page\n";

            for (const auto &item : page)
            {
                if (!item->folder)
                {
                    out << "app " << item->appId << '\n';
                    continue;
                }

                out << "folder " << (item->category.empty() ? "-" : item->category) << '\t' << item->name << '\n';

                for (const auto &app : item->apps)
                    out << " app " << app << '\n';
            }
        }
    }

    fs::rename(tmp, path, ec);
}

void Model::makeDefault(const Apps &apps) noexcept
{
    pages.assign(2, {});
    std::set<std::string> placed;

    for (const auto &alternatives : DefaultApps())
        for (const auto &id : alternatives)
        {
            if (!apps.find(id) || placed.contains(id) || pages[0].size() >= PageSize)
                continue;

            auto item { std::make_shared<Item>() };
            item->appId = id;
            pages[0].emplace_back(std::move(item));
            placed.insert(id);
            break;
        }

    // The rest by category, each sorted by name. Categories() order, "Other" last
    std::map<std::string, std::vector<const AppInfo*>> byCategory;

    for (const auto &[id, app] : apps.all())
        if (!placed.contains(id))
            byCategory[app.category].push_back(&app);

    std::vector<std::string> order;

    for (const auto &category : Apps::Categories())
        if (std::string(category.key) != "Audio" && std::string(category.key) != "Video")
            order.emplace_back(category.key);

    order.emplace_back("Other");

    for (const auto &category : order)
    {
        auto it { byCategory.find(category) };

        if (it == byCategory.end())
            continue;

        auto &list { it->second };
        std::sort(list.begin(), list.end(), [](const AppInfo *a, const AppInfo *b){ return a->lowerName < b->lowerName; });

        // A single app isn't a group
        if (list.size() == 1)
        {
            auto item { std::make_shared<Item>() };
            item->appId = list.front()->id;
            pages[1].emplace_back(std::move(item));
            continue;
        }

        auto folder { std::make_shared<Item>() };
        folder->folder = true;
        folder->category = category;
        folder->name = Apps::CategoryName(category);

        for (const AppInfo *app : list)
            folder->apps.emplace_back(app->id);

        pages[1].emplace_back(std::move(folder));
    }

    // Nothing for the first page: the groups there
    if (pages[0].empty())
        pages.erase(pages.begin());
}

bool Model::sync(const Apps &apps) noexcept
{
    bool changed { false };
    std::set<std::string> placed;

    // Gone (or listed twice)
    for (auto &page : pages)
    {
        for (auto &item : page)
        {
            if (!item->folder)
                continue;

            changed |= std::erase_if(item->apps, [&](const std::string &id){ return !apps.find(id) || !placed.insert(id).second; }) > 0;
        }

        changed |= std::erase_if(page, [&](const ItemRef &item){
            return item->folder ? item->apps.empty() : (!apps.find(item->appId) || !placed.insert(item->appId).second);
        }) > 0;
    }

    // New
    for (const auto &[id, app] : apps.all())
    {
        if (placed.contains(id))
            continue;

        changed = true;
        ItemRef group;

        for (auto &page : pages)
            for (auto &item : page)
                if (item->folder && !item->category.empty() && item->category == app.category && !group)
                    group = item;

        if (group)
        {
            group->apps.emplace_back(id);
            continue;
        }

        auto item { std::make_shared<Item>() };
        item->appId = id;

        if (pages.empty())
            pages.emplace_back();

        pages.back().emplace_back(std::move(item));
    }

    if (changed)
        normalize();

    return changed;
}

void Model::normalize() noexcept
{
    for (auto &page : pages)
        std::erase_if(page, [](const ItemRef &item){ return item->folder && item->apps.empty(); });

    // What doesn't fit goes to the start of the next page
    for (size_t i = 0; i < pages.size(); i++)
    {
        if (pages[i].size() <= PageSize)
            continue;

        if (i + 1 == pages.size())
            pages.emplace_back();

        pages[i + 1].insert(pages[i + 1].begin(), pages[i].begin() + PageSize, pages[i].end());
        pages[i].resize(PageSize);
    }

    std::erase_if(pages, [](const auto &page){ return page.empty(); });

    if (pages.empty())
        pages.emplace_back();
}

bool Model::find(const Item *item, size_t &page, size_t &index) const noexcept
{
    for (size_t p = 0; p < pages.size(); p++)
        for (size_t i = 0; i < pages[p].size(); i++)
            if (pages[p][i].get() == item)
            {
                page = p;
                index = i;
                return true;
            }

    return false;
}
