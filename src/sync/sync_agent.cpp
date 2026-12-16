#include "sync_agent.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include "common/clock.hpp"
#include "common/sha256.hpp"
#include "storage/local_store.hpp"
#include "sync/device_channel.hpp"
#include "sync/server_api.hpp"
#include "sync/sync_config.hpp"
#include "sync/wire_format.hpp"

namespace FaceRuntime::Sync
{
    using namespace std::chrono_literals;
    using winrt::Windows::Data::Json::JsonArray;
    using winrt::Windows::Data::Json::JsonObject;
    using winrt::Windows::Data::Json::JsonValue;
    using Clock = std::chrono::steady_clock;

    namespace
    {
        // Jeda kirim ulang: 1, 2, 4, 8, 16, 32, lalu 60 detik seterusnya, ditambah jitter 0-1 detik.
        // Jitter (acak kecil) supaya banyak Edge yang putus bersamaan tidak menyerbu server di detik yang sama.
        std::chrono::milliseconds Backoff(int attempts)
        {
            static thread_local std::mt19937 random{std::random_device{}()};
            std::uniform_int_distribution<int> jitter(0, 1000);
            const int seconds = std::min(Settings::BackoffMaxSeconds, 1 << std::clamp(attempts, 0, 6));
            return std::chrono::milliseconds(seconds * 1000 + jitter(random));
        }

        std::int64_t SteadyMs()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
        }

        void Log(std::string const &text)
        {
            std::cout << ("[sinkron] " + text + "\n") << std::flush; // satu string = tidak tercampur baris thread lain
        }

        JsonValue Text(std::string const &value)
        {
            return JsonValue::CreateStringValue(winrt::to_hstring(value));
        }

        // Isi string bernama `name`; "" bila tidak ada atau bukan string (GetNamedString melempar bila
        // nilainya ada tetapi tipenya lain, misalnya null).
        std::string Str(JsonObject const &object, wchar_t const *name)
        {
            if (!object.HasKey(name) || object.GetNamedValue(name).ValueType() != winrt::Windows::Data::Json::JsonValueType::String)
            {
                return {};
            }
            return winrt::to_string(object.GetNamedString(name));
        }

        // ------------------------------------------------------------ tugas 1: kirim presensi

        std::string BatchJson(std::vector<Storage::AttendanceEvent> const &batch)
        {
            JsonArray events;
            for (auto const &e : batch)
            {
                JsonObject o;
                o.SetNamedValue(L"event_id", Text(e.eventId));
                o.SetNamedValue(L"kind", Text(e.kind));
                o.SetNamedValue(L"nrp", Text(e.nrp));
                o.SetNamedValue(L"occurred_at", Text(e.occurredAt));
                o.SetNamedValue(L"similarity", JsonValue::CreateNumberValue(e.similarity));
                o.SetNamedValue(L"live_score", JsonValue::CreateNumberValue(e.liveScore));
                o.SetNamedValue(L"tracklet_id", JsonValue::CreateNumberValue(e.trackletId));
                o.SetNamedValue(L"gallery_version", Text(e.galleryVersion));
                o.SetNamedValue(L"evidence_jpeg", Text(Base64Encode(e.evidenceJpeg)));
                events.Append(o);
            }
            JsonObject root;
            root.SetNamedValue(L"events", events);
            return winrt::to_string(root.Stringify());
        }

        enum class SendResult
        {
            Idle,     // tidak ada yang perlu dikirim
            Done,     // batch terjawab (diterima/ditolak); mungkin masih ada batch berikutnya
            Retry,    // gagal sementara; sudah dijadwalkan ulang
            AuthError // token ditolak
        };

