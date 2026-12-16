// MODE DAFTAR: NRP -> 5 pose (Enter tiap pose) -> ringkasan -> simpan ke data/enroll/<nrp>/.
// Berulang untuk banyak orang tanpa menutup program (model dan kamera cukup dibuka sekali).
//
// Dengan tampilan jendela: selama menunggu Enter, kamera terus dibaca dan wajah dideteksi, jadi orang
// yang didaftar bisa melihat dirinya, kotak hijau = wajah yang akan dipakai (kuning = terlalu jauh),
// dan petunjuk pose. Dengan headless: perilakunya sama seperti tanpa jendela (hanya konsol).
#include <cctype>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include "app/app_config.hpp"
#include "app/console.hpp"
#include "app/enroll_session.hpp"
#include "app/modes.hpp"
#include "app/preview.hpp"
#include "capture/camera_source.hpp"
#include "common/text.hpp"
#include "gpu/gpu_context.hpp"
#include "storage/enrollment_store.hpp"
#include "vision/pipeline.hpp"

namespace FaceRuntime::App
{
    namespace
    {
        // Semua yang dibutuhkan satu sesi daftar, supaya fungsi di bawah tidak membawa empat parameter.
        struct EnrollContext
        {
            Capture::FrameSource &source;
            Pipeline::FacePipeline &pipeline;
            Preview &preview;
        };

        float Cosine(std::vector<float> const &a, std::vector<float> const &b)
        {
            // Embedding sudah L2-normalized, jadi dot product = cosine similarity.
            return std::inner_product(a.begin(), a.end(), b.begin(), 0.0F);
        }

        // Ambil satu frame berisi wajah. std::nullopt kalau dalam ~2 detik tidak ada wajah.
        std::optional<Pipeline::EnrollCapture> CaptureFace(EnrollContext &context)
        {
            Capture::Frame frame;
            for (int attempt = 0; attempt < Settings::Enroll::CaptureAttempts; ++attempt)
            {
                if (!context.source.next(frame))
                {
                    throw std::runtime_error("kamera berhenti mengirim frame.");
                }
                if (auto capture = context.pipeline.captureForEnrollment(frame))
                {
                    return capture;
                }
            }
            return std::nullopt;
        } // `frame` dilepas di sini: kamera tidak ditahan selama menunggu Enter berikutnya

        // Satu gambar ke jendela: frame terbaru, kotak wajah, judul, dan petunjuk. Tidak melakukan apa pun
        // bila tidak ada yang melihat (headless) atau jeda minimum belum lewat.
        void RefreshView(EnrollContext &context, std::string const &title, std::vector<std::string> lines)
        {
            if (!context.preview.due())
            {
                return;
            }
            Capture::Frame frame;
            if (!context.source.next(frame))
            {
                return;
            }
            const auto faces = context.pipeline.detectForEnrollment(frame);
            const float minWidth = context.pipeline.config().minFaceWidth;

            Ui::Scene scene = context.preview.fromGpu(frame);
            for (std::size_t i = 0; i < faces.size(); ++i)
            {
                const float width = faces[i].box.width();
                if (i == 0) // yang terbesar = yang akan dipakai saat Enter
                {
                    const bool tooFar = width < minWidth;
                    scene.boxes.push_back(ToBox(faces[i].box, tooFar ? Palette::Warn : Palette::Good,
                                                std::string(tooFar ? "terlalu jauh " : "dipakai ") +
                                                    Common::Fixed(width, 0) + " px"));
                }
                else
                {
                    scene.boxes.push_back(ToBox(faces[i].box, Palette::Muted, "orang lain"));
                }
            }
            if (faces.empty())
            {
                lines.push_back("Wajah belum terlihat.");
            }
            else if (faces.size() > 1)
            {
                lines.push_back("Ada " + std::to_string(faces.size()) + " wajah: yang dipakai yang TERBESAR.");
            }
            scene.title = title;
            scene.lines = std::move(lines);
            context.preview.show(std::move(scene));
        }

        // Tunggu salah satu tombol di `keys` (dari konsol atau jendela) sambil terus memperbarui jendela.
        // Enter dikembalikan sebagai '\r'. Headless: hanya menunggu tombol (dengan jeda kecil, tanpa kamera).
        char WaitKey(EnrollContext &context, std::string_view prompt, std::string_view keys,
                     std::string const &title, std::vector<std::string> const &lines)
        {
            std::cout << prompt << std::flush;
            while (true)
            {
                char key = 0;
                if (KeyPressed(context.preview.view(), key))
                {
                    key = key == '\n' ? '\r' : static_cast<char>(std::tolower(static_cast<unsigned char>(key)));
                    if (keys.find(key) != std::string_view::npos)
                    {
                        std::cout << (key == '\r' ? std::string() : std::string(1, key)) << "\n";
                        return key;
                    }
                }
                if (context.preview.due())
                {
                    RefreshView(context, title, lines);
                }
                else
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            }
        }

