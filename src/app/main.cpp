// Titik masuk program. Hanya memilih mode; isi tiap mode ada di app/*_mode.cpp.
//
//   FaceRuntime.exe                        menu interaktif (paling enak untuk pengambilan data)
//   FaceRuntime.exe daftar                 daftar wajah (NRP + 5 pose), berulang
//   FaceRuntime.exe rekam                  rekam video uji .nv12
//   FaceRuntime.exe galeri                 lihat siapa saja yang terdaftar
//   FaceRuntime.exe live [detik=0]         pipeline penuh dari kamera (0 = sampai tekan q)
//   FaceRuntime.exe replay <file|folder>   pipeline penuh dari rekaman .nv12
//   FaceRuntime.exe unggah                 kirim pendaftaran di data/enroll ke server
//
// Pilihan tambahan, boleh di mana saja: --headless (tanpa jendela) atau --window (dengan jendela).
// Daftar, rekam, dan live: bawaannya jendela. Replay: bawaannya headless (pengujian), jendela hanya
// dengan --window (demo dari rekaman tanpa kamera).
#include <exception>
#include <iostream>
#include <optional>
#include <string>
#include <vector>
#include <winrt/base.h>
#include "app/console.hpp"
#include "app/modes.hpp"
#include "common/paths.hpp"

using namespace FaceRuntime;

namespace
{
    void PrintUsage()
    {
        std::cout << "Pemakaian:\n"
                     "  FaceRuntime.exe                        menu interaktif\n"
                     "  FaceRuntime.exe daftar                 daftar wajah (NRP + 5 pose)\n"
                     "  FaceRuntime.exe rekam                  rekam video uji .nv12\n"
                     "  FaceRuntime.exe galeri                 lihat yang sudah terdaftar\n"
                     "  FaceRuntime.exe live [detik=0]         pipeline dari kamera (0 = sampai tekan q)\n"
                     "  FaceRuntime.exe replay <file|folder>   pipeline dari rekaman .nv12\n"
                     "  FaceRuntime.exe unggah                 kirim pendaftaran ke server\n"
                     "Pilihan: --headless (tanpa jendela) atau --window (dengan jendela).\n"
                     "  Bawaan: jendela untuk daftar, rekam, live; headless untuk replay.\n";
    }

    // Baris perintah yang sudah dipilah: kata biasa (mode dan argumennya) dan pilihan --xxx.
    struct CommandLine
    {
        std::vector<std::string> words;
        std::optional<Ui::ViewMode> view; // kosong = tidak disebut; tiap mode memakai bawaannya sendiri
        bool valid = true;
    };

    CommandLine Parse(int argc, char **argv)
    {
        CommandLine command;
        for (int i = 1; i < argc; ++i)
        {
            const std::string arg = argv[i];
            if (arg == "--headless")
                command.view = Ui::ViewMode::Headless;
            else if (arg == "--window")
                command.view = Ui::ViewMode::Window;
            else if (arg.rfind("--", 0) == 0)
                command.valid = false; // pilihan tidak dikenal: lebih baik berhenti daripada diam-diam diabaikan
            else
                command.words.push_back(arg);
        }
        return command;
    }

    // Jalankan satu mode dan tangkap errornya, supaya menu tetap hidup walau satu mode gagal.
    template <typename Fn>
    int Guarded(Fn &&fn)
    {
        try
        {
            fn();
            return 0;
        }
        catch (winrt::hresult_error const &e)
        {
            std::cerr << "\n[ERROR] HRESULT 0x" << std::hex << static_cast<unsigned long>(e.code().value) << std::dec
                      << ": " << winrt::to_string(e.message()) << "\n";
        }
        catch (std::exception const &e)
        {
            std::cerr << "\n[ERROR] " << e.what() << "\n";
        }
        return 2;
    }

    void Menu(App::RunOptions options)
    {
        while (true)
        {
            std::cout << "\n=== FaceRuntime ===\n"
                      << "Folder data: " << Common::DataDirectory().string() << "\n"
                      << "Tampilan  : " << Ui::ToString(options.view) << " (v = ganti)\n"
                      << "  1. Daftar wajah\n"
                      << "  2. Rekam video uji\n"
                      << "  3. Lihat galeri\n"
                      << "  4. Live (uji cepat dari kamera)\n"
                      << "  5. Replay semua rekaman\n"
                      << "  6. Unggah pendaftaran ke server\n"
                      << "  v. Ganti tampilan (jendela / headless)\n"
                      << "  0. Keluar\n";
            const std::string choice = App::ReadLine("Pilih: ");
            if (choice == "1")
                Guarded([&]
                        { App::RunEnroll(options); });
            else if (choice == "2")
                Guarded([&]
                        { App::RunRecord(options); });
            else if (choice == "3")
                Guarded(App::RunGalleryList);
            else if (choice == "4")
                Guarded([&]
                        { App::RunLive(0, options); });
            else if (choice == "5")
                Guarded([]
                        { App::RunReplay(App::RecordingDirectory()); });
            else if (choice == "6")
                Guarded(App::RunUpload);
            else if (choice == "v" || choice == "V")
                options.view = options.view == Ui::ViewMode::Window ? Ui::ViewMode::Headless : Ui::ViewMode::Window;
            else if (choice == "0")
                return;
        }
    }
}

int main(int argc, char **argv)
{
    winrt::init_apartment(winrt::apartment_type::multi_threaded); // COM: WinRT kamera, WinML, dan WIC

    const CommandLine command = Parse(argc, argv);
    if (!command.valid)
    {
        PrintUsage();
        return 1;
    }
    auto const &words = command.words;
    const App::RunOptions options{command.view.value_or(Ui::ViewMode::Window)};
    const std::string mode = words.empty() ? "" : words[0];
    if (mode.empty())
        return Guarded([&]
                       { Menu(options); });
    if (mode == "daftar")
        return Guarded([&]
                       { App::RunEnroll(options); });
    if (mode == "rekam")
        return Guarded([&]
                       { App::RunRecord(options); });
    if (mode == "galeri")
        return Guarded(App::RunGalleryList);
    if (mode == "live")
        return Guarded([&]
                       { App::RunLive(words.size() > 1 ? std::stoi(words[1]) : 0, options); });
    if (mode == "unggah")
        return Guarded(App::RunUpload);
    if (mode == "replay" && words.size() > 1)
        return Guarded([&]
                       { App::RunReplay(words[1], command.view.value_or(Ui::ViewMode::Headless)); });

    PrintUsage();
    return 1;
}
