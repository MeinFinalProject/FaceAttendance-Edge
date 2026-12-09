// MODE LIVE dan REPLAY: pipeline penuh. Bedanya hanya sumber frame (kamera vs file .nv12).
// Keduanya menulis ke data/results/:
//   <nama>_<waktu>.csv          hasil per frame per tracklet (untuk metrik pengujian)
//   <nama>_<waktu>_bukti/       crop 112x112 JPEG tiap kali ada orang baru Identified
//                               (bentuk bukti foto yang nanti dikirim ke backend di bagian 2)
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include "app/console.hpp"
#include "app/modes.hpp"
#include "app/results_csv.hpp"
#include "capture/camera_source.hpp"
#include "capture/raw_video.hpp"
#include "common/image_io.hpp"
#include "common/text.hpp"
#include "gpu/gpu_context.hpp"
#include "storage/enrollment_store.hpp"
#include "vision/pipeline.hpp"

namespace FaceRuntime::App
{
    namespace
    {
        // Parameter percobaan dari variabel lingkungan (untuk replay berulang tanpa build ulang):
        //   FACE_MIN_FACE_WIDTH  -> Config::minFaceWidth      (piksel, default 80)
        //   FACE_TAU             -> Config::acceptSimilarity  (default 0.40)
        //   FACE_RESULT_TAG      -> ditaruh di nama file hasil, misalnya "w60"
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

        // Muat galeri dari data/enroll ke pipeline.
        void LoadGallery(Pipeline::FacePipeline &pipeline)
        {
            Storage::EnrollmentStore store(EnrollDirectory());
            ArcFace::Gallery gallery;
            const std::size_t people = store.load(gallery);
            pipeline.replaceGallery(std::move(gallery));
            std::cout << "Galeri: " << people << " orang dari " << store.root().string() << "\n";
            if (people == 0)
            {
                std::cout << "[!] Galeri kosong: semua wajah akan berhenti di status Live (tidak dikenali).\n";
            }
        }

        // Jalankan pipeline sampai sumber habis, waktu habis (maxSeconds <= 0 = tanpa batas), atau tombol q.
        void RunPipeline(Capture::FrameSource &source,
                         Pipeline::FacePipeline &pipeline,
                         std::filesystem::path const &outputStem, // tanpa ekstensi
                         int maxSeconds)
        {
            ResultsCsv csv(outputStem.string() + ".csv");
            const std::filesystem::path evidenceDir = outputStem.string() + "_bukti";

            std::map<int, Pipeline::Status> lastStatus;
            std::vector<double> processMs;
            Capture::Frame frame;

            const auto start = std::chrono::steady_clock::now();
            while (maxSeconds <= 0 || std::chrono::steady_clock::now() - start < std::chrono::seconds(maxSeconds))
            {
                char key = 0;
                if (KeyPressed(key) && (key == 'q' || key == 'Q'))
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

                for (auto const &r : results)
                {
                    if (r.newlyIdentified && !r.evidence.empty())
                    {
                        std::filesystem::create_directories(evidenceDir);
                        Common::SaveJpeg(evidenceDir / (std::to_string(frameIndex) + "_t" + std::to_string(r.trackletId) +
                                                        "_" + r.nrp + ".jpg"),
                                         r.evidence);
                    }

                    // Cetak hanya PERUBAHAN status tiap tracklet.
                    auto it = lastStatus.find(r.trackletId);
                    if (it != lastStatus.end() && it->second == r.status)
                    {
                        continue;
                    }
                    lastStatus[r.trackletId] = r.status;

                    std::cout << "frame " << frameIndex << "  tracklet " << r.trackletId << " -> "
                              << Pipeline::ToString(r.status);
                    if (r.status == Pipeline::Status::Identified)
                    {
                        std::cout << " NRP " << r.nrp << " (sim " << Common::Fixed(r.similarity, 3) << ")";
                    }
                    std::cout << "  [skor liveness " << Common::Fixed(r.liveScore, 2) << "]\n";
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

        void ReplayOne(Gpu::GpuContext &gpu, std::filesystem::path const &video)
        {
            Capture::RawVideoSource source(gpu, video);
            std::cout << "\n=== Replay " << video.filename().string() << " (" << source.frameCount() << " frame)\n";
            Pipeline::FacePipeline pipeline(gpu, source.size(), ModelDirectory(), ConfigFromEnvironment());
            LoadGallery(pipeline);
            std::filesystem::create_directories(ResultDirectory());
            RunPipeline(source, pipeline,
                        ResultDirectory() / (video.stem().string() + "_hasil_" + ResultTag() + Common::FileStamp()), 0);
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

    void RunLive(int seconds)
    {
        Gpu::GpuContext gpu;
        Capture::CameraSource camera(gpu, CameraConfig{});
        Pipeline::FacePipeline pipeline(gpu, camera.size(), ModelDirectory(), ConfigFromEnvironment());
        LoadGallery(pipeline);
        std::filesystem::create_directories(ResultDirectory());
        std::cout << "LIVE " << (seconds > 0 ? std::to_string(seconds) + " detik" : std::string("tanpa batas"))
                  << ". Tekan q untuk berhenti.\n";
        RunPipeline(camera, pipeline, ResultDirectory() / ("live_" + Common::FileStamp()), seconds);
    }

    void RunReplay(std::filesystem::path const &path)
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
        for (auto const &video : videos)
        {
            ReplayOne(gpu, video); // pipeline dibuat ulang per video: tracker dan SPRT mulai dari nol
        }
    }
}
