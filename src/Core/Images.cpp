#include <Core/Images.h>
#include <Core/Log.h>
#include <CZ/AK/AKPicture.h>
#include <CZ/Ream/RCore.h>
#include <CZ/Ream/RDevice.h>
#include <CZ/Ream/RImage.h>
#include <CZ/Ream/RSurface.h>
#include <CZ/Ream/RPass.h>
#include <CZ/skia/core/SkBitmap.h>
#include <optional>
#include <CZ/skia/core/SkCanvas.h>
#include <CZ/skia/core/SkData.h>
#include <CZ/skia/core/SkImage.h>
#include <CZ/skia/codec/SkCodec.h>
#include <CZ/skia/codec/SkEncodedOrigin.h>
#include <drm_fourcc.h>
#include <algorithm>
#include <cmath>

using namespace CZ;
namespace fs = std::filesystem;

static const RDRMFormat *TextureFormat() noexcept
{
    static RDRMFormat format { 0, {} };

    if (format.format() == 0)
    {
        auto ream { RCore::Get() };

        if (!ream || !ream->mainDevice())
            return nullptr;

        const auto &formats { ream->mainDevice()->textureFormats().formats() };

        if (auto it { formats.find(DRM_FORMAT_ABGR8888) }; it != formats.end())
            format = *it;
        else
        {
            Log(CZError, CZLN, "ABGR8888 isn't a texture format of the main device: images won't load");
            return nullptr;
        }
    }

    return &format;
}

// The size it covers/fits the area at, never upscaled
static SkISize SizeFor(SkISize src, SkISize area, Images::Fit fit) noexcept
{
    if (fit == Images::Fit::Fill)
        return SkISize::Make(std::min(src.width(), area.width()), std::min(src.height(), area.height()));

    return fit == Images::Fit::Cover ? AKPicture::Covering(src, area) : AKPicture::Fitting(src, area);
}

float Images::Lightness(SkColor color) noexcept
{
    return (0.2126f * SkColorGetR(color) + 0.7152f * SkColorGetG(color) + 0.0722f * SkColorGetB(color)) / 255.f;
}

// The picture's upper part, averaged: a tiny copy of it (the GPU never sees it) read pixel by pixel
static std::optional<float> UpperLightness(const SkBitmap &picture) noexcept
{
    static constexpr int Size { 16 };
    SkBitmap tiny;

    if (picture.drawsNothing() || !tiny.tryAllocPixels(SkImageInfo::Make(Size, Size, kRGBA_8888_SkColorType, kPremul_SkAlphaType)))
        return {};

    SkCanvas canvas { tiny };
    canvas.clear(SK_ColorBLACK);
    canvas.drawImageRect(picture.asImage().get(), SkRect::MakeWH(Size, Size), SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));

    // Its upper 40 %
    const int rows { std::max(1, Size * 2 / 5) };
    double sum { 0.0 };

    for (int y = 0; y < rows; y++)
        for (int x = 0; x < Size; x++)
            sum += Images::Lightness(tiny.getColor(x, y));

    return float(sum / (rows * Size));
}

std::shared_ptr<RImage> Images::Load(const fs::path &path, SkISize area, Fit fit, std::optional<float> *lightness) noexcept
{
    if (lightness)
        lightness->reset();

    const RDRMFormat *format { TextureFormat() };

    if (path.empty() || area.isEmpty() || !format)
        return {};

    const SkBitmap picture { AKPicture::DecodeFile(path, [area, fit](SkISize size){ return SizeFor(size, area, fit); }) };

    // SVG (or anything the codecs don't know): Ream renders it at the area's size
    if (picture.isNull())
    {
        auto image { RImage::LoadFile(path, *format, area) };

        if (!image)
            Log(CZError, CZLN, "Can't load the picture {}", path.string());

        return image;
    }

    if (lightness)
        *lightness = UpperLightness(picture);

    return AKPicture::MakeImage(picture);
}
