#ifndef LAUNCHPAD_DESKBACKGROUND_H
#define LAUNCHPAD_DESKBACKGROUND_H

#include <Core/Images.h>
#include <CZ/skia/core/SkColor.h>
#include <filesystem>

/**
 * @brief The desktop background chosen in Desk (cz-desk): its `[Background]` settings in
 *        `$XDG_CONFIG_HOME/cz-desk/desk.conf` (see cz-desk's Settings, keep in sync).
 */
struct DeskBackground
{
    static DeskBackground Load() noexcept;

    std::filesystem::path picture; ///< Empty: just the color
    Images::Fit fit { Images::Fit::Cover };
    SkColor color { 0xFF1F4E79 };  ///< Behind the picture (Desk's default)
};

#endif // LAUNCHPAD_DESKBACKGROUND_H
