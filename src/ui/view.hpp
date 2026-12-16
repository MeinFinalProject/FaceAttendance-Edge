#pragma once
// Port tampilan. Mode aplikasi hanya menyerahkan "apa yang harus terlihat" (Scene); adapter yang
// memutuskan cara menampilkannya:
//   PreviewWindow  jendela Win32 yang digambar Direct2D, di thread-nya sendiri (ui/preview_window.hpp)
//   headless       tidak menampilkan apa pun dan tidak membuat apa pun (pengujian, replay, server tanpa layar)
// Lapisan ui/ hanya bergantung pada common/: tidak tahu soal kamera, GPU, pipeline, atau status tracklet.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "common/image.hpp"

namespace FaceRuntime::Ui
{
    struct Color
    {
        std::uint8_t r = 255;
        std::uint8_t g = 255;
        std::uint8_t b = 255;
    };

    // Kotak berlabel di atas gambar. Koordinat dalam piksel FRAME SUMBER (mis. 1280x720), bukan piksel
    // gambar yang dikirim: adapter yang menskalakannya, jadi pemanggil tidak perlu tahu ukuran jendela.
    struct Box
    {
        float left = 0.0F;
        float top = 0.0F;
        float right = 0.0F;
        float bottom = 0.0F;
        Color color;
        std::string label;
    };

    // Satu "layar penuh": gambar, kotak, satu baris judul, dan panel teks di kiri bawah.
    struct Scene
    {
        Common::ImageRgb8 image;        // boleh lebih kecil dari frame sumber
        std::uint32_t sourceWidth = 0;  // ukuran frame asli, untuk menskalakan Box
        std::uint32_t sourceHeight = 0;
        std::vector<Box> boxes;
        std::string title;              // satu baris di atas gambar
        std::vector<std::string> lines; // panel kiri bawah; baris pertama paling lama
    };

    class View
    {
    public:
        virtual ~View() = default;

        // Serahkan scene terbaru. Tidak memblokir. Scene yang belum sempat digambar diganti (latest-wins),
        // jadi thread pemanggil tidak pernah menunggu layar.
        virtual void show(Scene scene) = 0;

        // false = tidak ada yang melihat (headless, jendela gagal dibuat, atau sudah ditutup). Pemanggil
        // sebaiknya tidak membuat Scene sama sekali: headless tidak membayar biaya apa pun.
        [[nodiscard]] virtual bool active() const = 0;

        // true = orangnya menutup jendela (tombol X). Mode live dan rekam menganggapnya "berhenti".
        [[nodiscard]] virtual bool closedByUser() const = 0;

        // Tombol yang ditekan saat jendela aktif (Enter = '\r'). false = tidak ada.
        virtual bool takeKey(char &key) = 0;
    };

    enum class ViewMode
    {
        Window,
        Headless
    };

    [[nodiscard]] char const *ToString(ViewMode mode);

    // Pabrik adapter. `title` = judul jendela (diabaikan oleh headless).
    [[nodiscard]] std::unique_ptr<View> CreateView(ViewMode mode, std::string const &title);
}