        SendResult SendOneBatch(Storage::LocalStore &store, ServerApi &api)
        {
            const auto batch = store.dueBatch(Settings::BatchLimit);
            if (batch.empty())
            {
                return SendResult::Idle;
            }
            std::vector<std::string> ids;
            int attempts = 0;
            for (auto const &e : batch)
            {
                ids.push_back(e.eventId);
                attempts = std::max(attempts, e.attempts);
            }

            const HttpResult response = api.postJson(Routes::AttendanceEvents, BatchJson(batch));

            if (response.status == 200)
            {
                JsonObject body;
                if (!JsonObject::TryParse(winrt::to_hstring(response.body), body))
                {
                    store.reschedule(ids, Backoff(attempts)); // jawaban rusak: anggap gagal sementara
                    return SendResult::Retry;
                }
                std::vector<std::string> sent;
                std::set<std::string> answered;
                int rejected = 0;
                for (auto const &item : body.GetNamedArray(L"receipts", JsonArray()))
                {
                    const JsonObject receipt = item.GetObject();
                    const std::string id = Str(receipt, L"event_id");
                    const std::string result = Str(receipt, L"result");
                    answered.insert(id);
                    if (result == "accepted" || result == "duplicate")
                    {
                        sent.push_back(id);
                    }
                    else if (result == "rejected")
                    {
                        const std::string reason = Str(receipt, L"reason");
                        store.markRejected(id, reason.empty() ? "rejected" : reason);
                        ++rejected;
                    }
                }
                store.markSent(sent);
                // Catatan yang tidak disebut di jawaban: biarkan pending, coba lagi nanti.
                std::vector<std::string> missing;
                for (auto const &id : ids)
                {
                    if (answered.count(id) == 0)
                        missing.push_back(id);
                }
                if (!missing.empty())
                {
                    store.reschedule(missing, Backoff(attempts));
                }
                Log("terkirim " + std::to_string(sent.size()) + ", ditolak " + std::to_string(rejected));
                return SendResult::Done;
            }
            if (response.status == 400)
            {
                for (auto const &id : ids)
                {
                    store.markRejected(id, "batch_400"); // bentuk batch salah: mengulang tidak akan menolong
                }
                Log("batch ditolak server (400), " + std::to_string(ids.size()) + " catatan ditandai rejected");
                return SendResult::Done;
            }
            if (response.status == 401 || response.status == 403)
            {
                return SendResult::AuthError;
            }
            if ((response.status == 429 || response.status == 503) && response.retryAfterSeconds >= 0)
            {
                // Retry-After = jeda MINIMAL yang diminta server, bukan jeda tetap. Diambil yang lebih panjang
                // dari itu dan backoff biasa, supaya bila server terus menjawab 503, jedanya tetap tumbuh
                // 1, 2, 4 ... 60 detik dan tidak terjebak "1, 1, 1, ..." selamanya.
                store.reschedule(ids, std::max<std::chrono::milliseconds>(std::chrono::seconds(response.retryAfterSeconds),
                                                                          Backoff(attempts)));
                return SendResult::Retry;
            }
            store.reschedule(ids, Backoff(attempts)); // jaringan putus, timeout, 5xx
            return SendResult::Retry;
        }

        // ------------------------------------------------------------ tugas 2: perbarui galeri

        // true bila galeri baru dipasang.
        bool RefreshGallery(Storage::LocalStore &store, ServerApi &api, std::string const &modelSha256,
                            SyncAgent::GalleryHandler const &onGallery, bool &authError)
        {
            const auto meta = store.galleryMeta();
            const HttpResult response = api.get(Routes::Gallery, meta ? meta->etag : std::string());
            if (response.status == 304)
            {
                return false; // galeri tidak berubah
            }
            if (response.status == 401 || response.status == 403)
            {
                authError = true;
                return false;
            }
            if (response.status != 200)
            {
                Log("galeri belum bisa diambil (status " + std::to_string(response.status) + "), menunggu reconcile");
                return false;
            }

            // Periksa SEMUANYA dulu. Satu saja salah -> tolak seluruh galeri, galeri lama tetap dipakai.
            JsonObject body;
            if (!JsonObject::TryParse(winrt::to_hstring(response.body), body) ||
                body.GetNamedNumber(L"schema", 0) != 1)
            {
                Log("galeri ditolak: bukan schema 1");
                return false;
            }
            const std::string version = Str(body, L"version");
            const std::string sha = Str(body, L"model_sha256");
            if (sha != modelSha256)
            {
                Log("galeri ditolak: model_sha256 server berbeda dengan model ArcFace di Edge ini");
                return false;
            }
            static const std::set<std::string> kPoses{"frontal", "right", "left", "up", "down"};
            std::vector<Storage::GalleryRow> rows;
            for (auto const &item : body.GetNamedArray(L"entries", JsonArray()))
            {
                const JsonObject entry = item.GetObject();
                Storage::GalleryRow row{Str(entry, L"nrp"), Str(entry, L"pose"), {}};
                auto embedding = EmbeddingFromBase64(Str(entry, L"embedding"));
                if (row.nrp.empty() || kPoses.count(row.pose) == 0 || !embedding)
                {
                    Log("galeri ditolak: entri rusak (" + row.nrp + " " + row.pose + ")");
                    return false;
                }
                row.embedding = std::move(*embedding);
                rows.push_back(std::move(row));
            }

            Storage::GalleryMeta fresh{version, response.etag.empty() ? "\"" + version + "\"" : response.etag,
                                       sha, Common::UtcNowIso()};
            store.replaceGallery(fresh, rows); // simpan dulu (satu transaksi) ...

            ArcFace::Gallery gallery; // ... baru tukar galeri di RAM
            std::set<std::string> people;
            for (auto &row : rows)
            {
                people.insert(row.nrp);
                gallery.add(row.nrp, std::move(row.embedding));
            }
            onGallery(std::move(gallery));
            Log("galeri " + version + " dipasang: " + std::to_string(people.size()) + " orang");
            return true;
        }

        // ------------------------------------------------------------ tugas 3: status perangkat

