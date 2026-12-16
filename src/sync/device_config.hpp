#pragma once
// Identitas perangkat untuk bicara dengan server, dibaca dari data/device.json:
//
//   {
//     "server_url": "http://localhost:5080",
//     "token": "<token perangkat dari backend, 43 karakter>"
//   }
//
// Berkas ini ada di folder data/ (tidak di-commit) karena tokennya rahasia: siapa pun yang memegang
// token bisa mengirim presensi atas nama perangkat ini.
#include <filesystem>
#include <optional>
#include <string>

namespace FaceRuntime::Sync
{
    struct DeviceConfig
    {
        std::wstring serverUrl; // tanpa garis miring di akhir, misalnya http://localhost:5080
        std::wstring token;
    };

    // std::nullopt bila berkas tidak ada (Edge berjalan offline: catatan tetap ditulis ke outbox).
    // Melempar runtime_error bila berkas ada tetapi isinya rusak (lebih baik ketahuan sejak awal).
    [[nodiscard]] std::optional<DeviceConfig> LoadDeviceConfig(std::filesystem::path const &file);
}
