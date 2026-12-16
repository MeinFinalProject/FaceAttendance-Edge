// MODE LIVE dan REPLAY: pipeline penuh. Bedanya hanya sumber frame (kamera vs file .nv12).
// Keduanya menulis ke data/results/:
//   <nama>_<waktu>.csv          hasil per frame per tracklet (untuk metrik pengujian)
//   <nama>_<waktu>_bukti/       crop 112x112 JPEG tiap kali ada orang baru Identified
//
// Bagian 2 (OnlineSession): mode live juga menulis catatan presensi ke outbox SQLite (data/edge.db)
// dan menjalankan agen sinkronisasi bila data/device.json ada. Replay TIDAK melakukannya, kecuali
// diminta dengan FACE_REPLAY_OUTBOX=1 (khusus uji sinkronisasi: rekaman dipakai sebagai pembangkit
// catatan yang bisa diulang).
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include "app/app_config.hpp"
#include "app/console.hpp"
#include "app/modes.hpp"
#include "app/preview.hpp"
#include "app/results_csv.hpp"
#include "capture/camera_source.hpp"
#include "capture/raw_video.hpp"
#include "common/clock.hpp"
#include "common/image_io.hpp"
#include "common/text.hpp"
#include "common/uuid.hpp"
#include "gpu/gpu_context.hpp"
#include "storage/enrollment_store.hpp"
#include "storage/local_store.hpp"
#include "sync/device_config.hpp"
#include "sync/sync_agent.hpp"
#include "ui/view.hpp"
#include "vision/pipeline.hpp"

namespace FaceRuntime::App
{
    namespace
    {
        // Parameter percobaan dari variabel lingkungan (untuk replay berulang tanpa build ulang):
        //   FACE_MIN_FACE_WIDTH  -> Config::minFaceWidth      (piksel, default 80)
        //   FACE_TAU             -> Config::acceptSimilarity  (default 0.40)
        //   FACE_RESULT_TAG      -> ditaruh di nama file hasil, misalnya "w60"
        //   FACE_REPLAY_OUTBOX=1 -> replay ikut menulis outbox dan menjalankan agen (uji sinkronisasi)
        std::string Env(char const *name)
        {
            char *value = nullptr;
            std::size_t length = 0;
            if (_dupenv_s(&value, &length, name) != 0 || value == nullptr)
            {
                return {};
            }
            std::string text(value);
            std::free(value);
            return text;
        }

        Pipeline::Config ConfigFromEnvironment()
        {
            Pipeline::Config config;
            if (auto v = Env("FACE_MIN_FACE_WIDTH"); !v.empty())
                config.minFaceWidth = std::stof(v);
            if (auto v = Env("FACE_TAU"); !v.empty())
                config.acceptSimilarity = std::stof(v);
            std::cout << "Config: minFaceWidth " << Common::Fixed(config.minFaceWidth, 0) << " px, tau "
                      << Common::Fixed(config.acceptSimilarity, 2) << "\n";
            return config;
        }

        std::string ResultTag()
        {
            const std::string tag = Common::SafeName(Env("FACE_RESULT_TAG"));
            return tag == "tanpa-nama" ? std::string() : tag + "_";
        }

        // Muat galeri ke pipeline. Sumbernya:
        //   - galeri dari server (tabel galeri_entry) bila Edge ini pernah mengunduhnya;
        //   - selain itu folder data/enroll hasil mode daftar di laptop ini (cara kerja bagian 1).
        // `store` null = selalu dari data/enroll (replay biasa: hasil evaluasi tidak ikut berubah
        // walau galeri server berubah).
        void LoadGallery(Pipeline::FacePipeline &pipeline, Storage::LocalStore const *store)
        {
            ArcFace::Gallery gallery;
            std::size_t people = 0;
            if (store != nullptr && store->galleryMeta())
            {
                people = store->load(gallery);
                std::cout << "Galeri: " << people << " orang dari server (versi " << store->galleryMeta()->version << ")\n";
            }
            else
            {
                Storage::EnrollmentStore enroll(EnrollDirectory());
                people = enroll.load(gallery);
                std::cout << "Galeri: " << people << " orang dari " << enroll.root().string() << "\n";
            }
            pipeline.replaceGallery(std::move(gallery));
            if (people == 0)
            {
                std::cout << "[!] Galeri kosong: semua wajah akan berhenti di status Live (tidak dikenali).\n";
            }
        }

