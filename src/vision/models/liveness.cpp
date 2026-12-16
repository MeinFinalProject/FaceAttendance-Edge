#include "liveness.hpp"

namespace FaceRuntime::Liveness
{
    namespace
    {

        // Output model liveness InsightFace (addons/liveness.py) = SATU angka [N] = probabilitas
        // "wajah asli" yang SUDAH final. Jangan diolah lagi (tidak sigmoid, tidak softmax).
        // Hanya jika nilainya di luar 0..1, dianggap logit mentah -> sigmoid.
        inline float ProbabilityFromOutput(std::vector<float> const &values)
        {
            if (values.empty())
            {
                throw std::runtime_error("Liveness: output kosong.");
            }
            for (float v : values)
            {
                if (!std::isfinite(v))
                {
                    throw std::runtime_error("Liveness: output model bukan angka terhingga.");
                }
            }
            if (values.size() != 1)
            {
                throw std::runtime_error("Liveness: output model harus 1 angka, diterima " +
                                         std::to_string(values.size()) + ". Periksa file ONNX di Netron.");
            }
            const float v = values[0];
            if (v >= 0.0F && v <= 1.0F)
            {
                return v; // sudah probabilitas final
            }
            return 1.0F / (1.0F + std::exp(-v)); // logit mentah
        }
    }

    Classifier::Classifier(Gpu::GpuContext &gpu,
                           Preprocess::WarpContext &warp,
                           std::filesystem::path const &modelPath,
                           Preprocess::FrameSize source)
        : preprocessor(gpu,
                       warp,
                       source,
                       kSpec),
          model(modelPath,
                gpu.learningDevice())
    {
    }

    float Classifier::realProbability(Gpu::Nv12Frame const &frame,
                                      Preprocess::SimilarityTransform2D const &transform)
    {
        auto outputs = model.run(
            preprocessor.run(frame,
                             transform.dsttoSrc));
        if (outputs.empty())
        {
            throw std::runtime_error("Liveness: model tidak mengeluarkan output.");
        }
        return ProbabilityFromOutput(outputs[0].data);
    }

    Common::ImageRgb8 Classifier::inputImage(Gpu::GpuContext &gpu) const
    {
        return preprocessor.readbackImage(gpu);
    }
}