        // "[v] frontal  [v] right  [ ] left  [ ] up  [ ] down"
        std::string PoseChecklist(EnrollSession const &session)
        {
            std::string text;
            for (std::size_t i = 0; i < kPoses.size(); ++i)
            {
                text += std::string(i < session.poseIndex() ? "[v] " : "[ ] ") + kPoses[i].key + "  ";
            }
            return text;
        }

        // Cetak kualitas satu pengambilan dan kumpulkan peringatannya.
        std::vector<std::string> Review(Pipeline::EnrollCapture const &capture, Pipeline::Config const &config)
        {
            const float width = capture.face.box.width();
            std::cout << "    skor deteksi " << Common::Fixed(capture.face.score, 2)
                      << ", lebar wajah " << Common::Fixed(width, 0) << " px"
                      << ", wajah di frame " << capture.facesInFrame << "\n";

            std::vector<std::string> warnings;
            if (capture.facesInFrame > 1)
                warnings.push_back("ada " + std::to_string(capture.facesInFrame) +
                                   " wajah di frame; yang dipakai yang TERBESAR. Minta yang lain menjauh.");
            if (width < config.minFaceWidth)
                warnings.push_back("wajah kecil (terlalu jauh). Minta mendekat ke kamera.");
            if (capture.face.score < Settings::Enroll::MinDetectionScore)
                warnings.push_back("wajah kurang jelas (gelap, blur, atau terpotong).");
            for (auto const &warning : warnings)
            {
                std::cout << "    [!] " << warning << "\n";
            }
            return warnings;
        }

        // Ringkasan setelah 5 pose. true = aman; false = ada yang mencurigakan (operator tetap boleh simpan).
        bool Summarize(EnrollSession const &session, ArcFace::Gallery const &gallery, Pipeline::Config const &config)
        {
            bool ok = true;
            auto const &samples = session.samples();
            auto const &frontal = samples.front().embedding;

            std::cout << "\n  Kemiripan tiap pose dengan pose frontal (orang yang sama biasanya > 0.5):\n";
            for (auto const &sample : samples)
            {
                const float similarity = Cosine(sample.embedding, frontal);
                std::cout << "    " << std::left << std::setw(8) << sample.pose << std::right << " "
                          << Common::Fixed(similarity, 3);
                if (&sample != &samples.front() && similarity < Settings::Enroll::MinPoseSimilarity)
                {
                    std::cout << "   [!] sangat berbeda: orangnya berganti, atau wajah tertutup?";
                    ok = false;
                }
                std::cout << "\n";
            }

            // Cek "orang ini mirip orang LAIN yang sudah terdaftar?" -> salah ketik NRP atau orang yang sama
            // mendaftar dua kali. Data lama NRP ini sendiri dilewati (excludeNrp).
            ArcFace::Match worst;
            for (auto const &sample : samples)
            {
                const auto match = gallery.match(sample.embedding, session.nrp());
                if (match.similarity > worst.similarity)
                {
                    worst = match;
                }
            }
            if (worst.similarity >= config.acceptSimilarity) // = ambang identitas live: mirip sejauh ini = bahaya
            {
                std::cout << "  [!] Mirip NRP " << worst.nrp << " (" << Common::Fixed(worst.similarity, 3)
                          << "). Salah ketik NRP, atau orang ini sudah terdaftar dengan NRP lain?\n";
                ok = false;
            }
            else if (worst.similarity > -1.0F)
            {
                std::cout << "  Paling mirip orang lain: NRP " << worst.nrp << " (" << Common::Fixed(worst.similarity, 3)
                          << ") -> aman.\n";
            }
            return ok;
        }

