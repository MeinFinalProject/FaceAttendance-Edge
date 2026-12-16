#include "preview_window.hpp"
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <algorithm>
#include <atomic>
#include <deque>
#include <iostream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>
#include <winrt/base.h>
#include "ui/ui_config.hpp"

namespace FaceRuntime::Ui
{
    namespace
    {
        constexpr wchar_t kClassName[] = L"FaceRuntimePreview";
        constexpr UINT kSceneMessage = WM_APP + 1; // ada Scene baru: gambar ulang
        constexpr UINT kQuitMessage = WM_APP + 2;  // pemilik (destruktor) minta jendela ditutup
        constexpr std::size_t kMaxQueuedKeys = 32;

        std::wstring Widen(std::string const &utf8)
        {
            return std::wstring(winrt::to_hstring(utf8));
        }

        D2D1_COLOR_F ToD2D(Color color, float alpha = 1.0F)
        {
            return D2D1::ColorF(color.r / 255.0F, color.g / 255.0F, color.b / 255.0F, alpha);
        }

        std::string Join(std::vector<std::string> const &lines)
        {
            std::string text;
            for (auto const &line : lines)
            {
                if (!text.empty())
                {
                    text += '\n';
                }
                text += line;
            }
            return text;
        }
    }

    struct PreviewWindow::Impl
    {
        explicit Impl(std::wstring windowTitle) : title(std::move(windowTitle))
        {
            thread = std::jthread([this] { Run(); });
        }

        ~Impl()
        {
            // Dua kemungkinan urutan dengan thread jendela, dua-duanya aman:
            //   jendela sudah ada  -> kirim kQuitMessage, thread menutupnya lalu keluar dari loop;
            //   jendela belum ada  -> thread melihat `quit` begitu jendela selesai dibuat, lalu menutupnya.
            quit = true;
            if (HWND window = hwnd.load())
            {
                PostMessageW(window, kQuitMessage, 0, 0);
            }
            // `thread` adalah anggota TERAKHIR, jadi ia dihancurkan (join) paling dulu, sebelum anggota lain.
        }

        // ---- dipakai thread pemanggil (pipeline) ----
        void submit(Scene scene)
        {
            {
                std::scoped_lock lock(mutex);
                pending = std::move(scene); // scene lama yang belum tergambar langsung dibuang
            }
            if (HWND window = hwnd.load())
            {
                PostMessageW(window, kSceneMessage, 0, 0);
            }
        }

        bool popKey(char &key)
        {
            std::scoped_lock lock(mutex);
            if (keys.empty())
            {
                return false;
            }
            key = keys.front();
            keys.pop_front();
            return true;
        }

        // ---- thread jendela ----
        void Run()
        {
            try
            {
                CreateFactories();
                RegisterWindowClass();

                RECT rect{0, 0, Settings::ClientWidth, Settings::ClientHeight};
                AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
                HWND window = CreateWindowExW(0, kClassName, title.c_str(), WS_OVERLAPPEDWINDOW,
                                              CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                                              rect.bottom - rect.top, nullptr, nullptr,
                                              GetModuleHandleW(nullptr), this);
                if (window == nullptr)
                {
                    throw std::runtime_error("CreateWindowExW gagal (kode " + std::to_string(GetLastError()) + ")");
                }
                ShowWindow(window, SW_SHOWNOACTIVATE); // tampil tanpa merebut fokus dari konsol
                hwnd = window;
                if (quit)
                {
                    DestroyWindow(window);
                }

                MSG message;
                while (GetMessageW(&message, nullptr, 0, 0) > 0)
                {
                    TranslateMessage(&message); // WM_KEYDOWN -> WM_CHAR
                    DispatchMessageW(&message);
                }
            }
            catch (winrt::hresult_error const &error)
            {
                std::cerr << "[!] Jendela tampilan gagal (HRESULT 0x" << std::hex
                          << static_cast<unsigned long>(error.code().value) << std::dec
                          << "). Program lanjut tanpa jendela.\n";
            }
            catch (std::exception const &error)
            {
                std::cerr << "[!] Jendela tampilan gagal: " << error.what() << ". Program lanjut tanpa jendela.\n";
            }
            alive = false;
            hwnd = nullptr;
        }

