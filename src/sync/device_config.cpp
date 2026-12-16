#include "device_config.hpp"
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <winrt/Windows.Data.Json.h>

namespace FaceRuntime::Sync
{
    std::optional<DeviceConfig> LoadDeviceConfig(std::filesystem::path const &file)
    {
        if (!std::filesystem::exists(file))
        {
            return std::nullopt;
        }
        std::ifstream in(file, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();

        using winrt::Windows::Data::Json::JsonObject;
        JsonObject json;
        if (!JsonObject::TryParse(winrt::to_hstring(text.str()), json))
        {
            throw std::runtime_error(file.string() + " bukan JSON yang sah");
        }
        DeviceConfig config;
        config.serverUrl = std::wstring(json.GetNamedString(L"server_url", L""));
        config.token = std::wstring(json.GetNamedString(L"token", L""));
        while (!config.serverUrl.empty() && config.serverUrl.back() == L'/')
        {
            config.serverUrl.pop_back();
        }
        if (config.serverUrl.empty() || config.token.empty())
        {
            throw std::runtime_error(file.string() + " harus berisi server_url dan token");
        }
        return config;
    }
}
