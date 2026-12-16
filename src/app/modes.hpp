#pragma once
// Semua mode program. main.cpp hanya memilih mode; isinya ada di *_mode.cpp.
#include <filesystem>
#include "common/paths.hpp"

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

    // ---- Mode ----
    void RunEnroll();                                  // daftar wajah: NRP + 5 pose, berulang untuk banyak orang
    void RunRecord();                                  // rekam video uji .nv12 (+ catatan skenario)
    void RunGalleryList();                             // tampilkan siapa saja yang sudah terdaftar
    void RunLive(int seconds);                         // pipeline penuh dari kamera (uji cepat)
    void RunReplay(std::filesystem::path const &path); // pipeline penuh dari file .nv12 atau semua .nv12 di folder
    void RunUpload();                                  // kirim pendaftaran di data/enroll ke server
}
