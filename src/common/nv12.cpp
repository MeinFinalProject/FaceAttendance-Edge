#include "nv12.hpp"
#include <algorithm>
#include <stdexcept>

namespace FaceRuntime::Common
{
    namespace
    {
        std::uint8_t ToByte(float value)
        {
            return static_cast<std::uint8_t>(std::clamp(value * 255.0F + 0.5F, 0.0F, 255.0F));
        }
    }

    ImageRgb8 Nv12ToRgb(std::vector<std::uint8_t> const &nv12,
                        std::uint32_t width,
                        std::uint32_t height,
                        std::uint32_t step)
    {
        if (step == 0 || (step != 1 && step % 2 != 0))
        {
            throw std::invalid_argument("Nv12ToRgb: step harus 1 atau genap.");
        }
        if (nv12.size() < static_cast<std::size_t>(width) * height * 3 / 2)
        {
            throw std::invalid_argument("Nv12ToRgb: data lebih kecil dari satu frame NV12.");
        }

        ImageRgb8 image;
        image.width = width / step;
        image.height = height / step;
        image.pixels.resize(static_cast<std::size_t>(image.width) * image.height * 3);

        std::uint8_t const *planeY = nv12.data();
        std::uint8_t const *planeUv = nv12.data() + static_cast<std::size_t>(width) * height;
        std::uint8_t *out = image.pixels.data();
        for (std::uint32_t row = 0; row < image.height; ++row)
        {
            const std::uint32_t y = row * step;
            for (std::uint32_t col = 0; col < image.width; ++col)
            {
                const std::uint32_t x = col * step;
                // Satu pasang U,V dipakai bersama oleh blok 2x2 piksel.
                const std::size_t uv = static_cast<std::size_t>(y / 2) * width + (x / 2) * 2;
                const float luma = (planeY[static_cast<std::size_t>(y) * width + x] - 16.0F) / 219.0F;
                const float cb = (planeUv[uv] - 128.0F) / 224.0F;
                const float cr = (planeUv[uv + 1] - 128.0F) / 224.0F;
                *out++ = ToByte(luma + 1.5748F * cr);
                *out++ = ToByte(luma - 0.187324F * cb - 0.468124F * cr);
                *out++ = ToByte(luma + 1.8556F * cb);
            }
        }
        return image;
    }
}
