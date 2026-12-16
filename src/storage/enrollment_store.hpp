#pragma once
// Penyimpanan hasil mode daftar di folder, satu folder per orang:
//
//   data/enroll/<nrp>/
//     embeddings.txt      satu baris per pose: "<pose> v0 v1 ... v511"  (data utama untuk pengenalan)
//     crop_<pose>.png     crop 112x112 yang masuk ArcFace (lossless, untuk dicek mata & migrasi)
//     frame_<pose>.jpg    frame kamera utuh saat pose diambil (arsip)
//     info.json           NRP, model, waktu daftar, kualitas tiap pose
//
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "common/image.hpp"
#include "storage/gallery_store.hpp"

namespace FaceRuntime::Storage
{
    // Satu pose yang sudah diambil.
    struct EnrollSample
    {
        std::string pose;             // frontal, right, left, up, down
        std::vector<float> embedding; // 512 angka, sudah L2-normalized
        float detectionScore = 0.0F;
        float faceWidth = 0.0F; // lebar kotak wajah dalam piksel frame
        std::size_t facesInFrame = 0;
        Common::ImageRgb8 crop;  // 112x112
        Common::ImageRgb8 frame; // frame utuh
    };

    struct EnrolledPerson
    {
        std::string nrp;
        std::size_t embeddings = 0; // jumlah pose yang tersimpan
    };

    struct SaveReport
    {
        std::filesystem::path folder;
        std::vector<std::string> warnings; // misal foto gagal disimpan; embedding tetap tersimpan
    };

    class EnrollmentStore : public GalleryStore
    {
    public:
        explicit EnrollmentStore(std::filesystem::path root); // root = data/enroll

        // NRP sah: 1..32 karakter, hanya huruf dan angka (dipakai juga sebagai nama folder).
        [[nodiscard]] static bool IsValidNrp(std::string_view nrp);

        [[nodiscard]] bool exists(std::string const &nrp) const;
        [[nodiscard]] std::vector<EnrolledPerson> list() const;

        // Simpan satu orang secara utuh. Ditulis dulu ke folder sementara lalu di-rename, jadi folder
        // <nrp> tidak pernah setengah jadi walau program tertutup di tengah jalan. Data lama orang yang
        // sama (daftar ulang) diganti.
        SaveReport savePerson(std::string const &nrp,
                              std::vector<EnrollSample> const &samples,
                              std::string_view modelName);

        std::size_t load(ArcFace::Gallery &into) const override;

        // Semua pose satu orang dari embeddings.txt: pasangan (nama pose, embedding). Kosong bila tidak ada.
        // Dipakai mode unggah untuk mengirim pendaftaran ke server.
        [[nodiscard]] std::vector<std::pair<std::string, std::vector<float>>> poses(std::string const &nrp) const;

        [[nodiscard]] std::filesystem::path const &root() const { return root_; }

    private:
        // Nama folder orang di root (terurut), tanpa folder sementara.
        [[nodiscard]] std::vector<std::string> personFolders() const;

        std::filesystem::path root_;
    };
}
