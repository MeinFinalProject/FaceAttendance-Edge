#pragma once
// Pengaturan lapisan aplikasi (mode daftar, rekam, live, dan tampilan) di SATU tempat.
//
// Peta semua pengaturan Edge:
//   Pipeline::Config         parameter visi: ambang, SPRT, lebar wajah minimum   (vision/pipeline.hpp)
//   CameraConfig             resolusi, fps, memori GPU/CPU                       (capture/camera.hpp)
//   Sync::Routes, Settings   jalur API backend, batch, jeda, timeout             (sync/sync_config.hpp)
//   Ui::Settings             ukuran jendela, huruf, warna latar                  (ui/ui_config.hpp)
//   App::Settings            file ini
//   data/device.json         alamat server + token (beda per perangkat, tidak masuk git)
//   variabel FACE_*          penimpaan sementara untuk percobaan (lihat run_mode.cpp)
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace FaceRuntime::App::Settings
{
    namespace Enroll
    {
        inline constexpr float MinDetectionScore = 0.60F; // di bawah ini: peringatan "wajah kurang jelas"
        inline constexpr float MinPoseSimilarity = 0.30F; // pose vs frontal di bawah ini: orangnya berganti?
        inline constexpr int CaptureAttempts = 60;        // frame yang dicoba setelah Enter (~2 detik pada 30 fps)
        // Lebar wajah minimum dan ambang "mirip orang lain" sengaja TIDAK di sini: keduanya diambil dari
        // Pipeline::Config (minFaceWidth, acceptSimilarity), supaya daftar dan live memakai angka yang sama.
    }

    namespace Record
    {
        inline constexpr std::uint64_t GiB = 1024ull * 1024 * 1024;
        inline constexpr std::uint64_t WarnFreeBytes = 5 * GiB; // di bawah ini: peringatan sebelum mulai
        inline constexpr std::uint64_t StopFreeBytes = 1 * GiB; // di bawah ini: rekaman dihentikan otomatis
    }

    namespace Live
    {
        inline constexpr auto DrainTimeout = std::chrono::seconds(5);  // live ditutup: sisa outbox dikirim paling lama segini
        inline constexpr auto StatusRefresh = std::chrono::seconds(1); // isi outbox dihitung ulang untuk layar
    }

    namespace Preview
    {
        inline constexpr std::uint32_t Width = 640;                       // lebar gambar ke jendela (tinggi ikut rasio)
        inline constexpr auto MinInterval = std::chrono::milliseconds(33); // paling sering ~30 gambar per detik
        inline constexpr std::size_t LogLines = 6;                         // baris peristiwa terakhir di panel
    }
}