        std::string StatusJson(Storage::LocalStore const &store, std::int64_t lastFrameMs)
        {
            const auto counts = store.counts();
            const auto meta = store.galleryMeta();
            JsonObject o;
            o.SetNamedValue(L"type", Text("status"));
            o.SetNamedValue(L"app_state", Text("running"));
            o.SetNamedValue(L"gallery_version", Text(meta ? meta->version : "local"));
            o.SetNamedValue(L"pending", JsonValue::CreateNumberValue(static_cast<double>(counts.pending)));
            o.SetNamedValue(L"rejected", JsonValue::CreateNumberValue(static_cast<double>(counts.rejected)));
            const double age = lastFrameMs < 0 ? -1.0 : static_cast<double>(SteadyMs() - lastFrameMs);
            o.SetNamedValue(L"last_frame_age_ms", JsonValue::CreateNumberValue(age));
            return winrt::to_string(o.Stringify());
        }
    }

    SyncAgent::SyncAgent(DeviceConfig device,
                         std::filesystem::path dbPath,
                         std::filesystem::path arcFaceModel,
                         GalleryHandler onGallery)
        : device_(std::move(device)),
          dbPath_(std::move(dbPath)),
          arcFaceModel_(std::move(arcFaceModel)),
          onGallery_(std::move(onGallery)),
          thread_([this](std::stop_token stop)
                  { run(stop); })
    {
    }

    SyncAgent::~SyncAgent()
    {
        thread_.request_stop(); // jthread juga join() otomatis di destruktornya
    }

    void SyncAgent::noteFrame()
    {
        lastFrameMs_ = SteadyMs();
    }

    void SyncAgent::run(std::stop_token const &stop)
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded); // thread ini boleh menunggu async
        try
        {
            Storage::LocalStore store(dbPath_); // koneksi milik thread agen
            ServerApi api(device_);
            DeviceChannel channel(device_);
            const std::string modelSha256 = Common::FileSha256Hex(arcFaceModel_);

            bool fetchGallery = true; // sekali saat mulai, lalu hanya saat reconcile
            bool authError = false;
            int channelAttempts = 0;
            bool channelWasOpen = false;
            auto nextChannelTry = Clock::now();
            auto nextStatus = Clock::now();
            Log("mulai, server " + winrt::to_string(device_.serverUrl));

            while (!stop.stop_requested())
            {
                if (authError)
                {
                    // Token ditolak: berhenti bicara dengan server. Pencatatan lokal tetap jalan (thread pipeline).
                    Log("token perangkat ditolak server (401/403). Perbarui data/device.json lalu jalankan ulang.");
                    break;
                }

                // 1. kirim presensi: habiskan semua batch yang jatuh tempo
                SendResult sent = SendResult::Done;
                while (sent == SendResult::Done && !stop.stop_requested())
                {
                    sent = SendOneBatch(store, api);
                }
                if (sent == SendResult::AuthError)
                {
                    authError = true;
                    continue;
                }

                // 2. perbarui galeri
                if (channel.takeReconcile())
                {
                    fetchGallery = true;
                }
                if (fetchGallery)
                {
                    fetchGallery = false;
                    RefreshGallery(store, api, modelSha256, onGallery_, authError);
                }

                // 3. kanal WebSocket: sambung bila putus (dengan jeda), lapor status tiap 10 detik
                if (channelWasOpen && !channel.isOpen())
                {
                    Log("kanal terputus, menyambung ulang dengan jeda");
                    nextChannelTry = Clock::now() + Backoff(channelAttempts++);
                }
                const auto now = Clock::now();
                if (!channel.isOpen() && now >= nextChannelTry)
                {
                    if (channel.connect())
                    {
                        Log("kanal tersambung");
                        channelAttempts = 0;
                        nextStatus = now; // lapor segera: server langsung tahu versi galeri kita
                    }
                    else
                    {
                        nextChannelTry = now + Backoff(channelAttempts++);
                    }
                }
                if (channel.isOpen() && Clock::now() >= nextStatus)
                {
                    channel.send(StatusJson(store, lastFrameMs_.load())); // gagal = kanal ditandai putus
                    nextStatus = Clock::now() + Settings::StatusInterval;
                }
                channelWasOpen = channel.isOpen();

                // Tidur ±1 detik, tetapi bangun cepat bila diminta berhenti.
                for (auto slept = 0ms; slept < Settings::Tick && !stop.stop_requested(); slept += 100ms)
                {
                    std::this_thread::sleep_for(100ms);
                }
            }
        }
        catch (winrt::hresult_error const &e)
        {
            Log("berhenti karena galat Windows: " + winrt::to_string(e.message()));
        }
        catch (std::exception const &e)
        {
            Log(std::string("berhenti karena galat: ") + e.what());
        }
        winrt::uninit_apartment();
    }
}
