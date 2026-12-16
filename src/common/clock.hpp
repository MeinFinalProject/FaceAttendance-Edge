#pragma once
// Waktu UTC dalam format kontrak Edge-backend: 2026-12-10T01:23:45.678Z
// (ISO 8601, milidetik, akhiran Z = UTC). Karena panjang dan urutan kolomnya selalu sama,
// teks ini bisa dibandingkan seperti string biasa: urut abjad = urut waktu. SQLite memanfaatkannya
// untuk mencari catatan yang sudah jatuh tempo (next_attempt_at <= sekarang).
#include <chrono>
#include <cstdio>
#include <ctime>
#include <string>

namespace FaceRuntime::Common
{
    inline std::string UtcIso(std::chrono::system_clock::time_point at)
    {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(at.time_since_epoch()).count();
        const auto seconds = static_cast<std::time_t>(ms / 1000);
        std::tm utc{};
#ifdef _WIN32
        gmtime_s(&utc, &seconds); // versi aman thread milik MSVC
#else
        gmtime_r(&seconds, &utc);
#endif
        char text[48]{};
        std::snprintf(text, sizeof(text), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                      utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                      utc.tm_hour, utc.tm_min, utc.tm_sec, static_cast<int>(ms % 1000));
        return text;
    }

    inline std::string UtcNowIso()
    {
        return UtcIso(std::chrono::system_clock::now());
    }

    // Waktu sekarang ditambah jeda, misalnya jadwal kirim ulang: UtcIsoAfter(std::chrono::seconds(4)).
    inline std::string UtcIsoAfter(std::chrono::milliseconds delay)
    {
        return UtcIso(std::chrono::system_clock::now() + delay);
    }
}
