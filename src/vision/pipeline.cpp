#include "pipeline.hpp"
#include <stdexcept>
#include <utility>

namespace FaceRuntime::Pipeline
{
    namespace
    {
        // EstimateSimilarityTransform melempar runtime_error bila landmark degenerate: lewati saja.
        // (Kesalahan model tetap naik ke pemanggil.)
        bool TryEstimate(std::array<Common::Point2f, 5> const &landmarks,
                         std::array<Common::Point2f, 5> const &target,
                         Preprocess::SimilarityTransform2D &out)
        {
            try
            {
                out = Preprocess::EstimateSimilarityTransform(landmarks, target);
                return true;
            }
            catch (std::runtime_error const &)
            {
                return false;
            }
        }

        // Resep "tensor" frame utuh: ukuran sama dengan frame, nilai = rgb/255, tanpa geser.
        // Bukan input model; hanya cara memakai shader warp yang sudah terbukti untuk mengubah NV12 -> RGB.
        Preprocess::TensorSpec FrameImageSpec(Preprocess::FrameSize source)
        {
            return {"frame", source.width, source.height, 1.0F / 255.0F, 0.0F, Preprocess::OobMode::Clamp};
        }

        // Matriks identitas: piksel tujuan (x, y) mengambil piksel (x, y) yang sama di frame kamera.
        constexpr std::array<float, 6> kIdentity{1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F};
    }

    FacePipeline::FacePipeline(Gpu::GpuContext &gpu,
                               Preprocess::FrameSize source,
                               std::filesystem::path const &modelDir,
                               Config config)
        : gpu_(gpu),
          config_(config),
          warp_(gpu),
          detector_(gpu, warp_, modelDir / kScrfdModel, source, config.detection),
          liveness_(gpu, warp_, modelDir / kLivenessModel, source),
          arcFace_(gpu, warp_, modelDir / kArcFaceModel, source),
          frameImage_(gpu, warp_, source, FrameImageSpec(source)),
          tracker_(config.tracking)
    {
    }

    void FacePipeline::replaceGallery(ArcFace::Gallery gallery)
    {
        std::scoped_lock lock(galleryMutex_);
        pendingGallery_ = std::move(gallery);
    }

    // ----------------------------------------------------------------------
    // Satu frame dari awal sampai akhir.
    // ----------------------------------------------------------------------
    std::vector<FaceResult> FacePipeline::process(Capture::Frame const &frame)
    {
        {
            // Galeri baru (kalau ada) dipasang di sini, di antara dua frame, jadi tidak pernah berubah
            // di tengah pencocokan. Tracklet yang sudah Identified tidak diulang.
            std::scoped_lock lock(galleryMutex_);
            if (pendingGallery_)
            {
                gallery_ = std::move(*pendingGallery_);
                pendingGallery_.reset();
            }
        }

        auto const detections = detector_.detect(frame.nv12());
        auto const tracked = tracker_.update(detections);

        for (int id : tracked.removedIds)
        {
            verifications_.erase(id); // tracklet berakhir: buang keadaannya
        }

        std::vector<FaceResult> results;
        results.reserve(tracked.tracklets.size());
        for (auto const &tracklet : tracked.tracklets)
        {
            Verification &verification = verifications_.try_emplace(tracklet.id, config_.sprt).first->second;
            const Status before = verification.status;

            if (tracklet.detectionIndex >= 0) // -1 = tracklet hanya diprediksi Kalman, tidak ada landmark frame ini
            {
                auto const &detection = detections[static_cast<std::size_t>(tracklet.detectionIndex)];
                // Wajah terlalu kecil (masih jauh): lewati frame ini, tracklet tetap menunggu sampai mendekat.
                if (detection.box.width() >= config_.minFaceWidth)
                {
                    observe(frame.nv12(), detection.landmarks, verification);
                }
            }

            FaceResult result;
            result.trackletId = tracklet.id;
            result.box = tracklet.box;
            result.status = verification.status;
            result.nrp = verification.nrp;
            result.similarity = verification.similarity;
            result.liveScore = verification.sprt.score();
            result.newlyIdentified = before != Status::Identified && verification.status == Status::Identified;
            result.newlySpoof = before != Status::Spoof && verification.status == Status::Spoof;
            // embed()/realProbability() terakhir di observe() barusan adalah milik tracklet ini, jadi crop
            // yang dibaca balik pasti wajah tracklet ini. Sekali per orang, jadi biayanya kecil.
            if (result.newlyIdentified)
            {
                result.evidence = arcFace_.inputImage(gpu_);
            }
            else if (result.newlySpoof)
            {
                result.evidence = liveness_.inputImage(gpu_);
            }
            results.push_back(std::move(result));
        }
        return results;
    }

    // Satu tracklet, satu frame: liveness sampai ada putusan, lalu identitas sampai ada yang cocok.
    void FacePipeline::observe(Gpu::Nv12Frame const &nv12,
                               std::array<Common::Point2f, 5> const &landmarks,
                               Verification &verification)
    {
        Preprocess::SimilarityTransform2D transform;

        if (verification.status == Status::Pending)
        {
            if (!TryEstimate(landmarks, Liveness::kTemplate, transform))
            {
                return;
            }
            const auto verdict = verification.sprt.add(liveness_.realProbability(nv12, transform));
            if (verdict == Liveness::Verdict::Spoof)
                verification.status = Status::Spoof;
            else if (verdict == Liveness::Verdict::Live)
                verification.status = Status::Live;
        }

        if (verification.status == Status::Live) // mulai di frame yang sama saat baru lolos
        {
            if (!TryEstimate(landmarks, ArcFace::kTemplate, transform))
            {
                return;
            }
            const auto match = gallery_.match(arcFace_.embed(nv12, transform));
            verification.similarity = match.similarity;
            if (match.similarity >= config_.acceptSimilarity)
            {
                verification.status = Status::Identified;
                verification.nrp = match.nrp;
            }
        }
    }

    std::optional<EnrollCapture> FacePipeline::captureForEnrollment(Capture::Frame const &frame)
    {
        auto const detections = detector_.detect(frame.nv12());

        // SCRFD sengaja dijalankan dengan ambang rendah (0.1) demi ByteTrack. Untuk daftar, hanya wajah
        // yang yakin (skor >= 0.5) yang dihitung, supaya deteksi palsu tidak pernah terpilih.
        constexpr float kEnrollMinScore = 0.5F;

        // Wajah TERBESAR = orang yang paling dekat ke kamera = orang yang sedang didaftarkan.
        Common::FaceDetection const *largest = nullptr;
        std::size_t confidentFaces = 0;
        for (auto const &detection : detections)
        {
            if (detection.score < kEnrollMinScore)
            {
                continue;
            }
            ++confidentFaces;
            if (largest == nullptr || detection.box.area() > largest->box.area())
            {
                largest = &detection;
            }
        }

        Preprocess::SimilarityTransform2D transform;
        if (largest == nullptr || !TryEstimate(largest->landmarks, ArcFace::kTemplate, transform))
        {
            return std::nullopt;
        }

        EnrollCapture capture;
        capture.face = *largest;
        capture.facesInFrame = confidentFaces;
        capture.embedding = arcFace_.embed(frame.nv12(), transform);
        capture.crop = arcFace_.inputImage(gpu_);

        frameImage_.run(frame.nv12(), kIdentity);
        capture.frame = frameImage_.readbackImage(gpu_);
        return capture;
    }
}
