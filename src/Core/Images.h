#ifndef LAUNCHPAD_IMAGES_H
#define LAUNCHPAD_IMAGES_H

#include <CZ/skia/core/SkColor.h>
#include <optional>

class SkBitmap;

/// How light colors and pictures are.
namespace Images
{
    /**
     * @brief How light @p picture's upper part is, from 0 (black) to 1 (white): what's behind
     *        something shown at the top of it. Measured on the CPU, from a tiny copy.
     *
     * Empty when it isn't known (@p picture is empty, e.g. an SVG's: see AKPicture::Load()).
     */
    std::optional<float> UpperLightness(const SkBitmap &picture) noexcept;

    /// How light a color is, from 0 to 1 (as perceived: Rec. 709 luma of its components).
    float Lightness(SkColor color) noexcept;
}

#endif // LAUNCHPAD_IMAGES_H
