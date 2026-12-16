#include <Core/Images.h>
#include <CZ/skia/core/SkBitmap.h>
#include <CZ/skia/core/SkCanvas.h>
#include <CZ/skia/core/SkImage.h>
#include <algorithm>

float Images::Lightness(SkColor color) noexcept
{
    return (0.2126f * SkColorGetR(color) + 0.7152f * SkColorGetG(color) + 0.0722f * SkColorGetB(color)) / 255.f;
}

// The picture's upper part, averaged: a tiny copy of it (the GPU never sees it) read pixel by pixel
std::optional<float> Images::UpperLightness(const SkBitmap &picture) noexcept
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
