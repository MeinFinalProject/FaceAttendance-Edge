#pragma once
// Penghubung mode aplikasi dengan Ui::View ("presenter"):
//   1. kapan gambar baru dikirim (paling sering Settings::Preview::MinInterval, dan hanya bila ada yang melihat);
//   2. dari mana gambarnya (frame GPU lewat FrameSnapshot, atau frame NV12 di CPU untuk mode rekam);
//   3. bagaimana hasil pipeline menjadi kotak berwarna (StatusColor, ToBox).
// ui/ tidak tahu apa itu tracklet; vision/ tidak tahu apa itu jendela. Penerjemahnya hanya di sini.
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>
#include "capture/frame_source.hpp"
#include "gpu/gpu_context.hpp"
#include "ui/view.hpp"
#include "vision/pipeline.hpp"
#include "vision/preprocess/frame_snapshot.hpp"

namespace FaceRuntime::App
{
    // Empat warna yang dipakai semua mode, supaya artinya sama di mana pun: hijau = baik/dikenali,
    // kuning = perlu perhatian/sedang diperiksa, merah = bahaya/palsu, abu-abu = belum/bukan sasaran.
    namespace Palette
    {
        inline constexpr Ui::Color Good{60, 200, 90};
        inline constexpr Ui::Color Warn{250, 200, 40};
        inline constexpr Ui::Color Bad{235, 60, 55};
        inline constexpr Ui::Color Muted{160, 160, 160};
    }

    // Warna status tracklet: Pending abu-abu, Live kuning, Identified hijau, Spoof merah.
    [[nodiscard]] Ui::Color StatusColor(Pipeline::Status status);
    [[nodiscard]] Ui::Box ToBox(Common::BoxXyxy const &box, Ui::Color color, std::string label);
    // Label tracklet: "#4 3123600021 0.62", "#7 Live", "#2 Pending 1.8", "#9 SPOOF".
    [[nodiscard]] Ui::Box ToBox(Pipeline::FaceResult const &result);

    class Preview
    {
    public:
        // `gpu` boleh null bila semua frame datang dari CPU (mode rekam).
        Preview(Ui::View &view, Gpu::GpuContext *gpu, Preprocess::FrameSize source);

        // true = ada yang melihat DAN jeda minimum sudah lewat. Panggil sebelum membuat Scene.
        [[nodiscard]] bool due() const;

        // Scene berisi gambar kecil frame GPU (live, daftar). Panggil hanya bila due().
        [[nodiscard]] Ui::Scene fromGpu(Capture::Frame const &frame);
        // Scene berisi gambar kecil frame NV12 rapat di CPU (rekam). Panggil hanya bila due().
        [[nodiscard]] Ui::Scene fromNv12(std::vector<std::uint8_t> const &nv12);

        void show(Ui::Scene scene) { view_.show(std::move(scene)); }
        [[nodiscard]] Ui::View &view() { return view_; }

    private:
        Ui::Scene emptyScene();

        Ui::View &view_;
        Gpu::GpuContext *gpu_;
        Preprocess::FrameSize source_;
        std::unique_ptr<Preprocess::FrameSnapshot> snapshot_; // dibuat saat pertama dipakai
        std::chrono::steady_clock::time_point last_{};
    };

    // Beberapa baris peristiwa terakhir untuk panel jendela (yang paling lama dibuang).
    class EventLog
    {
    public:
        void add(std::string line);
        [[nodiscard]] std::vector<std::string> lines() const { return {lines_.begin(), lines_.end()}; }

    private:
        std::deque<std::string> lines_;
    };

    // Laju per detik yang dihaluskan (rata-rata bergerak eksponensial), untuk angka fps di judul.
    class RateMeter
    {
    public:
        void tick();
        [[nodiscard]] double perSecond() const { return rate_; }

    private:
        std::chrono::steady_clock::time_point last_{};
        double rate_ = 0.0;
    };

    // Tombol dari konsol ATAU dari jendela (yang mana pun lebih dulu). Enter = '\r'.
    bool KeyPressed(Ui::View &view, char &key);
}