        // Bagian 2 untuk satu sesi pipeline: outbox lokal + agen sinkronisasi.
        // Urutan anggota penting: agent dihancurkan lebih dulu (anggota terakhir), baru store.
        struct OnlineSession
        {
            std::chrono::steady_clock::time_point nextCount{}; // statusLine(): kapan outbox dihitung ulang
            std::string cachedStatus;
            Storage::LocalStore store;               // koneksi milik thread pipeline: hanya menulis outbox
            std::unique_ptr<Sync::SyncAgent> agent; // null = offline (data/device.json tidak ada)

            explicit OnlineSession(Pipeline::FacePipeline &pipeline)
                : store(EdgeDatabasePath())
            {
                LoadGallery(pipeline, &store);
                if (auto device = Sync::LoadDeviceConfig(DeviceConfigPath()))
                {
                    // Galeri baru dari server -> pipeline. Dipanggil dari thread agen; replaceGallery aman
                    // untuk itu dan baru menukar galeri di awal frame berikutnya.
                    agent = std::make_unique<Sync::SyncAgent>(
                        *device, EdgeDatabasePath(), ModelDirectory() / Pipeline::kArcFaceModel,
                        [&pipeline](ArcFace::Gallery gallery)
                        { pipeline.replaceGallery(std::move(gallery)); });
                }
                else
                {
                    std::cout << "Offline: " << DeviceConfigPath().string()
                              << " tidak ada. Catatan presensi tetap disimpan di outbox lokal.\n";
                }
            }

            // Akhir sesi: beri agen paling lama Settings::Live::DrainTimeout untuk mengirim catatan terakhir,
            // lalu cetak isi outbox. Yang masih pending tetap aman di disk dan dikirim begitu live dibuka lagi.
            ~OnlineSession()
            {
                const auto deadline = std::chrono::steady_clock::now() + Settings::Live::DrainTimeout;
                while (agent && store.counts().pending > 0 && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                const auto counts = store.counts();
                std::cout << "Outbox: " << counts.pending << " pending, " << counts.sent << " terkirim, "
                          << counts.rejected << " ditolak\n";
            }

            void onFrame()
            {
                if (agent)
                    agent->noteFrame();
            }

            // Ringkasan untuk judul jendela, misalnya "outbox 2 pending, 15 terkirim". Isi outbox dihitung
            // paling sering Settings::Live::StatusRefresh sekali (satu query SQLite tiap frame tidak perlu).
            std::string statusLine()
            {
                const auto now = std::chrono::steady_clock::now();
                if (now >= nextCount)
                {
                    const auto counts = store.counts();
                    cachedStatus = "outbox " + std::to_string(counts.pending) + " pending, " +
                                   std::to_string(counts.sent) + " terkirim" +
                                   (counts.rejected > 0 ? ", " + std::to_string(counts.rejected) + " ditolak" : "") +
                                   (agent ? "" : " (offline)");
                    nextCount = now + Settings::Live::StatusRefresh;
                }
                return cachedStatus;
            }

            // Satu tracklet baru Identified = satu catatan presensi; baru Spoof = satu catatan peringatan
            // (tanpa NRP). Ditulis SEBELUM frame berikutnya diproses, jadi catatan sudah aman di disk
            // walau aplikasi tertutup sesaat kemudian.
            void record(Pipeline::FaceResult const &result)
            {
                Storage::AttendanceEvent event;
                event.eventId = Common::NewUuidV7();
                event.kind = result.newlySpoof ? "spoof" : "identified";
                event.nrp = result.newlySpoof ? "" : result.nrp;
                event.occurredAt = Common::UtcNowIso();
                event.similarity = result.similarity;
                event.liveScore = result.liveScore;
                event.trackletId = result.trackletId;
                const auto meta = store.galleryMeta();
                event.galleryVersion = meta ? meta->version : "local"; // "local" = galeri dari data/enroll
                event.evidenceJpeg = Common::EncodeJpeg(result.evidence);
                store.enqueue(event);
            }
        };

