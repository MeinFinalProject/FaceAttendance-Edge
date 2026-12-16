// MODE REKAM: kamera -> file .nv12 mentah, tanpa GPU dan tanpa model.
// Tiap rekaman menghasilkan 3 hal di data/recordings/:
//   <skenario>_<waktu>.nv12   video mentah (lihat capture/raw_video.hpp untuk formatnya)
//   <skenario>_<waktu>.json   catatan: skenario, NRP yang ada di video, jumlah frame, frame terbuang, dll.
//   index.csv                 satu baris per rekaman (daftar semua rekaman, mudah dibuka di Excel)
//
// Tampilan jendela memperlihatkan gambar yang sedang direkam (diperkecil di CPU dari frame yang sama
// yang ditulis ke disk), supaya posisi kamera dan orang yang lewat bisa dicek tanpa membuka file.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include "app/app_config.hpp"
#include "app/console.hpp"
#include "app/modes.hpp"
#include "app/preview.hpp"
#include "capture/camera.hpp"
#include "capture/raw_video.hpp"
#include "common/text.hpp"

namespace FaceRuntime::App
{
    namespace
    {
        using Settings::Record::GiB;
        using Settings::Record::StopFreeBytes;
        using Settings::Record::WarnFreeBytes;

        struct RecordingInfo
        {
            std::string scenario;
            std::string nrps;  // NRP yang muncul di video, dipisah spasi (kosong = tidak ada yang terdaftar)
            std::string notes; // catatan bebas: pencahayaan, jarak, jenis serangan spoof, dll.
            std::filesystem::path file;
            std::string startedAt;
            std::uint64_t frames = 0;
            std::uint64_t dropped = 0;
            double seconds = 0.0;
            std::string stopReason;
        };

        std::uint64_t FreeBytes(std::filesystem::path const &folder)
        {
            return std::filesystem::space(folder).available;
        }

        std::string Gb(std::uint64_t bytes)
        {
            return Common::Fixed(static_cast<double>(bytes) / static_cast<double>(GiB), 1) + " GB";
        }

        // Teks di dalam tanda kutip CSV: tanda kutip digandakan.
        std::string CsvField(std::string const &text)
        {
            std::string out = "\"";
            for (const char ch : text)
            {
                out += (ch == '"') ? std::string("\"\"") : std::string(1, ch);
            }
            return out + "\"";
        }

        void WriteSidecar(RecordingInfo const &info, CameraConfig const &config)
        {
            auto path = info.file;
            path.replace_extension(".json");
            std::ofstream out(path, std::ios::trunc);
            out << "{\n"
                << "  \"file\": \"" << Common::JsonEscape(info.file.filename().string()) << "\",\n"
                << "  \"scenario\": \"" << Common::JsonEscape(info.scenario) << "\",\n"
                << "  \"nrps_present\": \"" << Common::JsonEscape(info.nrps) << "\",\n"
                << "  \"notes\": \"" << Common::JsonEscape(info.notes) << "\",\n"
                << "  \"started_at\": \"" << info.startedAt << "\",\n"
                << "  \"width\": " << config.width << ",\n"
                << "  \"height\": " << config.height << ",\n"
                << "  \"fps_requested\": " << config.fps << ",\n"
                << "  \"frames\": " << info.frames << ",\n"
                << "  \"dropped_frames\": " << info.dropped << ",\n"
                << "  \"duration_s\": " << Common::Fixed(info.seconds, 2) << ",\n"
                << "  \"measured_fps\": " << Common::Fixed(info.seconds > 0 ? info.frames / info.seconds : 0.0, 2) << ",\n"
                << "  \"stop_reason\": \"" << Common::JsonEscape(info.stopReason) << "\"\n"
                << "}\n";
        }

        void AppendIndex(RecordingInfo const &info)
        {
            const auto path = RecordingDirectory() / "index.csv";
            const bool isNew = !std::filesystem::exists(path);
            std::ofstream out(path, std::ios::app);
            if (isNew)
            {
                out << "file,scenario,nrps_present,frames,dropped_frames,duration_s,started_at,notes\n";
            }
            out << CsvField(info.file.filename().string()) << ',' << CsvField(info.scenario) << ','
                << CsvField(info.nrps) << ',' << info.frames << ',' << info.dropped << ','
                << Common::Fixed(info.seconds, 2) << ',' << info.startedAt << ',' << CsvField(info.notes) << '\n';
        }

