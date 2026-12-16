#pragma once
// Agen sinkronisasi: SATU thread latar belakang dengan tiga tugas yang dikerjakan
// bergiliran setiap putaran (±1 detik):
//
//   1. kirim presensi  : outbox_presensi (pending, jatuh tempo) -> POST /api/device/attendance-events
//   2. perbarui galeri : GET /api/device/gallery saat mulai dan setiap kali ada pesan reconcile
//   3. kanal WebSocket : laporan status tiap 10 detik; terima status_ack dan reconcile
//
// Thread ini punya koneksi SQLite SENDIRI dan tidak pernah memegang apa pun milik thread pipeline,
// kecuali satu jalur: galeri baru diserahkan lewat callback (FacePipeline::replaceGallery, yang aman
// dipanggil dari thread lain dan baru menukar galeri di antara dua frame).
// Akibatnya jaringan yang lambat atau putus tidak pernah menghambat pemrosesan frame.
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <thread>
#include "sync/device_config.hpp"
#include "vision/models/arcface.hpp"

namespace FaceRuntime::Sync
{
    class SyncAgent
    {
    public:
        using GalleryHandler = std::function<void(ArcFace::Gallery)>;

        // dbPath       : data/edge.db (berkas yang sama dengan milik thread pipeline, koneksi berbeda)
        // arcFaceModel : berkas w600k_r50.onnx, untuk mencocokkan model_sha256 galeri dari server
        // onGallery    : dipanggil (dari thread agen) setiap galeri baru lolos pemeriksaan
        SyncAgent(DeviceConfig device,
                  std::filesystem::path dbPath,
                  std::filesystem::path arcFaceModel,
                  GalleryHandler onGallery);
        ~SyncAgent(); // minta thread berhenti lalu tunggu sampai selesai (paling lama ±1 putaran + timeout HTTP)
        SyncAgent(SyncAgent const &) = delete;
        SyncAgent &operator=(SyncAgent const &) = delete;

        // Dipanggil thread pipeline setiap frame: sumber "umur frame terakhir" di laporan status.
        // Kalau angka ini terus membesar, kamera atau pipeline macet walau aplikasi masih hidup.
        void noteFrame();

    private:
        void run(std::stop_token const &stop);

        DeviceConfig device_;
        std::filesystem::path dbPath_;
        std::filesystem::path arcFaceModel_;
        GalleryHandler onGallery_;
        std::atomic<std::int64_t> lastFrameMs_{-1}; // waktu steady_clock (ms) frame terakhir; -1 = belum ada

        // jthread HARUS anggota terakhir: dibuat paling akhir (semua anggota lain sudah siap saat
        // thread mulai) dan dihancurkan paling awal (thread berhenti sebelum anggota lain hilang).
        std::jthread thread_;
    };
}
