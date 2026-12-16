#pragma once
// Pengaturan tampilan jendela di SATU tempat (ukuran, huruf, warna latar).
// Laju dan ukuran gambar yang dikirim ke jendela ada di App::Settings::Preview (app/app_config.hpp),
// karena itu keputusan mode aplikasi, bukan keputusan cara menggambar.
#include "ui/view.hpp"

namespace FaceRuntime::Ui::Settings
{
    inline constexpr int ClientWidth = 960; // ukuran awal area gambar jendela (piksel); jendela boleh diubah
    inline constexpr int ClientHeight = 540;

    inline constexpr wchar_t FontFamily[] = L"Segoe UI";
    inline constexpr float TitleFontSize = 17.0F;
    inline constexpr float LabelFontSize = 14.0F;
    inline constexpr float PanelFontSize = 14.0F;

    inline constexpr float BoxStroke = 3.0F;     // tebal garis kotak wajah
    inline constexpr float PanelOpacity = 0.65F; // latar hitam transparan di belakang judul dan panel
    inline constexpr Color Background{18, 18, 20};
    inline constexpr Color Text{245, 245, 245};
    inline constexpr Color LabelText{10, 10, 10}; // teks di atas pita label berwarna
}