        // Satu rekaman: dari Enter sampai Enter/q (atau disk hampir penuh / kamera berhenti).
        void RecordOnce(Camera &camera, CameraConfig const &config, RecordingInfo &info, Preview &preview)
        {
            using namespace std::chrono;
            using namespace std::chrono_literals;

            Capture::RawVideoWriter writer(info.file, config.width, config.height);
            const std::uint64_t droppedBefore = camera.droppedCount();
            info.startedAt = Common::IsoLocalTime();
            info.stopReason = "dihentikan operator";

            std::cout << "  MEREKAM ... tekan Enter atau q untuk berhenti (atau tutup jendela).\n";
            const auto start = steady_clock::now();
            auto lastReport = start;
            while (true)
            {
                char key = 0;
                if ((KeyPressed(preview.view(), key) && (key == '\r' || key == '\n' || key == 'q' || key == 'Q')) ||
                    preview.view().closedByUser())
                {
                    break;
                }

                auto frame = camera.waitForFrame(2000ms);
                if (!frame)
                {
                    info.stopReason = "kamera berhenti mengirim frame";
                    std::cout << "\n  [!] Kamera berhenti mengirim frame.\n";
                    break;
                }
                try
                {
                    writer.write(frame);
                }
                catch (...)
                {
                    frame.Close();
                    throw;
                }
                frame.Close(); // kembalikan buffer ke kamera secepatnya

                if (preview.due())
                {
                    Ui::Scene scene = preview.fromNv12(writer.lastFrame());
                    scene.title = "REKAM " + info.scenario + "  |  " +
                                  Common::Fixed(duration<double>(steady_clock::now() - start).count(), 0) + " s  |  " +
                                  std::to_string(writer.framesWritten()) + " frame  |  " + Gb(writer.bytesWritten()) +
                                  "  |  Enter/q = berhenti";
                    preview.show(std::move(scene));
                }

                const auto now = steady_clock::now();
                if (now - lastReport >= 1s)
                {
                    lastReport = now;
                    const double elapsed = duration<double>(now - start).count();
                    std::cout << "\r  " << Common::Fixed(elapsed, 0) << " s   " << writer.framesWritten() << " frame   "
                              << Gb(writer.bytesWritten()) << "   terbuang " << camera.droppedCount() - droppedBefore
                              << "      " << std::flush;
                    if (FreeBytes(info.file.parent_path()) < StopFreeBytes)
                    {
                        info.stopReason = "disk hampir penuh";
                        std::cout << "\n  [!] Sisa disk di bawah " << Gb(StopFreeBytes) << ". Rekaman dihentikan.\n";
                        break;
                    }
                }
            }
            writer.close();
            info.seconds = duration<double>(steady_clock::now() - start).count();
            info.frames = writer.framesWritten();
            info.dropped = camera.droppedCount() - droppedBefore;
            std::cout << "\n";
        }
    }

    void RunRecord(RunOptions const &options)
    {
        const auto folder = RecordingDirectory();
        std::filesystem::create_directories(folder);

        CameraConfig config;     // 1280x720 @30, sama dengan saat daftar dan live
        config.cpuFrames = true; // frame ke memori CPU, langsung ditulis ke disk (tanpa GPU)

        std::cout << "Folder rekaman: " << folder.string() << "\n"
                  << "Sisa disk: " << Gb(FreeBytes(folder)) << " (1280x720 mentah = ~2,5 GB per menit)\n"
                  << "Membuka kamera...\n";
        Camera camera(config);
        camera.start(); // dibuka sekali; selama menunggu input, frame lama otomatis dibuang (latest-wins)
        const auto view = Ui::CreateView(options.view, "FaceRuntime - Rekam");
        Preview preview(*view, nullptr, {config.width, config.height}); // frame rekam sudah di CPU: tanpa GPU

        RecordingInfo last;
        while (true)
        {
            std::cout << "\n";
            std::string scenario = ReadLine("Nama skenario" +
                                            (last.scenario.empty() ? std::string() : " [Enter = " + last.scenario + "]") +
                                            " (q = selesai): ");
            if (scenario == "q")
            {
                break;
            }
            if (scenario.empty())
            {
                if (last.scenario.empty())
                {
                    continue;
                }
                scenario = last.scenario;
            }

            RecordingInfo info;
            info.scenario = scenario;
            info.file = folder / (Common::SafeName(info.scenario) + "_" + Common::FileStamp() + ".nv12");

            const auto free = FreeBytes(folder);
            if (free < StopFreeBytes)
            {
                std::cout << "  [!] Sisa disk " << Gb(free) << ". Kosongkan disk dulu.\n";
                continue;
            }
            if (free < WarnFreeBytes)
            {
                std::cout << "  [!] Sisa disk tinggal " << Gb(free) << " (~" << free / (2500ull * 1024 * 1024)
                          << " menit rekaman).\n";
            }

            ReadLine("Enter untuk MULAI merekam: ");
            RecordOnce(camera, config, info, preview);
            WriteSidecar(info, config); // langsung: rekaman sudah punya catatan walau program ditutup di pertanyaan berikut

            std::cout << "  Selesai: " << info.file.filename().string() << "\n"
                      << "  " << info.frames << " frame, " << Common::Fixed(info.seconds, 1) << " s ("
                      << Common::Fixed(info.seconds > 0 ? info.frames / info.seconds : 0.0, 1) << " fps), terbuang "
                      << info.dropped << " frame\n";
            if (info.frames > 0 && info.dropped * 100 > info.frames)
            {
                std::cout << "  [!] Lebih dari 1% frame terbuang: disk terlalu lambat? Tutup program lain, "
                             "atau rekam ke SSD.\n";
            }

            // NRP dan catatan ditanya SESUDAH merekam: yang dicatat adalah orang yang benar-benar lewat,
            // bukan rencana sebelum merekam (rencana sering berubah: ada yang batal masuk, ada yang menyusul).
            info.nrps = ReadLine("NRP yang BENAR-BENAR lewat, pisahkan spasi" +
                                 (last.nrps.empty() ? std::string() : " [Enter = " + last.nrps + "]") +
                                 " (- = tidak ada yang terdaftar): ");
            if (info.nrps.empty())
                info.nrps = last.nrps;
            if (info.nrps == "-")
                info.nrps.clear();
            info.notes = ReadLine("Catatan (opsional: yang batal masuk, jenis spoof, pencahayaan): ");
            WriteSidecar(info, config); // tulis ulang, sekarang dengan NRP dan catatan
            AppendIndex(info);
            last = info;
        }
        camera.stop();
    }
}
