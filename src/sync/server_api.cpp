#include "server_api.hpp"
#include <cstdlib>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Web.Http.Filters.h>
#include <winrt/Windows.Web.Http.Headers.h>

namespace FaceRuntime::Sync
{
    using namespace winrt::Windows::Web::Http;
    using winrt::Windows::Foundation::AsyncStatus;
    using winrt::Windows::Foundation::Uri;

    ServerApi::ServerApi(DeviceConfig const &config,
                         std::chrono::seconds timeout)
        : baseUrl_(config.serverUrl),
          timeout_(timeout)
    {
        // Filter = lapisan protokol di bawah HttpClient. Dua pengaturan penting:
        //  - tanpa cache: ETag/304 galeri kita tangani sendiri; cache Windows bisa diam-diam
        //    mengembalikan galeri lama seolah-olah 200.
        //  - tanpa redirect otomatis: token tidak boleh ikut terbawa ke alamat lain.
        Filters::HttpBaseProtocolFilter filter;
        filter.AllowAutoRedirect(false);
        filter.CacheControl().ReadBehavior(Filters::HttpCacheReadBehavior::NoCache);
        filter.CacheControl().WriteBehavior(Filters::HttpCacheWriteBehavior::NoCache);
        client_ = HttpClient(filter);
        // Token ikut di SETIAP permintaan: Authorization: Bearer <token>
        client_.DefaultRequestHeaders().Authorization(
            Headers::HttpCredentialsHeaderValue(L"Bearer", config.token));
    }

    HttpResult ServerApi::postJson(std::wstring const &path,
                                   std::string const &json)
    {
        HttpRequestMessage request(HttpMethod::Post(), Uri(baseUrl_ + path));
        request.Content(HttpStringContent(winrt::to_hstring(json),
                                          winrt::Windows::Storage::Streams::UnicodeEncoding::Utf8,
                                          L"application/json"));
        return send(request);
    }

    HttpResult ServerApi::get(std::wstring const &path,
                              std::string const &ifNoneMatch)
    {
        HttpRequestMessage request(HttpMethod::Get(), Uri(baseUrl_ + path));
        if (!ifNoneMatch.empty())
        {
            // "WithoutValidation": ETag berisi tanda kutip, yang ditolak validator header bawaan.
            request.Headers().TryAppendWithoutValidation(L"If-None-Match", winrt::to_hstring(ifNoneMatch));
        }
        return send(request);
    }

    HttpResult ServerApi::send(HttpRequestMessage const &request)
    {
        HttpResult result;
        try
        {
            auto operation = client_.SendRequestAsync(request);
            // wait_for = tunggu paling lama timeout_. Belum selesai -> batalkan dan anggap gagal jaringan.
            if (operation.wait_for(timeout_) != AsyncStatus::Completed)
            {
                operation.Cancel();
                return result; // status 0
            }
            const HttpResponseMessage response = operation.GetResults();
            result.status = static_cast<int>(response.StatusCode());

            const auto headers = response.Headers();
            if (headers.HasKey(L"ETag"))
            {
                result.etag = winrt::to_string(headers.Lookup(L"ETag"));
            }
            if (headers.HasKey(L"Retry-After"))
            {
                result.retryAfterSeconds = std::atoi(winrt::to_string(headers.Lookup(L"Retry-After")).c_str());
            }
            result.body = winrt::to_string(response.Content().ReadAsStringAsync().get());
        }
        catch (winrt::hresult_error const &)
        {
            // Server mati, kabel dicabut, nama host salah, koneksi diputus di tengah: semuanya sama
            // bagi agen, yaitu "coba lagi nanti".
            result = HttpResult{};
        }
        return result;
    }
}
