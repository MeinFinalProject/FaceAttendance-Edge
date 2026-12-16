#pragma once
// Bentuk data "di kabel" yang disepakati Edge dan backend:
//   - embedding = 512 float32 little-endian (2.048 byte) -> base64
//   - gambar    = isi berkas JPEG/PNG -> base64
// Base64 mengubah byte sembarang menjadi huruf yang aman ditaruh di dalam string JSON
// (3 byte -> 4 huruf, jadi ukurannya naik sepertiga).
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace FaceRuntime::Sync
{
    [[nodiscard]] std::string Base64Encode(std::vector<std::uint8_t> const &bytes);
    [[nodiscard]] std::vector<std::uint8_t> Base64Decode(std::string const &text);

    [[nodiscard]] std::string EmbeddingToBase64(std::vector<float> const &embedding);
    // std::nullopt bila hasil decode bukan tepat 2.048 byte.
    [[nodiscard]] std::optional<std::vector<float>> EmbeddingFromBase64(std::string const &text);

    // Seluruh isi berkas sebagai byte (misalnya crop_frontal.png). Kosong bila tidak bisa dibaca.
    [[nodiscard]] std::vector<std::uint8_t> ReadFileBytes(std::filesystem::path const &file);
}
