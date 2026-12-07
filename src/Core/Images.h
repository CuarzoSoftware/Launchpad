#ifndef LAUNCHPAD_IMAGES_H
#define LAUNCHPAD_IMAGES_H

#include <CZ/Ream/Ream.h>
#include <CZ/skia/core/SkSize.h>
#include <CZ/skia/core/SkColor.h>
#include <optional>
#include <filesystem>
#include <functional>
#include <memory>

/// Image loading (main thread, once Ream is initialized: e.g. after MApp::Make()).
namespace Images
{
    /// How a picture is fitted to an area (like Desk's background).
    enum class Fit { Cover, Contain, Fill };

    /**
     * @brief Decodes a picture to be shown over @p area pixels with @p fit (oriented as its EXIF
     *        says), never upscaled: drawing it scales it up if needed.
     *
     * Raster formats (Skia's codecs), else SVG (rendered at @p area). nullptr if it can't be loaded.
     *
     * @param lightness If given, how light the picture's upper part is, from 0 (black) to 1
     *        (white): what's behind something shown at the top of the area. Measured on the CPU
     *        from a tiny copy of the decoded picture. Left empty when it isn't known (SVG).
     */
    std::shared_ptr<CZ::RImage> Load(const std::filesystem::path &path, SkISize area, Fit fit,
                                     std::optional<float> *lightness = nullptr) noexcept;

    /// How light a color is, from 0 to 1 (as perceived: Rec. 709 luma of its components).
    float Lightness(SkColor color) noexcept;
}

#endif // LAUNCHPAD_IMAGES_H