        // Satu layar mode live/replay: gambar + kotak tiap tracklet + judul + peristiwa terakhir.
        Ui::Scene LiveScene(Preview &preview, Capture::Frame const &frame,
                            std::vector<Pipeline::FaceResult> const &results, std::string title,
                            EventLog const &log)
        {
            Ui::Scene scene = preview.fromGpu(frame);
            for (auto const &result : results)
            {
                scene.boxes.push_back(ToBox(result));
            }
            scene.title = std::move(title);
            scene.lines = log.lines();
            return scene;
        }

        // Jalankan pipeline sampai sumber habis, waktu habis (maxSeconds <= 0 = tanpa batas), tombol q
        // (di konsol atau jendela), atau jendela ditutup.
        void RunPipeline(Capture::FrameSource &source,
                         Pipeline::FacePipeline &pipeline,
                         std::filesystem::path const &outputStem, // tanpa ekstensi
                         int maxSeconds,
                         OnlineSession *online, // null = tanpa outbox dan agen
                         Preview &preview)
        {
            ResultsCsv csv(outputStem.string() + ".csv");
            const std::filesystem::path evidenceDir = outputStem.string() + "_bukti";

            std::map<int, Pipeline::Status> lastStatus;
            std::vector<double> processMs;
            Capture::Frame frame;
            EventLog log;
            RateMeter fps;

            const auto start = std::chrono::steady_clock::now();
            while (maxSeconds <= 0 || std::chrono::steady_clock::now() - start < std::chrono::seconds(maxSeconds))
            {
                char key = 0;
                if ((KeyPressed(preview.view(), key) && (key == 'q' || key == 'Q')) || preview.view().closedByUser())
                {
                    break;
                }
                if (!source.next(frame))
                {
                    break;
                }

                const auto before = std::chrono::steady_clock::now();
                const auto results = pipeline.process(frame);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();

                const auto frameIndex = static_cast<std::int64_t>(processMs.size());
                csv.write(frameIndex, ms, results);
                processMs.push_back(ms);
                if (online != nullptr)
                {
                    online->onFrame();
                }

                for (auto const &r : results)
                {
                    const bool newlyDecided = r.newlyIdentified || r.newlySpoof;
                    if (newlyDecided && online != nullptr)
                    {
                        online->record(r); // bagian 2: catatan presensi / peringatan spoof ke outbox
                    }
                    if (newlyDecided && !r.evidence.empty())
                    {
                        std::filesystem::create_directories(evidenceDir);
                        Common::SaveJpeg(evidenceDir / (std::to_string(frameIndex) + "_t" + std::to_string(r.trackletId) +
                                                        "_" + (r.newlySpoof ? std::string("spoof") : r.nrp) + ".jpg"),
                                         r.evidence);
                    }

                    // Cetak hanya PERUBAHAN status tiap tracklet.
                    auto it = lastStatus.find(r.trackletId);
                    if (it != lastStatus.end() && it->second == r.status)
                    {
                        continue;
                    }
                    lastStatus[r.trackletId] = r.status;

                    std::string line = "frame " + std::to_string(frameIndex) + "  tracklet " +
                                       std::to_string(r.trackletId) + " -> " + Pipeline::ToString(r.status);
                    if (r.status == Pipeline::Status::Identified)
                    {
                        line += " NRP " + r.nrp + " (sim " + Common::Fixed(r.similarity, 3) + ")";
                    }
                    std::cout << line << "  [skor liveness " << Common::Fixed(r.liveScore, 2) << "]\n";
                    log.add(std::move(line));
                }

                fps.tick();
                if (preview.due())
                {
                    std::string title = std::string(online != nullptr ? "LIVE  " : "REPLAY  ") + Common::Fixed(fps.perSecond(), 1) + " fps  |  galeri " +
                                        std::to_string(pipeline.gallerySize()) + " orang";
                    if (online != nullptr)
                    {
                        title += "  |  " + online->statusLine();
                    }
                    preview.show(LiveScene(preview, frame, results, std::move(title) + "  |  q = berhenti", log));
                }
            }
            frame = Capture::Frame{}; // lepaskan frame terakhir sebelum sumber ditutup

            const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            if (processMs.empty())
            {
                std::cout << "Tidak ada frame yang diproses.\n";
                return;
            }
            std::vector<double> sorted = processMs;
            std::sort(sorted.begin(), sorted.end());
            double sum = 0.0;
            for (double v : processMs)
            {
                sum += v;
            }
            std::cout << processMs.size() << " frame dalam " << Common::Fixed(elapsed, 1) << " s ("
                      << Common::Fixed(processMs.size() / elapsed, 1) << " fps). Waktu proses per frame: rata-rata "
                      << Common::Fixed(sum / static_cast<double>(processMs.size()), 1) << " ms, persentil 95 "
                      << Common::Fixed(sorted[static_cast<std::size_t>(0.95 * static_cast<double>(sorted.size() - 1))], 1)
                      << " ms\n"
                      << "Hasil: " << outputStem.string() << ".csv\n";
        }