        void CreateFactories()
        {
            winrt::check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.put()));
            winrt::check_hresult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                                     reinterpret_cast<IUnknown **>(dwrite.put())));
            titleFormat = CreateFormat(Settings::TitleFontSize, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            labelFormat = CreateFormat(Settings::LabelFontSize, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            panelFormat = CreateFormat(Settings::PanelFontSize, DWRITE_FONT_WEIGHT_NORMAL);
        }

        winrt::com_ptr<IDWriteTextFormat> CreateFormat(float size, DWRITE_FONT_WEIGHT weight) const
        {
            winrt::com_ptr<IDWriteTextFormat> format;
            winrt::check_hresult(dwrite->CreateTextFormat(Settings::FontFamily, nullptr, weight,
                                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                          size, L"id-id", format.put()));
            return format;
        }

        static void RegisterWindowClass()
        {
            // Kelas jendela cukup didaftarkan sekali per proses (menu bisa membuka jendela berkali-kali).
            static std::once_flag once;
            std::call_once(once, []
                           {
                WNDCLASSEXW windowClass{};
                windowClass.cbSize = sizeof(windowClass);
                windowClass.style = CS_HREDRAW | CS_VREDRAW;
                windowClass.lpfnWndProc = &Impl::WindowProc;
                windowClass.hInstance = GetModuleHandleW(nullptr);
                windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
                windowClass.lpszClassName = kClassName;
                if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
                {
                    throw std::runtime_error("RegisterClassExW gagal");
                } });
        }

        // Windows memanggil fungsi statis; `this` disimpan di GWLP_USERDATA saat WM_NCCREATE.
        static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
        {
            if (message == WM_NCCREATE)
            {
                auto const *create = reinterpret_cast<CREATESTRUCTW const *>(lParam);
                SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
            }
            auto *self = reinterpret_cast<Impl *>(GetWindowLongPtrW(window, GWLP_USERDATA));
            return self != nullptr ? self->Handle(window, message, wParam, lParam)
                                   : DefWindowProcW(window, message, wParam, lParam);
        }

        LRESULT Handle(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
        {
            switch (message)
            {
            case kSceneMessage:
                InvalidateRect(window, nullptr, FALSE); // beberapa permintaan digabung Windows jadi satu WM_PAINT
                return 0;
            case kQuitMessage:
                DestroyWindow(window);
                return 0;
            case WM_CLOSE: // tombol X
                closedByUser = true;
                DestroyWindow(window);
                return 0;
            case WM_DESTROY:
                alive = false;
                ReleaseDeviceResources();
                PostQuitMessage(0);
                return 0;
            case WM_SIZE:
                if (target)
                {
                    target->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
                }
                return 0;
            case WM_ERASEBKGND:
                return 1; // seluruh area digambar Direct2D; tanpa ini jendela berkedip
            case WM_PAINT:
            {
                PAINTSTRUCT paint;
                BeginPaint(window, &paint);
                Render(window);
                EndPaint(window, &paint);
                return 0;
            }
            case WM_CHAR:
            {
                std::scoped_lock lock(mutex);
                if (keys.size() < kMaxQueuedKeys)
                {
                    keys.push_back(static_cast<char>(wParam));
                }
                return 0;
            }
            default:
                return DefWindowProcW(window, message, wParam, lParam);
            }
        }

        // Objek "device" Direct2D bisa hilang (driver GPU di-reset, layar dicabut): dibuat ulang saat perlu.
        void CreateDeviceResources(HWND window)
        {
            if (target)
            {
                return;
            }
            RECT client{};
            GetClientRect(window, &client);
            // DPI 96: satu satuan Direct2D = satu piksel jendela, jadi hitungan letak tetap sederhana.
            winrt::check_hresult(d2d->CreateHwndRenderTarget(
                D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96.0F, 96.0F),
                D2D1::HwndRenderTargetProperties(window, D2D1::SizeU(static_cast<UINT32>(client.right - client.left),
                                                                     static_cast<UINT32>(client.bottom - client.top))),
                target.put()));
            winrt::check_hresult(target->CreateSolidColorBrush(ToD2D(Settings::Text), brush.put()));
            bitmap = nullptr;
            imageDirty = true;
        }

        void ReleaseDeviceResources()
        {
            bitmap = nullptr;
            brush = nullptr;
            target = nullptr;
        }

        void Render(HWND window)
        {
            {
                std::scoped_lock lock(mutex);
                if (pending)
                {
                    current = std::move(*pending);
                    pending.reset();
                    imageDirty = true;
                }
            }
            CreateDeviceResources(window);

            target->BeginDraw();
            target->SetTransform(D2D1::Matrix3x2F::Identity());
            target->Clear(ToD2D(Settings::Background));
            const D2D1_SIZE_F size = target->GetSize();

            if (!current.image.empty())
            {
                UploadImage();
                const D2D1_RECT_F image = FitRect(size);
                target->DrawBitmap(bitmap.get(), image, 1.0F, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                DrawBoxes(image);
            }
            else
            {
                DrawTextBlock("Menunggu gambar...", titleFormat.get(), 16.0F, size.height / 2.0F, size.width, false);
            }
            if (!current.title.empty())
            {
                DrawTextBlock(current.title, titleFormat.get(), 0.0F, 0.0F, size.width, true);
            }
            if (!current.lines.empty())
            {
                const std::string text = Join(current.lines);
                const auto layout = Layout(text, panelFormat.get(), size.width * 0.7F);
                DWRITE_TEXT_METRICS metrics{};
                layout->GetMetrics(&metrics);
                DrawTextBlock(text, panelFormat.get(), 0.0F, size.height - metrics.height - 16.0F, size.width * 0.7F, true);
            }

            if (target->EndDraw() == D2DERR_RECREATE_TARGET)
            {
                ReleaseDeviceResources(); // dibuat ulang di WM_PAINT berikutnya
            }
        }

        // Gambar dipasang sebesar mungkin di jendela tanpa mengubah rasio (sisa = pita gelap).
        D2D1_RECT_F FitRect(D2D1_SIZE_F area) const
        {
            const float width = static_cast<float>(current.image.width);
            const float height = static_cast<float>(current.image.height);
            const float scale = std::min(area.width / width, area.height / height);
            const float left = (area.width - width * scale) / 2.0F;
            const float top = (area.height - height * scale) / 2.0F;
            return D2D1::RectF(left, top, left + width * scale, top + height * scale);
        }

        // RGB (3 byte) -> BGRA (4 byte), format yang dipahami bitmap Direct2D.
        void UploadImage()
        {
            if (!imageDirty)
            {
                return;
            }
            const auto &image = current.image;
            const D2D1_SIZE_U size = D2D1::SizeU(image.width, image.height);
            if (!bitmap || bitmap->GetPixelSize().width != size.width || bitmap->GetPixelSize().height != size.height)
            {
                bitmap = nullptr;
                const auto properties = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
                winrt::check_hresult(target->CreateBitmap(size, nullptr, 0, properties, bitmap.put()));
            }
            const std::size_t pixels = static_cast<std::size_t>(image.width) * image.height;
            bgra.resize(pixels * 4);
            for (std::size_t i = 0; i < pixels; ++i)
            {
                bgra[i * 4 + 0] = image.pixels[i * 3 + 2];
                bgra[i * 4 + 1] = image.pixels[i * 3 + 1];
                bgra[i * 4 + 2] = image.pixels[i * 3 + 0];
                bgra[i * 4 + 3] = 255;
            }
            winrt::check_hresult(bitmap->CopyFromMemory(nullptr, bgra.data(), image.width * 4));
            imageDirty = false;
        }

        void DrawBoxes(D2D1_RECT_F image)
        {
            const float sourceWidth = static_cast<float>(current.sourceWidth > 0 ? current.sourceWidth : current.image.width);
            const float sourceHeight = static_cast<float>(current.sourceHeight > 0 ? current.sourceHeight : current.image.height);
            const float sx = (image.right - image.left) / sourceWidth;
            const float sy = (image.bottom - image.top) / sourceHeight;

            for (auto const &box : current.boxes)
            {
                const D2D1_RECT_F rect = D2D1::RectF(image.left + box.left * sx, image.top + box.top * sy,
                                                     image.left + box.right * sx, image.top + box.bottom * sy);
                brush->SetColor(ToD2D(box.color));
                target->DrawRectangle(rect, brush.get(), Settings::BoxStroke);
                if (box.label.empty())
                {
                    continue;
                }

                // Pita label di atas kotak (di dalam kotak bila kotak menempel ke tepi atas gambar).
                const auto layout = Layout(box.label, labelFormat.get(), 400.0F);
                DWRITE_TEXT_METRICS metrics{};
                layout->GetMetrics(&metrics);
                const float pad = 4.0F;
                const float bandHeight = metrics.height + pad;
                const float top = rect.top - bandHeight >= image.top ? rect.top - bandHeight : rect.top;
                const D2D1_RECT_F band = D2D1::RectF(rect.left - Settings::BoxStroke / 2.0F, top,
                                                     rect.left + metrics.width + 2.0F * pad, top + bandHeight);
                target->FillRectangle(band, brush.get());
                brush->SetColor(ToD2D(Settings::LabelText));
                target->DrawTextLayout(D2D1::Point2F(band.left + pad, top + pad / 2.0F), layout.get(), brush.get());
            }
        }

        // Teks di atas latar hitam transparan (judul dan panel), atau teks biasa bila `withBackground` false.
        void DrawTextBlock(std::string const &text, IDWriteTextFormat *format, float left, float top, float maxWidth,
                           bool withBackground)
        {
            const float pad = 8.0F;
            const auto layout = Layout(text, format, std::max(1.0F, maxWidth - 2.0F * pad));
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            if (withBackground)
            {
                brush->SetColor(D2D1::ColorF(0.0F, 0.0F, 0.0F, Settings::PanelOpacity));
                target->FillRectangle(D2D1::RectF(left, top, left + metrics.width + 2.0F * pad,
                                                  top + metrics.height + 2.0F * pad),
                                      brush.get());
            }
            brush->SetColor(ToD2D(Settings::Text));
            target->DrawTextLayout(D2D1::Point2F(left + pad, top + pad), layout.get(), brush.get());
        }

        winrt::com_ptr<IDWriteTextLayout> Layout(std::string const &text, IDWriteTextFormat *format, float maxWidth) const
        {
            const std::wstring wide = Widen(text);
            winrt::com_ptr<IDWriteTextLayout> layout;
            winrt::check_hresult(dwrite->CreateTextLayout(wide.c_str(), static_cast<UINT32>(wide.size()), format,
                                                          maxWidth, 10000.0F, layout.put()));
            return layout;
        }

        // ---- data bersama (dijaga `mutex`) ----
        std::mutex mutex;
        std::optional<Scene> pending;
        std::deque<char> keys;

        // ---- status yang dibaca kedua thread ----
        std::atomic<HWND> hwnd{nullptr};
        std::atomic<bool> alive{true}; // true sampai jendela ditutup atau gagal dibuat
        std::atomic<bool> closedByUser{false};
        std::atomic<bool> quit{false};

        // ---- milik thread jendela saja ----
        std::wstring title;
        Scene current;
        bool imageDirty = false;
        std::vector<std::uint8_t> bgra;
        winrt::com_ptr<ID2D1Factory> d2d;
        winrt::com_ptr<IDWriteFactory> dwrite;
        winrt::com_ptr<IDWriteTextFormat> titleFormat;
        winrt::com_ptr<IDWriteTextFormat> labelFormat;
        winrt::com_ptr<IDWriteTextFormat> panelFormat;
        winrt::com_ptr<ID2D1HwndRenderTarget> target;
        winrt::com_ptr<ID2D1SolidColorBrush> brush;
        winrt::com_ptr<ID2D1Bitmap> bitmap;

        std::jthread thread; // HARUS anggota terakhir (lihat destruktor)
    };

    PreviewWindow::PreviewWindow(std::string const &title) : impl_(std::make_unique<Impl>(Widen(title))) {}

    PreviewWindow::~PreviewWindow() = default;

    void PreviewWindow::show(Scene scene)
    {
        if (impl_->alive)
        {
            impl_->submit(std::move(scene));
        }
    }

    bool PreviewWindow::active() const
    {
        return impl_->alive;
    }

    bool PreviewWindow::closedByUser() const
    {
        return impl_->closedByUser;
    }

    bool PreviewWindow::takeKey(char &key)
    {
        return impl_->popKey(key);
    }
}
