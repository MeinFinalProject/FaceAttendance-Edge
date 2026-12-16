#include "preview.hpp"
#include <utility>
#include "app/app_config.hpp"
#include "app/console.hpp"
#include "common/nv12.hpp"
#include "common/text.hpp"

namespace FaceRuntime::App
{
    Ui::Color StatusColor(Pipeline::Status status)
    {
        switch (status)
        {
        case Pipeline::Status::Live:
            return Palette::Warn;
        case Pipeline::Status::Identified:
            return Palette::Good;
        case Pipeline::Status::Spoof:
            return Palette::Bad;
        case Pipeline::Status::Pending:
        default:
            return Palette::Muted;
        }
    }

    Ui::Box ToBox(Common::BoxXyxy const &box, Ui::Color color, std::string label)
    {
        return {box.topLeft.x, box.topLeft.y, box.bottomRight.x, box.bottomRight.y, color, std::move(label)};
    }

    Ui::Box ToBox(Pipeline::FaceResult const &result)
    {
        std::string label = "#" + std::to_string(result.trackletId) + " ";
        switch (result.status)
        {
        case Pipeline::Status::Identified:
            label += result.nrp + " " + Common::Fixed(result.similarity, 2);
            break;
        case Pipeline::Status::Spoof:
            label += "SPOOF";
            break;
        case Pipeline::Status::Live:
            label += "Live";
            break;
        case Pipeline::Status::Pending:
            label += "Pending " + Common::Fixed(result.liveScore, 1);
            break;
        }
        return ToBox(result.box, StatusColor(result.status), std::move(label));
    }

    Preview::Preview(Ui::View &view, Gpu::GpuContext *gpu, Preprocess::FrameSize source)
        : view_(view), gpu_(gpu), source_(source)
    {
    }

    bool Preview::due() const
    {
        return view_.active() && std::chrono::steady_clock::now() - last_ >= Settings::Preview::MinInterval;
    }

    Ui::Scene Preview::emptyScene()
    {
        last_ = std::chrono::steady_clock::now();
        Ui::Scene scene;
        scene.sourceWidth = source_.width;
        scene.sourceHeight = source_.height;
        return scene;
    }

    Ui::Scene Preview::fromGpu(Capture::Frame const &frame)
    {
        Ui::Scene scene = emptyScene();
        if (gpu_ == nullptr)
        {
            return scene;
        }
        if (!snapshot_)
        {
            snapshot_ = std::make_unique<Preprocess::FrameSnapshot>(*gpu_, source_, Settings::Preview::Width);
        }
        scene.image = snapshot_->take(frame.nv12());
        return scene;
    }

    Ui::Scene Preview::fromNv12(std::vector<std::uint8_t> const &nv12)
    {
        Ui::Scene scene = emptyScene();
        // Faktor perkecil bulat dan genap (NV12 berbagi warna per blok 2x2): 1280 -> 640 = 2.
        const std::uint32_t ratio = source_.width / Settings::Preview::Width;
        const std::uint32_t step = ratio >= 2 ? ratio - ratio % 2 : 1;
        scene.image = Common::Nv12ToRgb(nv12, source_.width, source_.height, step);
        return scene;
    }

    void EventLog::add(std::string line)
    {
        lines_.push_back(std::move(line));
        while (lines_.size() > Settings::Preview::LogLines)
        {
            lines_.pop_front();
        }
    }

    void RateMeter::tick()
    {
        const auto now = std::chrono::steady_clock::now();
        if (last_.time_since_epoch().count() != 0)
        {
            const double seconds = std::chrono::duration<double>(now - last_).count();
            if (seconds > 0.0)
            {
                const double instant = 1.0 / seconds;
                rate_ = rate_ == 0.0 ? instant : 0.9 * rate_ + 0.1 * instant;
            }
        }
        last_ = now;
    }

    bool KeyPressed(Ui::View &view, char &key)
    {
        return App::KeyPressed(key) || view.takeKey(key);
    }
}
