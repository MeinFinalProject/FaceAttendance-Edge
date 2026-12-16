#include "sha256.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace FaceRuntime::Common
{
    namespace
    {
        void Check(NTSTATUS status, char const *what)
        {
            if (!BCRYPT_SUCCESS(status))
            {
                throw std::runtime_error(std::string("SHA-256: ") + what + " gagal");
            }
        }
    }

    std::string FileSha256Hex(std::filesystem::path const &file)
    {
        std::ifstream in(file, std::ios::binary);
        if (!in.is_open())
        {
            throw std::runtime_error("Tidak bisa membaca " + file.string());
        }

        // "Algoritma" = penyedia SHA-256 dari Windows; "hash" = satu perhitungan yang sedang berjalan.
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        Check(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0), "membuka algoritma");
        BCRYPT_HASH_HANDLE hash = nullptr;
        NTSTATUS status = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
        if (!BCRYPT_SUCCESS(status))
        {
            BCryptCloseAlgorithmProvider(algorithm, 0);
            Check(status, "membuat hash");
        }

        std::array<UCHAR, 32> digest{};
        std::vector<char> chunk(1 << 20); // 1 MB per bacaan
        while (BCRYPT_SUCCESS(status) && in)
        {
            in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
            const auto got = static_cast<ULONG>(in.gcount());
            if (got > 0)
            {
                status = BCryptHashData(hash, reinterpret_cast<PUCHAR>(chunk.data()), got, 0);
            }
        }
        if (BCRYPT_SUCCESS(status))
        {
            status = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0);
        }
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
        Check(status, "menghitung hash");

        std::string hex;
        hex.reserve(64);
        for (UCHAR byte : digest)
        {
            char pair[3]{};
            std::snprintf(pair, sizeof(pair), "%02x", byte);
            hex += pair;
        }
        return hex;
    }
}
