#include "frame_snapshot.hpp"
#include <stdexcept>

namespace FaceRuntime::Preprocess
{
    namespace
    {
        std::uint32_t HeightFor(FrameSize source, std::uint32_t width)
        {
            if (width == 0 || source.width == 0)
            {
                throw std::invalid_argument("FrameSnapshot: lebar 0.");
            }
            return static_cast<std::uint32_t>(static_cast<std::uint64_t>(source.height) * width / source.width);
        }

        // "Tensor" gambar: nilai = rgb/255, tanpa geser. Bukan input model, hanya cara memakai shader warp.
        TensorSpec SnapshotSpec(FrameSize source, std::uint32_t width)
        {
            return {"snapshot", width, HeightFor(source, width), 1.0F / 255.0F, 0.0F, OobMode::Clamp};
        }
    }

    FrameSnapshot::FrameSnapshot(Gpu::GpuContext &gpu, FrameSize source, std::uint32_t width)
        : gpu_(gpu),
          context_(gpu),
          warp_(gpu, context_, source, SnapshotSpec(source, width)),
          // Piksel tujuan (x, y) mengambil piksel (s*x, s*y) di frame sumber: perkecil dengan faktor s.
          dstToSrc_{static_cast<float>(source.width) / static_cast<float>(width), 0.0F, 0.0F,
                    0.0F, static_cast<float>(source.width) / static_cast<float>(width), 0.0F}
    {
    }

    Common::ImageRgb8 FrameSnapshot::take(Gpu::Nv12Frame const &frame)
    {
        (void)warp_.run(frame, dstToSrc_);
        return warp_.readbackImage(gpu_);
    }
}
