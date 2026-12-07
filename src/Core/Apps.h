#ifndef LAUNCHPAD_APPS_H
#define LAUNCHPAD_APPS_H

#include <CZ/Core/Cuarzo.h>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace CZ { class XDGKit; }
using namespace CZ;

/// An installed app (a .desktop entry shown in menus).
struct AppInfo
{
    std::string id;         ///< Desktop file id
    std::string name;       ///< Localized
    std::string icon;       ///< Icon name or path
    std::string category;   ///< Its main category (see Apps::Categories()), "Other" if none
    std::string search;     ///< What a search matches: name, generic name and keywords, lowercase
    std::string lowerName;
    std::filesystem::path path;
};

/**
 * @brief The apps installed: every desktop entry in Cuarzo's applications folder,
 *        `$XDG_DATA_HOME/applications` and `$XDG_DATA_DIRS/applications` (the first one found
 *        for an id wins, like XDGKit::desktopEntry()).
 *
 * Those with NoDisplay, Hidden, or not meant for this desktop (OnlyShowIn / NotShowIn against
 * XDG_CURRENT_DESKTOP) are left out.
 */
class Apps
{
public:
    /// A main category of the Desktop Menu Specification, and the name of its group.
    struct Category { const char *key; const char *name; };

    /// The groups apps are sorted into, by their first main category ("Other": none of them).
    static const std::vector<Category> &Categories() noexcept;

    /// The group's name of a category key (the key itself if it's not one).
    static std::string CategoryName(const std::string &key) noexcept;

    /**
     * @brief Reads the entries again if an applications folder changed since the last scan.
     * @return true if they were read.
     */
    bool scan(XDGKit &kit, bool force = false) noexcept;

    /// By id.
    const std::map<std::string, AppInfo> &all() const noexcept { return m_apps; }

    /// nullptr if it's not installed (anymore).
    const AppInfo *find(const std::string &id) const noexcept;

    /// The apps matching @p query (lowercase), best first: names starting with it, then names
    /// with a word starting with it, then the rest (name, generic name or keywords containing it).
    std::vector<const AppInfo*> search(const std::string &query) const noexcept;

    static std::string Lower(std::string text) noexcept;

private:
    std::map<std::string, AppInfo> m_apps;
    std::vector<std::pair<std::filesystem::path, Int64>> m_stamps; // Folders and their mtimes
};

#endif // LAUNCHPAD_APPS_H
