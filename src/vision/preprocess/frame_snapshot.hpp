#pragma once
// Salinan KECIL frame kamera (NV12 di GPU) menjadi gambar RGB di CPU, untuk jendela tampilan.
// Tidak ada kode GPU baru: memakai shader warp yang sama dengan model, dengan matriks skala saja
// (NV12 -> RGB dan perkecil sekaligus di GPU), lalu hasilnya dibaca balik ke CPU.
// Hanya dibuat bila jendela aktif, jadi mode headless tidak membayar apa pun.
#include <array>
#include <cstdint>
#include "common/image.hpp"
#include "gpu/gpu_context.hpp"
#include "gpu/nv12_bridge.hpp"
#include "vision/preprocess/warp.hpp"

namespace FaceRuntime::Preprocess
{
    class FrameSnapshot
    {
    public:
        // `width` = lebar gambar hasil; tingginya mengikuti rasio frame sumber.
        FrameSnapshot(Gpu::GpuContext &gpu, FrameSize source, std::uint32_t width);

        FrameSnapshot(FrameSnapshot const &) = delete;
        FrameSnapshot &operator=(FrameSnapshot const &) = delete;

        // Memblokir sampai GPU selesai dan data sampai di CPU (sekitar 1-3 ms untuk 640x360).
        [[nodiscard]] Common::ImageRgb8 take(Gpu::Nv12Frame const &frame);

    private:
        Gpu::GpuContext &gpu_;
        WarpContext context_; // milik sendiri: tidak berbagi perekam perintah dengan pipeline
        WarpPreprocessor warp_;
        std::array<float, 6> dstToSrc_;
    };
}
