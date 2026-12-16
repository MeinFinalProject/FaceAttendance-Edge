#pragma once
// Kanal WebSocket perangkat (tugas ketiga agen sinkronisasi).
//
// HTTP = Edge bertanya, server menjawab; server tidak bisa memulai pembicaraan. WebSocket = satu
// sambungan yang tetap terbuka dan bisa dipakai dua arah, jadi server bisa "menyapa" Edge kapan saja,
// misalnya mengirim {"type":"reconcile"} saat galeri baru terbit. Edge juga memakainya untuk melapor
// status tiap 10 detik.
//
// Pesan dari server datang di thread milik Windows (bukan thread agen). Kelas ini hanya mencatatnya
// ke variabel atomik; agen membacanya di putaran berikutnya. Jadi tidak ada kerja berat di thread asing.
#include <atomic>
#include <chrono>
#include <string>
#include <winrt/Windows.Networking.Sockets.h>
#include "sync/device_config.hpp"
#include "sync/sync_config.hpp"

namespace FaceRuntime::Sync
{
    class DeviceChannel
    {
    public:
        explicit DeviceChannel(DeviceConfig const &config);
        ~DeviceChannel();
        DeviceChannel(DeviceChannel const &) = delete;
        DeviceChannel &operator=(DeviceChannel const &) = delete;

        // Sambungkan (blok paling lama `timeout`). true bila berhasil.
        bool connect(std::chrono::seconds timeout = Settings::ChannelConnectTimeout);
        // Kirim satu pesan teks. false bila gagal (kanal dianggap putus).
        bool send(std::string const &text);
        void close();

        [[nodiscard]] bool isOpen() const { return open_.load(); }
        // true SEKALI setelah server mengirim reconcile (lalu kembali false).
        [[nodiscard]] bool takeReconcile() { return reconcile_.exchange(false); }

    private:
        std::wstring url_; // ws://... atau wss://...
        std::wstring token_;
        winrt::Windows::Networking::Sockets::MessageWebSocket socket_{nullptr};
        // "Revoker" = pencabut langganan event. Dicabut sebelum socket lama ditutup, supaya event
        // Closed dari socket LAMA tidak menandai socket BARU sebagai putus.
        winrt::Windows::Networking::Sockets::MessageWebSocket::MessageReceived_revoker receivedRevoker_;
        winrt::Windows::Networking::Sockets::MessageWebSocket::Closed_revoker closedRevoker_;
        std::atomic<bool> open_{false};
        std::atomic<bool> reconcile_{false};
    };
}
