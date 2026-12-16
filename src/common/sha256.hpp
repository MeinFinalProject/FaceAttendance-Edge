#pragma once
// SHA-256 sebuah berkas, sebagai 64 huruf heksadesimal kecil.
// Dipakai untuk "sidik jari" model ArcFace: galeri dari server hanya boleh dipakai bila embedding-nya
// dibuat model yang PERSIS sama dengan yang terpasang di Edge ini (embedding dua model berbeda tidak
// bisa dibandingkan walau sama-sama 512 angka).
#include <filesystem>
#include <string>

namespace FaceRuntime::Common
{
    // Memakai BCrypt (bawaan Windows, link bcrypt.lib). Berkas dibaca bertahap 1 MB, jadi model
    // 170 MB tidak perlu dimuat utuh ke RAM. Melempar runtime_error bila berkas tidak bisa dibaca.
    [[nodiscard]] std::string FileSha256Hex(std::filesystem::path const &file);
}
