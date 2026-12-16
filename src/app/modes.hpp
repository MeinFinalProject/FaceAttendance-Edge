#pragma once
// Semua mode program. main.cpp hanya memilih mode; isinya ada di *_mode.cpp.
#include <filesystem>
#include "common/paths.hpp"
#include "ui/view.hpp"

namespace FaceRuntime::App
{
    // ---- Folder (semua di bawah DataDirectory(), di luar folder build) ----
    inline std::filesystem::path EnrollDirectory()
    {
        return Common::DataDirectory() / "enroll";
    }
    inline std::filesystem::path RecordingDirectory()
    {
        return Common::DataDirectory() / "recordings";
    }
    inline std::filesystem::path ResultDirectory()
    {
        return Common::DataDirectory() / "results";
    }
    // Bagian 2: database lokal (outbox + galeri dari server) dan identitas perangkat.
    inline std::filesystem::path EdgeDatabasePath()
    {
        return Common::DataDirectory() / "edge.db";
    }
    inline std::filesystem::path DeviceConfigPath()
    {
        return Common::DataDirectory() / "device.json";
    }

    // Folder models disalin CMake ke samping .exe setiap build.
    std::filesystem::path ModelDirectory();

    // Pilihan yang berlaku untuk semua mode kamera, dibaca SEKALI di main.cpp dari baris perintah
    // (--headless / --window) atau dari menu (v).
    struct RunOptions
    {
        // Window = jendela berisi gambar kamera dan hasil pipeline (demo, mengecek posisi kamera).
        // Headless = hanya konsol: lebih ringan, dipakai untuk pengujian.
        Ui::ViewMode view = Ui::ViewMode::Window;
    };

    // ---- Mode ----
    void RunEnroll(RunOptions const &options);         // daftar wajah: NRP + 5 pose, berulang untuk banyak orang
    void RunRecord(RunOptions const &options);         // rekam video uji .nv12 (+ catatan skenario)
    void RunGalleryList();                             // tampilkan siapa saja yang sudah terdaftar
    void RunLive(int seconds, RunOptions const &options); // pipeline penuh dari kamera (0 = sampai tekan q)
    // Pipeline penuh dari file .nv12 atau semua .nv12 di folder. Bawaannya headless (pengujian); jendela hanya
    // bila diminta tegas dengan --window, misalnya untuk demo dari rekaman tanpa kamera.
    void RunReplay(std::filesystem::path const &path, Ui::ViewMode view = Ui::ViewMode::Headless);
    void RunUpload();                                  // kirim pendaftaran di data/enroll ke server
}
