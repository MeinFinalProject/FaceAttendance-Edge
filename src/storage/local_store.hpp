#pragma once
// Penyimpanan lokal Edge (Tabel 3.3): satu berkas SQLite data/edge.db berisi tiga tabel.
//
//   outbox_presensi  catatan presensi yang menunggu / sudah dikirim ke server
//   galeri_meta      satu baris: versi galeri dari server, ETag, hash model pembuat embedding
//   galeri_entry     satu baris per pose per mahasiswa: embedding 512 float (2.048 byte)
//
// SQLite yang dipakai = SQLite bawaan Windows (winsqlite3.dll), jadi tidak ada pustaka luar.
//
// ATURAN THREAD: satu objek LocalStore = satu koneksi = dipakai SATU thread saja.
// Thread pipeline punya satu (menulis outbox), agen sinkronisasi punya satu lagi (mengirim dan
// memperbarui galeri). Mode WAL mengizinkan pembaca dan satu penulis bekerja bersamaan; bila dua
// penulis bertabrakan, yang datang belakangan menunggu (busy_timeout) alih-alih gagal.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include "storage/gallery_store.hpp"

struct sqlite3; // dari <winsqlite/winsqlite3.h>; cukup dideklarasikan di sini supaya header ini ringan

namespace FaceRuntime::Storage
{
    // Satu catatan presensi = satu baris outbox_presensi = satu objek di JSON kiriman.
    struct AttendanceEvent
    {
        std::string eventId;                    // UUIDv7, dibuat Edge
        std::string kind = "identified";        // "identified" (wajah asli dikenali) atau "spoof" (wajah palsu)
        std::string nrp;                        // identitas dari galeri; kosong untuk spoof
        std::string occurredAt;                 // waktu identitas terkunci (UTC, Common::UtcNowIso)
        float similarity = 0.0F;                // kemiripan cosine saat diputuskan
        float liveScore = 0.0F;                 // skor SPRT saat diputuskan
        int trackletId = 0;                     // tracklet asal (membantu menelusuri di CSV)
        std::string galleryVersion;             // versi galeri yang dipakai mencocokkan
        std::vector<std::uint8_t> evidenceJpeg; // bukti foto JPEG: crop masukan ArcFace / liveness
        int attempts = 0;                       // berapa kali sudah dicoba kirim (diisi dueBatch)
    };

    // Satu baris galeri_entry.
    struct GalleryRow
    {
        std::string nrp;
        std::string pose;             // frontal, right, left, up, down
        std::vector<float> embedding; // 512 angka, sudah L2-normalized oleh pembuatnya
    };

    // Isi galeri_meta.
    struct GalleryMeta
    {
        std::string version;     // versi galeri dari server, misalnya g-4c0a91d2e37b5f18
        std::string etag;        // header ETag dari server (dikirim balik sebagai If-None-Match)
        std::string modelSha256; // hash model yang membuat embedding
        std::string fetchedAt;   // kapan diunduh (UTC)
    };

    struct OutboxCounts
    {
        std::int64_t pending = 0;  // belum diterima server
        std::int64_t sent = 0;     // sudah dikonfirmasi server (accepted atau duplicate)
        std::int64_t rejected = 0; // ditolak server; tidak akan dikirim lagi
    };

    class LocalStore : public GalleryStore
    {
    public:
        // Buka (atau buat) berkas database, atur PRAGMA, dan buat tabel bila belum ada.
        explicit LocalStore(std::filesystem::path const &dbPath);
        ~LocalStore() override;
        LocalStore(LocalStore const &) = delete;
        LocalStore &operator=(LocalStore const &) = delete;

        // ---- galeri ----
        // Muat galeri_entry ke `into`. Kembalikan jumlah ORANG (bukan jumlah pose).
        std::size_t load(ArcFace::Gallery &into) const override;
        // Ganti seluruh galeri dalam SATU transaksi: kalau listrik padam di tengah, galeri lama utuh.
        void replaceGallery(GalleryMeta const &meta, std::vector<GalleryRow> const &rows);
        // Metadata galeri dari server; std::nullopt bila belum pernah mengunduh.
        [[nodiscard]] std::optional<GalleryMeta> galleryMeta() const;

        // ---- outbox ----
        // Tulis satu catatan baru (status pending, jatuh tempo sekarang).
        void enqueue(AttendanceEvent const &event);
        // Catatan pending yang sudah jatuh tempo, paling lama dulu, paling banyak `limit`.
        [[nodiscard]] std::vector<AttendanceEvent> dueBatch(int limit) const;
        // Server menerima (accepted / duplicate).
        void markSent(std::vector<std::string> const &eventIds);
        // Server menolak; tidak akan dikirim lagi.
        void markRejected(std::string const &eventId, std::string const &reason);
        // Gagal sementara: attempts + 1, coba lagi setelah `delay`.
        void reschedule(std::vector<std::string> const &eventIds, std::chrono::milliseconds delay);
        // Jumlah per status: dilaporkan lewat kanal WebSocket dan dipakai menghitung MDelivR.
        [[nodiscard]] OutboxCounts counts() const;

    private:
        void exec(char const *sql) const;

        sqlite3 *db_ = nullptr;
    };
}
