#pragma once
// UUIDv7 (RFC 9562): id unik yang URUT MENURUT WAKTU pembuatannya.
//
//   0193b6a2-6f1e-7c3a-9d41-5b2e8f0a1c77
//   \__________/ |\_/ |\______________/
//   48 bit waktu |  acak (74 bit total)
//   (milidetik)  versi 7, lalu varian "10" di awal kelompok ke-4
//
// Dibuat di Edge (bukan di server) supaya catatan sudah punya identitas tetap sejak ditulis ke outbox.
// Kalau catatan yang sama terkirim dua kali (jawaban server hilang di jalan), server mengenalinya dari
// event_id yang sama dan menjawab "duplicate", bukan mencatat kehadiran dua kali.
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>

namespace FaceRuntime::Common
{
    inline std::string NewUuidV7()
    {
        std::array<std::uint8_t, 16> b{};

        // 6 byte pertama: milidetik sejak 1970 (big-endian, jadi urut abjad = urut waktu).
        const auto ms = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                       std::chrono::system_clock::now().time_since_epoch())
                                                       .count());
        for (int i = 0; i < 6; ++i)
        {
            b[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(ms >> (40 - 8 * i));
        }

        // 10 byte sisanya acak dari sumber acak sistem operasi.
        std::random_device random;
        for (std::size_t i = 6; i < b.size(); ++i)
        {
            b[i] = static_cast<std::uint8_t>(random());
        }
        b[6] = static_cast<std::uint8_t>((b[6] & 0x0F) | 0x70); // versi 7
        b[8] = static_cast<std::uint8_t>((b[8] & 0x3F) | 0x80); // varian RFC (bit "10")

        char text[37]{};
        std::snprintf(text, sizeof(text),
                      "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                      b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
                      b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
        return text;
    }
}