        void ReplayOne(Gpu::GpuContext &gpu, std::filesystem::path const &video, Ui::View &view)
        {
            Capture::RawVideoSource source(gpu, video);
            std::cout << "\n=== Replay " << video.filename().string() << " (" << source.frameCount() << " frame)\n";
            Pipeline::FacePipeline pipeline(gpu, source.size(), ModelDirectory(), ConfigFromEnvironment());
            std::unique_ptr<OnlineSession> online;
            if (Env("FACE_REPLAY_OUTBOX") == "1")
            {
                std::cout << "FACE_REPLAY_OUTBOX=1: catatan replay ditulis ke outbox (uji sinkronisasi).\n";
                online = std::make_unique<OnlineSession>(pipeline);
            }
            else
            {
                LoadGallery(pipeline, nullptr);
            }
            std::filesystem::create_directories(ResultDirectory());
            Preview preview(view, &gpu, source.size());
            RunPipeline(source, pipeline,
                        ResultDirectory() / (video.stem().string() + "_hasil_" + ResultTag() + Common::FileStamp()), 0,
                        online.get(), preview);
        }
    }

    std::filesystem::path ModelDirectory()
    {
        const auto dir = Common::ExecutableDirectory() / "models";
        if (!std::filesystem::exists(dir / Pipeline::kScrfdModel))
        {
            throw std::runtime_error("Model tidak ditemukan di " + dir.string() +
                                     " (folder models disalin CMake ke samping .exe; build ulang?)");
        }
        return dir;
    }

    void RunLive(int seconds, RunOptions const &options)
    {
        Gpu::GpuContext gpu;
        Capture::CameraSource camera(gpu, CameraConfig{});
        Pipeline::FacePipeline pipeline(gpu, camera.size(), ModelDirectory(), ConfigFromEnvironment());
        OnlineSession online(pipeline); // galeri, outbox, dan agen sinkronisasi
        std::filesystem::create_directories(ResultDirectory());
        const auto view = Ui::CreateView(options.view, "FaceRuntime - Live");
        Preview preview(*view, &gpu, camera.size());
        std::cout << "LIVE " << (seconds > 0 ? std::to_string(seconds) + " detik" : std::string("tanpa batas"))
                  << ", tampilan " << Ui::ToString(options.view) << ". Tekan q untuk berhenti.\n";
        RunPipeline(camera, pipeline, ResultDirectory() / ("live_" + Common::FileStamp()), seconds, &online, preview);
    }

    void RunReplay(std::filesystem::path const &path, Ui::ViewMode viewMode)
    {
        std::vector<std::filesystem::path> videos;
        if (std::filesystem::is_directory(path))
        {
            for (auto const &entry : std::filesystem::directory_iterator(path))
            {
                if (entry.is_regular_file() && entry.path().extension() == ".nv12")
                {
                    videos.push_back(entry.path());
                }
            }
            std::sort(videos.begin(), videos.end());
        }
        else
        {
            videos.push_back(path);
        }
        if (videos.empty())
        {
            std::cout << "Tidak ada file .nv12 di " << path.string() << "\n";
            return;
        }

        Gpu::GpuContext gpu;
        // Satu jendela untuk semua video. Untuk pengujian tetap headless: process_ms tidak terpengaruh
        // tampilan, tetapi fps keseluruhan ikut membayar baca-balik gambar.
        const auto view = Ui::CreateView(viewMode, "FaceRuntime - Replay");
        for (auto const &video : videos)
        {
            if (view->closedByUser())
            {
                break;
            }
            ReplayOne(gpu, video, *view); // pipeline dibuat ulang per video: tracker dan SPRT mulai dari nol
        }
    }
}
