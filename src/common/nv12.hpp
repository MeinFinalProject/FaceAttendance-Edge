#pragma once
// NV12 di memori CPU -> gambar RGB 8-bit yang diperkecil. Dipakai mode rekam untuk tampilan jendela
// (frame rekam memang sudah di CPU; mode live dan daftar memakai Preprocess::FrameSnapshot di GPU).
#include <cstdint>
#include <vector>
#include "common/image.hpp"

namespace FaceRuntime::Common
{
    // `nv12` = frame NV12 rapat tanpa padding (plane Y lalu plane UV, seperti isi file .nv12).
    // `step` = ambil satu piksel tiap `step` piksel (2 = setengah ukuran). Harus genap atau 1.
    // Rumus warna sama dengan shader (BT.709, rentang terbatas 16-235), jadi warna rekam dan live sama.
    [[nodiscard]] ImageRgb8 Nv12ToRgb(std::vector<std::uint8_t> const &nv12,
                                      std::uint32_t width,
                                      std::uint32_t height,
                                      std::uint32_t step);
}
