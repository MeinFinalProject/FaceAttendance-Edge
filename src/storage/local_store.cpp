#include "local_store.hpp"
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <cstring>
#include <set>
#include <stdexcept>
#include <utility>
#include "common/clock.hpp"
#include "vision/models/arcface.hpp"

namespace FaceRuntime::Storage
{
    namespace
    {
        // Skema. "IF NOT EXISTS" membuat konstruktor aman dipanggil berulang kali.
        constexpr char const *kSchema = R"sql(
CREATE TABLE IF NOT EXISTS outbox_presensi (
    event_id        TEXT PRIMARY KEY,
    kind            TEXT NOT NULL DEFAULT 'identified' CHECK (kind IN ('identified', 'spoof')),
    nrp             TEXT NOT NULL,
    occurred_at     TEXT NOT NULL,
    similarity      REAL NOT NULL,
    live_score      REAL NOT NULL,
    tracklet_id     INTEGER NOT NULL,
    gallery_version TEXT NOT NULL,
    evidence_jpeg   BLOB NOT NULL,
    status          TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'sent', 'rejected')),
    attempts        INTEGER NOT NULL DEFAULT 0,
    next_attempt_at TEXT NOT NULL,
    created_at      TEXT NOT NULL,
    acked_at        TEXT,
    reject_reason   TEXT
);
CREATE INDEX IF NOT EXISTS outbox_due ON outbox_presensi (status, next_attempt_at);

