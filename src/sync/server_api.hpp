#pragma once
// Klien HTTP ke backend. Hanya urusan HTTP (kirim, tunggu, baca jawaban); isi JSON dan arti
// jawabannya diurus pemanggil (sync_agent.cpp, upload_mode.cpp).
//
// Memakai Windows.Web.Http.HttpClient (keluarga C++/WinRT yang sama dengan kamera), jadi tidak ada
// pustaka HTTP tambahan. Setiap permintaan punya batas waktu: jaringan yang menggantung tidak boleh
// membuat agen ikut menggantung selamanya.
//
// Wajib dipanggil dari thread MTA (winrt::init_apartment(multi_threaded)): fungsi di sini MENUNGGU
// hasil async (.get / wait_for), dan menunggu seperti itu dilarang di thread STA (thread UI).
#include <chrono>
#include <string>
#include <winrt/Windows.Web.Http.h>
#include "sync/device_config.hpp"
#include "sync/sync_config.hpp"

namespace FaceRuntime::Sync
{
    struct HttpResult
    {
        int status = 0;             // kode HTTP; 0 = tidak ada jawaban (jaringan putus, timeout, DNS gagal)
        std::string body;           // badan jawaban (UTF-8)
        std::string etag;           // header ETag, bila ada
        int retryAfterSeconds = -1; // header Retry-After dalam detik, -1 bila tidak ada
    };

    class ServerApi
    {
    public:
        explicit ServerApi(DeviceConfig const &config,
                           std::chrono::seconds timeout = Settings::HttpTimeout);

        // POST JSON ke `path` (misalnya Routes::AttendanceEvents).
        [[nodiscard]] HttpResult postJson(std::wstring const &path,
                                          std::string const &json);
        // GET `path`; bila `ifNoneMatch` diisi, dikirim sebagai If-None-Match (server bisa menjawab 304).
        [[nodiscard]] HttpResult get(std::wstring const &path,
                                     std::string const &ifNoneMatch = {});

    private:
        [[nodiscard]] HttpResult send(winrt::Windows::Web::Http::HttpRequestMessage const &request);

        std::wstring baseUrl_;
        std::chrono::seconds timeout_;
        winrt::Windows::Web::Http::HttpClient client_{nullptr};
    };
}
