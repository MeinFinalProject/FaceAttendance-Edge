// MODE UNGGAH (bagian 2): kirim setiap orang di data/enroll/<nrp>/ ke server sebagai pengajuan
// pendaftaran (5 embedding + 5 crop). Butuh data/device.json (alamat server + token perangkat).
// Setelah dosen wali menyetujui, server menerbitkan galeri baru dan semua Edge mengunduhnya lewat
// agen sinkronisasi di mode live. Data daftar lama tidak perlu diambil ulang.
#include <iostream>
#include <stdexcept>
#include <string>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include "app/modes.hpp"
#include "common/sha256.hpp"
#include "storage/enrollment_store.hpp"
#include "sync/device_config.hpp"
#include "sync/server_api.hpp"
#include "sync/sync_config.hpp"
#include "sync/wire_format.hpp"
#include "vision/pipeline.hpp"

namespace FaceRuntime::App
{
    namespace
    {
        using winrt::Windows::Data::Json::JsonArray;
        using winrt::Windows::Data::Json::JsonObject;
        using winrt::Windows::Data::Json::JsonValue;

        Sync::DeviceConfig RequireDeviceConfig()
        {
            auto device = Sync::LoadDeviceConfig(DeviceConfigPath());
            if (!device)
            {
                throw std::runtime_error(DeviceConfigPath().string() +
                                         " belum ada. Isi {\"server_url\": \"...\", \"token\": \"...\"} dari backend.");
            }
            return *device;
        }

        JsonValue Text(std::string const &value)
        {
            return JsonValue::CreateStringValue(winrt::to_hstring(value));
        }

        // Badan POST /api/device/enrollments untuk satu orang: NRP, hash model, lima pose (embedding + crop).
        std::string EnrollmentJson(Storage::EnrollmentStore const &store, std::string const &nrp,
                                   std::string const &modelSha256)
        {
            JsonArray poses;
            for (auto const &[pose, embedding] : store.poses(nrp))
            {
                JsonObject o;
                o.SetNamedValue(L"pose", Text(pose));
                o.SetNamedValue(L"embedding", Text(Sync::EmbeddingToBase64(embedding)));
                // crop_<pose>.png = crop 112x112 yang masuk ArcFace: dosen wali melihatnya sebelum menyetujui.
                const auto png = Sync::ReadFileBytes(store.root() / nrp / ("crop_" + pose + ".png"));
                o.SetNamedValue(L"crop_png", Text(png.empty() ? std::string() : Sync::Base64Encode(png)));
                poses.Append(o);
            }
            JsonObject root;
            root.SetNamedValue(L"nrp", Text(nrp));
            root.SetNamedValue(L"model_sha256", Text(modelSha256));
            root.SetNamedValue(L"poses", poses);
            return winrt::to_string(root.Stringify());
        }
    }

    void RunUpload()
    {
        const auto device = RequireDeviceConfig();
        std::cout << "Menghitung sidik jari model ArcFace...\n";
        const std::string modelSha256 = Common::FileSha256Hex(ModelDirectory() / Pipeline::kArcFaceModel);

        Storage::EnrollmentStore store(EnrollDirectory());
        Sync::ServerApi api(device);
        int accepted = 0;
        int failed = 0;
        for (auto const &person : store.list())
        {
            const auto response = api.postJson(Sync::Routes::Enrollments,
                                               EnrollmentJson(store, person.nrp, modelSha256));
            std::cout << "  " << person.nrp << " (" << person.embeddings << " pose): ";
            if (response.status == 201)
            {
                ++accepted;
                std::cout << "terkirim, menunggu persetujuan dosen wali\n";
            }
            else
            {
                ++failed;
                std::cout << (response.status == 0 ? std::string("server tidak terjangkau")
                                                   : "ditolak " + std::to_string(response.status) + " " + response.body)
                          << "\n";
            }
        }
        std::cout << accepted << " terkirim, " << failed << " gagal.\n";
    }
}
