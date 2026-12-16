#include "wire_format.hpp"
#include <cstring>
#include <fstream>
#include <iterator>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Storage.Streams.h>
#include "vision/models/arcface.hpp"

namespace FaceRuntime::Sync
{
    using winrt::Windows::Security::Cryptography::CryptographicBuffer;

    std::string Base64Encode(std::vector<std::uint8_t> const &bytes)
    {
        // CryptographicBuffer = pembungkus base64 bawaan Windows (tidak perlu menulis sendiri).
        const auto buffer = CryptographicBuffer::CreateFromByteArray(bytes);
        return winrt::to_string(CryptographicBuffer::EncodeToBase64String(buffer));
    }

    std::vector<std::uint8_t> Base64Decode(std::string const &text)
    {
        try
        {
            const auto buffer = CryptographicBuffer::DecodeFromBase64String(winrt::to_hstring(text));
            winrt::com_array<std::uint8_t> bytes;
            CryptographicBuffer::CopyToByteArray(buffer, bytes);
            return {bytes.begin(), bytes.end()};
        }
        catch (winrt::hresult_error const &)
        {
            return {}; // teks bukan base64 yang sah
        }
    }

    std::string EmbeddingToBase64(std::vector<float> const &embedding)
    {
        std::vector<std::uint8_t> bytes(embedding.size() * sizeof(float));
        std::memcpy(bytes.data(), embedding.data(), bytes.size()); // x86/x64 sudah little-endian
        return Base64Encode(bytes);
    }

    std::optional<std::vector<float>> EmbeddingFromBase64(std::string const &text)
    {
        const auto bytes = Base64Decode(text);
        if (bytes.size() != ArcFace::kEmbeddingSize * sizeof(float))
        {
            return std::nullopt;
        }
        std::vector<float> embedding(ArcFace::kEmbeddingSize);
        std::memcpy(embedding.data(), bytes.data(), bytes.size());
        return embedding;
    }

    std::vector<std::uint8_t> ReadFileBytes(std::filesystem::path const &file)
    {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }
}
