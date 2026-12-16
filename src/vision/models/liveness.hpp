#pragma once
// SEMUA yang dibutuhkan liveness ada di file ini dan liveness.cpp:
//   1. kSpec, kTemplate     resep tensor input (crop 80x80) dan template 5 landmark
//   2. Classifier           crop wajah -> [WinML] -> probabilitas "wajah asli" (satu observasi)
//   3. Sprt                 dari observasi berurutan -> keputusan Live / Spoof
//                           (SPRT: akumulasi Log-Likelihood Ratio, berhenti adaptif)

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "common/types.hpp"
#include "gpu/gpu_context.hpp"
#include "gpu/nv12_bridge.hpp"
#include "vision/models/onnx_model.hpp"
#include "vision/preprocess/similarity_transform.hpp"
#include "vision/preprocess/warp.hpp"

namespace FaceRuntime::Liveness
{
    inline constexpr Preprocess::TensorSpec kSpec{
        "liveness",
        80,
        80,
        1.0F / 255.0F,
        0.0F,
        Preprocess::OobMode::Clamp};

    inline constexpr std::array<Common::Point2f, 5> kTemplate{
        {{32.03F, 38.06F},
         {47.89F, 37.98F},
         {40.01F, 47.08F},
         {33.50F, 56.36F},
         {46.63F, 56.29F}}};

    // SPRT: dari banyak observasi ke satu keputusan
    // H1 = wajah ASLI (bonafide),
    // H0 = SPOOF.
    // Skor positif = bukti "asli".
    struct SprtConfig
    {
        float alpha = 0.001F; // target spoof lolos          -> batas Live  = +6,9
        float beta = 0.0001F; // target wajah asli ditolak   -> batas Spoof = -9,2
        float llrClip = 2.0F; // bukti maksimal satu frame: Live paling cepat 4 frame, Spoof 5 frame (percobaan 13 Des)
    };

    enum class Verdict
    {
        Pending,
        Live,
        Spoof
    };

    class Sprt
    {
    public:
        explicit Sprt(SprtConfig config = {})
            : clip(config.llrClip)
        {
            upper = std::log((1.0F - config.beta) / config.alpha);
            lower = std::log(config.beta / (1.0F - config.alpha));
        }

        Verdict add(float liveProbability)
        {
            if (verdict_ != Verdict::Pending)
                return verdict_; // putusan membeku

            const float p = std::clamp(liveProbability, 1e-6F, 1.0F - 1e-6F);
            score_ += std::clamp(std::log(p / (1.0F - p)), -clip, clip); // LLR = logit(p), dipotong

            if (score_ >= upper)
                verdict_ = Verdict::Live;
            else if (score_ <= lower)
                verdict_ = Verdict::Spoof;
            return verdict_;
        }

        [[nodiscard]] Verdict verdict() const
        {
            return verdict_;
        }
        [[nodiscard]] float score() const
        {
            return score_;
        }

    private:
        float clip;
        float upper = 0.0F;
        float lower = 0.0F;
        float score_ = 0.0F;
        Verdict verdict_ = Verdict::Pending;
    };

    // Classifier: satu observasi
    class Classifier
    {
    public:
        Classifier(Gpu::GpuContext &gpu,
                   Preprocess::WarpContext &warp,
                   std::filesystem::path const &modelPath,
                   Preprocess::FrameSize source);

        // Crop 80x80 dari frame memakai `transform` (landmark -> kTemplate), lalu probabilitas 0..1
        // bahwa wajah itu ASLI.
        [[nodiscard]] float realProbability(Gpu::Nv12Frame const &frame,
                                            Preprocess::SimilarityTransform2D const &transform);

        // Crop 80x80 yang terakhir masuk model (dibaca balik dari GPU), untuk bukti foto spoof.
        [[nodiscard]] Common::ImageRgb8 inputImage(Gpu::GpuContext &gpu) const;

    private:
        Preprocess::WarpPreprocessor preprocessor;
        Inference::OnnxModel model;
    };
}