        // Daftarkan satu orang. true = tersimpan.
        bool EnrollPerson(std::string const &nrp,
                          EnrollContext &context,
                          Storage::EnrollmentStore &store,
                          ArcFace::Gallery &gallery)
        {
            Pipeline::Config const &config = context.pipeline.config();
            EnrollSession session(nrp);
            while (true)
            {
                while (!session.done())
                {
                    std::cout << "\n  " << session.prompt() << "\n";
                    const std::string title = "DAFTAR  NRP " + nrp + "  |  " + session.prompt();
                    if (WaitKey(context, "  Enter bila siap (b = batal orang ini): ", "\rb", title,
                                {PoseChecklist(session), "Enter = ambil pose ini, b = batal orang ini"}) == 'b')
                    {
                        std::cout << "  Dibatalkan. Tidak ada yang disimpan untuk NRP " << nrp << ".\n";
                        return false;
                    }

                    auto capture = CaptureFace(context);
                    if (!capture)
                    {
                        std::cout << "    [!] Wajah tidak terlihat. Pastikan wajah di depan kamera, lalu ulangi.\n";
                        continue; // pose yang sama
                    }

                    const auto warnings = Review(*capture, config);
                    if (!warnings.empty() &&
                        WaitKey(context, "    Enter = pakai saja, u = ulang pose ini: ", "\ru",
                                "DAFTAR  NRP " + nrp + "  |  ada peringatan: Enter = pakai, u = ulang", warnings) == 'u')
                    {
                        continue;
                    }

                    Storage::EnrollSample sample;
                    sample.embedding = std::move(capture->embedding);
                    sample.detectionScore = capture->face.score;
                    sample.faceWidth = capture->face.box.width();
                    sample.facesInFrame = capture->facesInFrame;
                    sample.crop = std::move(capture->crop);
                    sample.frame = std::move(capture->frame);
                    session.accept(std::move(sample));
                    std::cout << "    OK\n";
                }

                const bool ok = Summarize(session, gallery, config);
                const char choice = WaitKey(context,
                                            ok ? "\n  Enter = SIMPAN, u = ulang dari awal, b = batal: "
                                               : "\n  Ada peringatan. Enter = tetap simpan, u = ulang dari awal, b = batal: ",
                                            "\rub", "DAFTAR  NRP " + nrp + "  |  5 pose lengkap",
                                            {PoseChecklist(session), "Enter = simpan, u = ulang dari awal, b = batal",
                                             ok ? "Ringkasan aman (lihat konsol)." : "Ada peringatan (lihat konsol)."});
                if (choice == 'b')
                {
                    std::cout << "  Dibatalkan. Tidak ada yang disimpan untuk NRP " << nrp << ".\n";
                    return false;
                }
                if (choice == 'u')
                {
                    session.restart();
                    continue;
                }
                break;
            }

            // Simpan. Kalau gagal (misal foto lama sedang dibuka di aplikasi lain sehingga folder tidak bisa
            // diganti), hasil 5 pose TIDAK hilang: tutup aplikasinya lalu coba lagi.
            Storage::SaveReport report;
            while (true)
            {
                try
                {
                    report = store.savePerson(nrp, session.samples(), Pipeline::kEmbeddingModelName);
                    break;
                }
                catch (std::exception const &error)
                {
                    std::cout << "  [!] Gagal menyimpan: " << error.what() << "\n";
                    if (ReadLine("  Enter = coba simpan lagi, b = batal: ") == "b")
                    {
                        return false;
                    }
                }
            }
            for (auto const &warning : report.warnings)
            {
                std::cout << "  [!] " << warning << "\n";
            }
            for (auto const &sample : session.samples())
            {
                gallery.add(nrp, sample.embedding); // supaya orang berikutnya dicek terhadap orang ini juga
            }
            std::cout << "  Tersimpan di " << report.folder.string() << "\n";
            return true;
        }
    }

    void RunEnroll(RunOptions const &options)
    {
        Storage::EnrollmentStore store(EnrollDirectory());
        ArcFace::Gallery gallery; // dipakai hanya untuk cek kemiripan dengan orang lain
        std::cout << "Terdaftar sebelumnya: " << store.load(gallery) << " orang.\n"
                  << "Memuat model dan membuka kamera...\n";

        Gpu::GpuContext gpu;
        Capture::CameraSource camera(gpu, CameraConfig{}); // 1280x720 @30, sama dengan saat rekam dan live
        Pipeline::FacePipeline pipeline(gpu, camera.size(), ModelDirectory());
        const auto view = Ui::CreateView(options.view, "FaceRuntime - Daftar wajah");
        Preview preview(*view, &gpu, camera.size());
        EnrollContext context{camera, pipeline, preview};

        std::cout << "\nSiap (tampilan " << Ui::ToString(options.view)
                  << "). Posisi kamera dan pencahayaan sebaiknya sama dengan saat pengujian.\n";
        int saved = 0;
        while (true)
        {
            // Satu gambar terakhir sebelum konsol menunggu ketikan (jendela tidak bisa diperbarui selama itu).
            RefreshView(context, "DAFTAR  |  ketik NRP di jendela konsol", {"NRP kosong + Enter = selesai"});
            const std::string nrp = ReadLine("\nNRP (kosong = selesai): ");
            if (nrp.empty())
            {
                break;
            }
            if (!Storage::EnrollmentStore::IsValidNrp(nrp))
            {
                std::cout << "  NRP hanya boleh huruf dan angka, tanpa spasi, maksimal 32 karakter.\n";
                continue;
            }
            if (store.exists(nrp) && !AskYesNo("  NRP " + nrp + " sudah terdaftar. Daftar ulang (data lama diganti)?"))
            {
                continue;
            }
            if (EnrollPerson(nrp, context, store, gallery))
            {
                ++saved;
            }
        }
        std::cout << "Sesi selesai: " << saved << " orang disimpan. Total terdaftar: " << store.list().size()
                  << " orang.\n";
    }

    void RunGalleryList()
    {
        Storage::EnrollmentStore store(EnrollDirectory());
        const auto people = store.list();
        std::cout << "Folder: " << store.root().string() << "\n";
        for (auto const &person : people)
        {
            std::cout << "  " << std::left << std::setw(16) << person.nrp << std::right << person.embeddings
                      << " pose" << (person.embeddings < kPoses.size() ? "   [!] kurang dari 5" : "") << "\n";
        }
        std::cout << people.size() << " orang terdaftar.\n";
    }
}
