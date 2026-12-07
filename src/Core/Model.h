#ifndef LAUNCHPAD_MODEL_H
#define LAUNCHPAD_MODEL_H

#include <Core/Apps.h>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

/// What a page shows in one of its places: an app, or a group of them.
struct Item
{
    bool folder { false };
    std::string appId;              ///< An app
    std::string name;               ///< A group's name
    std::string category;           ///< A group made for a category (see Apps::Categories()): new apps of it go there. Empty: made by the user
    std::vector<std::string> apps;  ///< A group's apps, in order
};

using ItemRef = std::shared_ptr<Item>;

/**
 * @brief What Launchpad shows and where: pages of apps and groups, as the user arranged them.
 *
 * Saved in `$XDG_CONFIG_HOME/cz-launchpad/layout` (`~/.config/cz-launchpad/layout` by default),
 * a line per page, app and group:
 *
 * @code
 * page
 * app org.mozilla.firefox
 * folder Utility	Utilities
 *  app org.gnome.Calculator
 * @endcode
 *
 * A group's line has its category (`-`: none, made by the user) and its name, separated by a tab.
 * Its apps follow, indented.
 *
 * Without a saved one (the first launch): DefaultApps() on the first page, and the rest on the
 * next one, grouped by category.
 */
class Model
{
public:
    static constexpr size_t Columns { 7 };
    static constexpr size_t Rows { 5 };
    static constexpr size_t PageSize { Columns * Rows }; ///< Items per page

    std::vector<std::vector<ItemRef>> pages; ///< Never empty

    /// The apps of the first page until the user arranges them, in this order: of each list,
    /// the first one installed (e.g. the web browser there is).
    static const std::vector<std::vector<std::string>> &DefaultApps() noexcept;

    static std::filesystem::path FilePath() noexcept;

    /// Loads the saved layout, or makes the default one. Then see sync().
    void load(const Apps &apps) noexcept;

    void save() const noexcept;

    /**
     * @brief Follows the apps installed: removes those that are gone, and adds the new ones (to
     *        their category's group if there's one, else after the last item).
     * @return true if something changed.
     */
    bool sync(const Apps &apps) noexcept;

    /// Removes empty groups and pages, and moves what doesn't fit in a page to the next one.
    void normalize() noexcept;

    /// Where @p item is (false if it's not in a page).
    bool find(const Item *item, size_t &page, size_t &index) const noexcept;

private:
    void makeDefault(const Apps &apps) noexcept;
    bool parse(const std::filesystem::path &path) noexcept;
};

#endif // LAUNCHPAD_MODEL_H
