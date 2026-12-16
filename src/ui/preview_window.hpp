#pragma once
// Adapter jendela untuk Ui::View: satu jendela Win32 dengan THREAD-nya sendiri, digambar Direct2D.
//
// Kenapa thread sendiri: jendela Windows wajib "dipompa" (GetMessage/DispatchMessage) terus-menerus,
// kalau tidak Windows menandainya "Not Responding". Thread pipeline sibuk dengan GPU dan konsol, jadi
// jendela diberi thread khusus. Kedua thread hanya berbagi satu slot Scene (latest-wins, dijaga mutex)
// dan antrean tombol.
//
// Jendela dibuka TANPA merebut fokus (SW_SHOWNOACTIVATE): ketikan NRP tetap masuk ke konsol. Tombol yang
// ditekan saat jendela aktif diteruskan lewat takeKey(), jadi Enter/q bekerja di kedua tempat.
#include <memory>
#include <string>
#include "ui/view.hpp"

namespace FaceRuntime::Ui
{
    class PreviewWindow final : public View
    {
    public:
        explicit PreviewWindow(std::string const &title);
        ~PreviewWindow() override; // menutup jendela dan menunggu thread-nya selesai

        PreviewWindow(PreviewWindow const &) = delete;
        PreviewWindow &operator=(PreviewWindow const &) = delete;

        void show(Scene scene) override;
        [[nodiscard]] bool active() const override;
        [[nodiscard]] bool closedByUser() const override;
        bool takeKey(char &key) override;

    private:
        // "pimpl": header Win32/Direct2D hanya di-include di .cpp, jadi file lain yang memakai
        // PreviewWindow tidak ikut menarik windows.h dan d2d1.h.
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