CREATE TABLE IF NOT EXISTS galeri_meta (
    id           INTEGER PRIMARY KEY CHECK (id = 1),
    version      TEXT NOT NULL,
    etag         TEXT NOT NULL,
    model_sha256 TEXT NOT NULL,
    fetched_at   TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS galeri_entry (
    nrp       TEXT NOT NULL,
    pose      TEXT NOT NULL CHECK (pose IN ('frontal', 'right', 'left', 'up', 'down')),
    embedding BLOB NOT NULL CHECK (length(embedding) = 2048),
    PRIMARY KEY (nrp, pose)
);
)sql";

        constexpr int kEmbeddingBytes = static_cast<int>(ArcFace::kEmbeddingSize * sizeof(float)); // 2048

        // Prepared statement dengan RAII: SQL dikompilasi sekali, nilai diisi lewat bind (bukan
        // disambung ke teks SQL, jadi aman dari SQL injection), lalu dibebaskan otomatis.
        class Statement
        {
        public:
            Statement(sqlite3 *db, char const *sql) : db_(db)
            {
                if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK)
                {
                    throw std::runtime_error(std::string("SQLite prepare: ") + sqlite3_errmsg(db));
                }
            }
            ~Statement() { sqlite3_finalize(stmt_); }
            Statement(Statement const &) = delete;
            Statement &operator=(Statement const &) = delete;

            // Indeks parameter SQLite mulai dari 1 (tanda ? pertama = 1).
            void bind(int index, std::string const &text)
            {
                check(sqlite3_bind_text(stmt_, index, text.c_str(), static_cast<int>(text.size()), SQLITE_TRANSIENT));
            }
            void bind(int index, double value) { check(sqlite3_bind_double(stmt_, index, value)); }
            void bind(int index, int value) { check(sqlite3_bind_int(stmt_, index, value)); }
            void bindBlob(int index, void const *data, int bytes)
            {
                check(sqlite3_bind_blob(stmt_, index, data, bytes, SQLITE_TRANSIENT));
            }

            // true = ada baris hasil (SELECT); false = selesai.
            bool step()
            {
                const int rc = sqlite3_step(stmt_);
                if (rc == SQLITE_ROW)
                    return true;
                if (rc == SQLITE_DONE)
                    return false;
                throw std::runtime_error(std::string("SQLite step: ") + sqlite3_errmsg(db_));
            }
            // Pakai ulang statement yang sama untuk baris berikutnya (nilai lama dibuang).
            void reset()
            {
                sqlite3_reset(stmt_);
                sqlite3_clear_bindings(stmt_);
            }

            // Kolom hasil mulai dari 0.
            [[nodiscard]] std::string text(int column) const
            {
                auto const *p = reinterpret_cast<char const *>(sqlite3_column_text(stmt_, column));
                return p == nullptr ? std::string() : std::string(p, static_cast<std::size_t>(sqlite3_column_bytes(stmt_, column)));
            }
            [[nodiscard]] double real(int column) const { return sqlite3_column_double(stmt_, column); }
            [[nodiscard]] std::int64_t integer(int column) const { return sqlite3_column_int64(stmt_, column); }
            [[nodiscard]] std::vector<std::uint8_t> blob(int column) const
            {
                auto const *p = static_cast<std::uint8_t const *>(sqlite3_column_blob(stmt_, column));
                const int bytes = sqlite3_column_bytes(stmt_, column);
                return p == nullptr ? std::vector<std::uint8_t>() : std::vector<std::uint8_t>(p, p + bytes);
            }

        private:
            void check(int rc) const
            {
                if (rc != SQLITE_OK)
                {
                    throw std::runtime_error(std::string("SQLite bind: ") + sqlite3_errmsg(db_));
                }
            }
            sqlite3 *db_;
            sqlite3_stmt *stmt_ = nullptr;
        };

        // Transaksi dengan RAII: BEGIN IMMEDIATE langsung mengambil hak menulis (tidak menunggu sampai
        // tulisan pertama), commit() menyimpan, dan bila keluar fungsi tanpa commit (misalnya ada
        // exception) semua perubahan dibatalkan. Seperti "semua atau tidak sama sekali".
        class Transaction
        {
        public:
            explicit Transaction(sqlite3 *db) : db_(db) { run("BEGIN IMMEDIATE"); }
            ~Transaction()
            {
                if (!done_)
                    sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
            }
            Transaction(Transaction const &) = delete;
            Transaction &operator=(Transaction const &) = delete;
            void commit()
            {
                run("COMMIT");
                done_ = true;
            }

        private:
            void run(char const *sql)
            {
                if (sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
                {
                    throw std::runtime_error(std::string("SQLite ") + sql + ": " + sqlite3_errmsg(db_));
                }
            }
            sqlite3 *db_;
            bool done_ = false;
        };
    }

    LocalStore::LocalStore(std::filesystem::path const &dbPath)
    {
        std::filesystem::create_directories(dbPath.parent_path());
        const std::u8string utf8 = dbPath.u8string(); // SQLite menerima path UTF-8
        if (sqlite3_open_v2(reinterpret_cast<char const *>(utf8.c_str()), &db_,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK)
        {
            const std::string message = db_ != nullptr ? sqlite3_errmsg(db_) : "tidak ada memori";
            sqlite3_close(db_);
            throw std::runtime_error("Gagal membuka " + dbPath.string() + ": " + message);
        }
        // WAL: penulis menambah ke berkas log terpisah, pembaca tetap membaca versi lama -> tidak saling blokir.
        exec("PRAGMA journal_mode = WAL");
        // FULL: setiap COMMIT menunggu data benar-benar sampai disk -> catatan selamat walau listrik padam.
        exec("PRAGMA synchronous = FULL");
        // Thread lain sedang menulis? tunggu sampai 5 detik, jangan langsung gagal "database is locked".
        exec("PRAGMA busy_timeout = 5000");
        exec(kSchema);
    }

    LocalStore::~LocalStore()
    {
        sqlite3_close(db_);
    }

    void LocalStore::exec(char const *sql) const
    {
        char *error = nullptr;
        if (sqlite3_exec(db_, sql, nullptr, nullptr, &error) != SQLITE_OK)
        {
            std::string message = error != nullptr ? error : "?";
            sqlite3_free(error);
            throw std::runtime_error("SQLite: " + message);
        }
    }

    // ------------------------------------------------------------------ galeri

    std::size_t LocalStore::load(ArcFace::Gallery &into) const
    {
        Statement query(db_, "SELECT nrp, embedding FROM galeri_entry ORDER BY nrp, pose");
        std::set<std::string> people;
        while (query.step())
        {
            const auto bytes = query.blob(1);
            std::vector<float> embedding(ArcFace::kEmbeddingSize);
            std::memcpy(embedding.data(), bytes.data(), std::min(bytes.size(), embedding.size() * sizeof(float)));
            std::string nrp = query.text(0);
            people.insert(nrp);
            into.add(std::move(nrp), std::move(embedding));
        }
        return people.size();
    }

    void LocalStore::replaceGallery(GalleryMeta const &meta, std::vector<GalleryRow> const &rows)
    {
        Transaction transaction(db_);
        exec("DELETE FROM galeri_entry");

        Statement insert(db_, "INSERT INTO galeri_entry (nrp, pose, embedding) VALUES (?, ?, ?)");
        for (auto const &row : rows)
        {
            if (row.embedding.size() != ArcFace::kEmbeddingSize)
            {
                throw std::invalid_argument("Embedding galeri tidak 512 angka: " + row.nrp);
            }
            insert.bind(1, row.nrp);
            insert.bind(2, row.pose);
            insert.bindBlob(3, row.embedding.data(), kEmbeddingBytes); // float32 little-endian apa adanya
            insert.step();
            insert.reset();
        }

        Statement upsert(db_, "INSERT OR REPLACE INTO galeri_meta (id, version, etag, model_sha256, fetched_at) "
                              "VALUES (1, ?, ?, ?, ?)");
        upsert.bind(1, meta.version);
        upsert.bind(2, meta.etag);
        upsert.bind(3, meta.modelSha256);
        upsert.bind(4, meta.fetchedAt);
        upsert.step();

        transaction.commit();
    }

    std::optional<GalleryMeta> LocalStore::galleryMeta() const
    {
        Statement query(db_, "SELECT version, etag, model_sha256, fetched_at FROM galeri_meta WHERE id = 1");
        if (!query.step())
        {
            return std::nullopt;
        }
        return GalleryMeta{query.text(0), query.text(1), query.text(2), query.text(3)};
    }

    // ------------------------------------------------------------------ outbox

    void LocalStore::enqueue(AttendanceEvent const &event)
    {
        const std::string now = Common::UtcNowIso();
        Statement insert(db_, "INSERT INTO outbox_presensi (event_id, kind, nrp, occurred_at, similarity, live_score, "
                              "tracklet_id, gallery_version, evidence_jpeg, next_attempt_at, created_at) "
                              "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        insert.bind(1, event.eventId);
        insert.bind(2, event.kind);
        insert.bind(3, event.nrp);
        insert.bind(4, event.occurredAt);
        insert.bind(5, static_cast<double>(event.similarity));
        insert.bind(6, static_cast<double>(event.liveScore));
        insert.bind(7, event.trackletId);
        insert.bind(8, event.galleryVersion);
        insert.bindBlob(9, event.evidenceJpeg.data(), static_cast<int>(event.evidenceJpeg.size()));
        insert.bind(10, now); // jatuh tempo sekarang: agen boleh langsung mengirim
        insert.bind(11, now);
        insert.step(); // satu INSERT tanpa BEGIN = satu transaksi otomatis
    }

    std::vector<AttendanceEvent> LocalStore::dueBatch(int limit) const
    {
        Statement query(db_, "SELECT event_id, nrp, occurred_at, similarity, live_score, tracklet_id, "
                             "gallery_version, evidence_jpeg, attempts, kind FROM outbox_presensi "
                             "WHERE status = 'pending' AND next_attempt_at <= ? "
                             "ORDER BY created_at LIMIT ?");
        query.bind(1, Common::UtcNowIso());
        query.bind(2, limit);

        std::vector<AttendanceEvent> batch;
        while (query.step())
        {
            AttendanceEvent e;
            e.eventId = query.text(0);
            e.nrp = query.text(1);
            e.occurredAt = query.text(2);
            e.similarity = static_cast<float>(query.real(3));
            e.liveScore = static_cast<float>(query.real(4));
            e.trackletId = static_cast<int>(query.integer(5));
            e.galleryVersion = query.text(6);
            e.evidenceJpeg = query.blob(7);
            e.attempts = static_cast<int>(query.integer(8));
            e.kind = query.text(9);
            batch.push_back(std::move(e));
        }
        return batch;
    }

    void LocalStore::markSent(std::vector<std::string> const &eventIds)
    {
        Transaction transaction(db_);
        Statement update(db_, "UPDATE outbox_presensi SET status = 'sent', acked_at = ? WHERE event_id = ?");
        const std::string now = Common::UtcNowIso();
        for (auto const &id : eventIds)
        {
            update.bind(1, now);
            update.bind(2, id);
            update.step();
            update.reset();
        }
        transaction.commit();
    }

    void LocalStore::markRejected(std::string const &eventId, std::string const &reason)
    {
        Statement update(db_, "UPDATE outbox_presensi SET status = 'rejected', acked_at = ?, reject_reason = ? "
                              "WHERE event_id = ?");
        update.bind(1, Common::UtcNowIso());
        update.bind(2, reason);
        update.bind(3, eventId);
        update.step();
    }

    void LocalStore::reschedule(std::vector<std::string> const &eventIds, std::chrono::milliseconds delay)
    {
        Transaction transaction(db_);
        Statement update(db_, "UPDATE outbox_presensi SET attempts = attempts + 1, next_attempt_at = ? "
                              "WHERE event_id = ?");
        const std::string next = Common::UtcIsoAfter(delay);
        for (auto const &id : eventIds)
        {
            update.bind(1, next);
            update.bind(2, id);
            update.step();
            update.reset();
        }
        transaction.commit();
    }

    OutboxCounts LocalStore::counts() const
    {
        Statement query(db_, "SELECT status, COUNT(*) FROM outbox_presensi GROUP BY status");
        OutboxCounts counts;
        while (query.step())
        {
            const std::string status = query.text(0);
            const std::int64_t n = query.integer(1);
            if (status == "pending")
                counts.pending = n;
            else if (status == "sent")
                counts.sent = n;
            else if (status == "rejected")
                counts.rejected = n;
        }
        return counts;
    }
}
