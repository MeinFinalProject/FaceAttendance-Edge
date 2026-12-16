#pragma once
// Pengaturan agen sinkronisasi di SATU tempat: jalur API backend yang dipanggil Edge dan angka-angka
// perilaku agen. Yang TIDAK di sini:
//   - alamat server (http://host:port) dan token perangkat -> data/device.json, karena beda per perangkat
//   - parameter pipeline visi -> Pipeline::Config (src/vision/pipeline.hpp)
#include <chrono>

namespace FaceRuntime::Sync
{
    // Jalur API perangkat di backend, ditempel di belakang alamat server dari device.json.
    namespace Routes
    {
        inline constexpr wchar_t AttendanceEvents[] = L"/api/device/attendance-events"; // POST batch catatan presensi
        inline constexpr wchar_t Gallery[] = L"/api/device/gallery";                    // GET galeri (+ ETag)
        inline constexpr wchar_t Channel[] = L"/api/device/channel";                    // WebSocket status/reconcile
        inline constexpr wchar_t Enrollments[] = L"/api/device/enrollments";            // POST pendaftaran (mode unggah)
    }

    namespace Settings
    {
        inline constexpr int BatchLimit = 50;                                   // catatan per kiriman (batas yang sama di backend)
        inline constexpr auto Tick = std::chrono::seconds(1);                   // jeda antarputaran agen
        inline constexpr auto StatusInterval = std::chrono::seconds(10);        // laporan status lewat WebSocket
        inline constexpr auto HttpTimeout = std::chrono::seconds(15);           // satu permintaan HTTP paling lama
        inline constexpr auto ChannelConnectTimeout = std::chrono::seconds(10); // membuka WebSocket paling lama
        inline constexpr int BackoffMaxSeconds = 60;                            // jeda kirim ulang terpanjang
    }
}
