#pragma once
// SELURUH alur satu frame: deteksi (SCRFD) -> tracking (ByteTrack) -> liveness (SPRT) -> identitas (ArcFace).
// Satu-satunya gerbang: wajah harus selebar Config::minFaceWidth sebelum liveness dan ArcFace mengamatinya.
#include <array>
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "capture/frame_source.hpp"
#include "common/image.hpp"
#include "common/types.hpp"
#include "gpu/gpu_context.hpp"
#include "vision/models/arcface.hpp"
#include "vision/models/liveness.hpp"
#include "vision/models/scrfd.hpp"
#include "vision/preprocess/warp.hpp"
#include "vision/tracking/byte_tracker.hpp"

namespace FaceRuntime::Pipeline
{
    // Lokasi file model relatif terhadap folder models (di samping .exe).
    inline constexpr char const *kScrfdModel = "insightface/buffalo_l/det_10g.onnx";
    inline constexpr char const *kArcFaceModel = "insightface/buffalo_l/w600k_r50.onnx";
    inline constexpr char const *kLivenessModel = "insightface/addons/liveness.onnx";
    inline constexpr char const *kEmbeddingModelName = "w600k_r50"; // dicatat bersama embedding hasil daftar

    // Pending    : liveness belum diputuskan (menunggu bukti dari frame berikutnya)
    // Live       : lolos liveness, mencari identitas
    // Identified : identitas terkunci (nrp terisi)
    // Spoof      : gagal liveness, permanen untuk tracklet ini
    enum class Status
    {
        Pending,
        Live,
        Identified,
        Spoof
    };

    inline char const *ToString(Status status)
    {
        switch (status)
        {
        case Status::Pending:
            return "Pending";
        case Status::Live:
            return "Live";
        case Status::Identified:
            return "Identified";
        case Status::Spoof:
            return "Spoof";
        }
        return "?";
    }

    // SEMUA parameter pipeline di satu tempat. Nilai bawaannya ada di struct
    // masing-masing modul; untuk mengubah, cukup isi Config di sini, misalnya:
    //   Pipeline::Config config;
    //   config.detection.nmsThreshold = 0.5F;
    //   FacePipeline pipeline(gpu, size, modelDir, config);
    struct Config
    {
        Scrfd::Options detection;             // confidence threshold 0,10; NMS IoU threshold 0,40
        Tracking::ByteTrackerConfig tracking; // high/low/new track threshold, match IoU, max lost frames
        Liveness::SprtConfig sprt;            // alpha, beta, c (llrClip)
        float acceptSimilarity = 0.40F;       // similarity threshold tau; yang dicocokkan = pemenang tertinggi di galeri

        // Lebar wajah minimum (piksel) sebelum liveness dan pengenalan mengamati sebuah tracklet.
        // Wajah yang lebih kecil tetap Pending dan tetap dilacak sampai mendekat. 0 = tanpa batas.
        // 80 px dipilih dari replay tiga rekaman uji (data/analysis/ANALISIS_UJI_20261209.md).
        float minFaceWidth = 80.0F;

        // Mode daftar: hanya wajah dengan skor deteksi setinggi ini yang dihitung. SCRFD sengaja dijalankan
        // dengan ambang rendah (0,10) demi ByteTrack; untuk daftar, deteksi palsu tidak boleh terpilih.
        float enrollMinScore = 0.50F;
    };

    struct FaceResult
    {
        int trackletId = 0;
        Common::BoxXyxy box;
        Status status = Status::Pending;
        std::string nrp;              // terisi bila Identified
        float similarity = -1.0F;     // cosine terbaik pada pencocokan terakhir (-1 = belum pernah)
        float liveScore = 0.0F;       // skor SPRT saat ini
        bool newlyIdentified = false; // true HANYA di frame saat tracklet ini baru menjadi Identified
        bool newlySpoof = false;      // true HANYA di frame saat liveness memutuskan tracklet ini palsu
        // Bukti foto, terisi hanya di frame "newly": crop 112x112 masukan ArcFace (Identified) atau
        // crop 80x80 masukan liveness (Spoof; wajah palsu tidak pernah sampai ke ArcFace).
        Common::ImageRgb8 evidence;
    };

    // Hasil satu pengambilan pose saat daftar wajah.
    struct EnrollCapture
    {
        std::vector<float> embedding; // 512 angka, sudah L2-normalized
        Common::FaceDetection face;   // wajah terbesar di frame (yang dipakai)
        std::size_t facesInFrame = 0; // >1 berarti ada orang lain ikut masuk frame
        Common::ImageRgb8 crop;       // crop 112x112 yang benar-benar masuk ArcFace
        Common::ImageRgb8 frame;      // frame kamera utuh (RGB) untuk arsip
    };

    class FacePipeline
    {
    public:
        FacePipeline(Gpu::GpuContext &gpu,
                     Preprocess::FrameSize source,
                     std::filesystem::path const &modelDir, // berisi insightface/buffalo_l dan insightface/addons
                     Config config = {});
        FacePipeline(FacePipeline const &) = delete;
        FacePipeline &operator=(FacePipeline const &) = delete;

        // Satu frame dari awal sampai akhir. Tidak menyentuh kamera: frame datang dari FrameSource mana pun.
        [[nodiscard]] std::vector<FaceResult> process(Capture::Frame const &frame);

        // Mode daftar (tampilan): wajah dengan skor >= enrollMinScore, yang TERBESAR lebih dulu. Hanya SCRFD,
        // tanpa ArcFace dan tanpa baca-balik, jadi cukup ringan untuk dipanggil setiap frame.
        [[nodiscard]] std::vector<Common::FaceDetection> detectForEnrollment(Capture::Frame const &frame);

        // Mode daftar: ambil wajah TERBESAR di frame, hitung embedding-nya, dan kembalikan bersama
        // crop dan frame utuhnya. Tidak menambah apa pun ke galeri (itu tugas pemanggil + storage/).
        // std::nullopt bila tidak ada wajah.
        [[nodiscard]] std::optional<EnrollCapture> captureForEnrollment(Capture::Frame const &frame);

        // Ganti galeri. Aman dipanggil dari thread lain (bagian 2: thread sinkronisasi mengunduh galeri
        // baru); galeri benar-benar ditukar di awal process() berikutnya.
        void replaceGallery(ArcFace::Gallery gallery);

        [[nodiscard]] std::size_t gallerySize() const
        {
            return gallery_.size();
        }

        [[nodiscard]] Config const &config() const
        {
            return config_;
        }

    private:
        // Keadaan verifikasi satu tracklet.
        struct Verification
        {
            explicit Verification(Liveness::SprtConfig const &config) : sprt(config) {}

            Liveness::Sprt sprt;
            Status status = Status::Pending;
            std::string nrp;
            float similarity = -1.0F;
        };

        void observe(Gpu::Nv12Frame const &nv12,
                     std::array<Common::Point2f, 5> const &landmarks,
                     Verification &verification);

        Gpu::GpuContext &gpu_;
        Config config_;
        Preprocess::WarpContext warp_;
        Scrfd::Detector detector_;
        Liveness::Classifier liveness_;
        ArcFace::Embedder arcFace_;
        Preprocess::WarpPreprocessor frameImage_; // frame utuh -> RGB, hanya untuk foto saat daftar
        Tracking::ByteTracker tracker_;
        ArcFace::Gallery gallery_;
        std::unordered_map<int, Verification> verifications_;

        std::mutex galleryMutex_;
        std::optional<ArcFace::Gallery> pendingGallery_;
    };
}
