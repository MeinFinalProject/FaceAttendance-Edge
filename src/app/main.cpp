// Titik masuk program. Hanya memilih mode; isi tiap mode ada di app/*_mode.cpp.
//
//   FaceRuntime.exe                        menu interaktif (paling enak untuk pengambilan data)
//   FaceRuntime.exe daftar                 daftar wajah (NRP + 5 pose), berulang
//   FaceRuntime.exe rekam                  rekam video uji .nv12
//   FaceRuntime.exe galeri                 lihat siapa saja yang terdaftar
//   FaceRuntime.exe live [detik=0]         pipeline penuh dari kamera (0 = sampai tekan q)
//   FaceRuntime.exe replay <file|folder>   pipeline penuh dari rekaman .nv12
//   FaceRuntime.exe unggah                 kirim pendaftaran di data/enroll ke server
#include <exception>
#include <iostream>
#include <string>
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
                     "  FaceRuntime.exe unggah                 kirim pendaftaran ke server\n";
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

    void Menu()
    {
        while (true)
        {
            std::cout << "\n=== FaceRuntime ===\n"
                      << "Folder data: " << Common::DataDirectory().string() << "\n"
                      << "  1. Daftar wajah\n"
                      << "  2. Rekam video uji\n"
                      << "  3. Lihat galeri\n"
                      << "  4. Live (uji cepat dari kamera)\n"
                      << "  5. Replay semua rekaman\n"
                      << "  6. Unggah pendaftaran ke server\n"
                      << "  0. Keluar\n";
            const std::string choice = App::ReadLine("Pilih: ");
            if (choice == "1")
                Guarded(App::RunEnroll);
            else if (choice == "2")
                Guarded(App::RunRecord);
            else if (choice == "3")
                Guarded(App::RunGalleryList);
            else if (choice == "4")
                Guarded([]
                        { App::RunLive(0); });
            else if (choice == "5")
                Guarded([]
                        { App::RunReplay(App::RecordingDirectory()); });
            else if (choice == "6")
                Guarded(App::RunUpload);
            else if (choice == "0")
                return;
        }
    }
}

int main(int argc, char **argv)
{
    winrt::init_apartment(winrt::apartment_type::multi_threaded); // COM: WinRT kamera, WinML, dan WIC

    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode.empty())
        return Guarded(Menu);
    if (mode == "daftar")
        return Guarded(App::RunEnroll);
    if (mode == "rekam")
        return Guarded(App::RunRecord);
    if (mode == "galeri")
        return Guarded(App::RunGalleryList);
    if (mode == "live")
        return Guarded([&]
                       { App::RunLive(argc > 2 ? std::stoi(argv[2]) : 0); });
    if (mode == "unggah")
        return Guarded(App::RunUpload);
    if (mode == "replay" && argc > 2)
        return Guarded([&]
                       { App::RunReplay(argv[2]); });

    PrintUsage();
    return 1;
}
