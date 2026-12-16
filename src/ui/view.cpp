#include "view.hpp"
#include "ui/preview_window.hpp"

namespace FaceRuntime::Ui
{
    namespace
    {
        // Adapter "tanpa layar": tidak menyimpan apa pun. active() = false memberi tahu pemanggil supaya
        // tidak membuat Scene sama sekali (tidak ada baca-balik GPU, tidak ada konversi warna).
        class HeadlessView final : public View
        {
        public:
            void show(Scene) override {}
            [[nodiscard]] bool active() const override { return false; }
            [[nodiscard]] bool closedByUser() const override { return false; }
            bool takeKey(char &) override { return false; }
        };
    }

    char const *ToString(ViewMode mode)
    {
        return mode == ViewMode::Window ? "jendela" : "headless";
    }

    std::unique_ptr<View> CreateView(ViewMode mode, std::string const &title)
    {
        if (mode == ViewMode::Window)
        {
            return std::make_unique<PreviewWindow>(title);
        }
        return std::make_unique<HeadlessView>();
    }
}
