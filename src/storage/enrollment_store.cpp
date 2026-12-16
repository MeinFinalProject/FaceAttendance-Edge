#include "enrollment_store.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>
#include "common/image_io.hpp"
#include "common/text.hpp"

namespace FaceRuntime::Storage
{
    namespace
    {
        constexpr char const *kEmbeddingsFile = "embeddings.txt";

        // Baca embeddings.txt satu orang. Baris rusak dilewati dengan peringatan, tidak menggagalkan semuanya.
        std::vector<std::pair<std::string, std::vector<float>>> ReadEmbeddings(std::filesystem::path const &file)
        {
            std::vector<std::pair<std::string, std::vector<float>>> rows;
            std::ifstream in(file);
            if (!in.is_open())
            {
                return rows;
            }
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back(); // file sempat dibuka/diedit di Notepad (CRLF)
                }
                if (line.empty())
                {
                    continue;
                }
                std::istringstream stream(line);
                std::string pose;
                stream >> pose;

                std::vector<float> embedding;
                embedding.reserve(ArcFace::kEmbeddingSize);
                float value = 0.0F;
                while (stream >> value)
                {
                    embedding.push_back(value);
                }
                // Harus tepat 512 angka dan seluruh baris terbaca (tidak ada token rusak di tengah).
                if (pose.empty() || embedding.size() != ArcFace::kEmbeddingSize || !stream.eof())
                {
                    std::cerr << "[peringatan] baris rusak dilewati di " << file.string() << "\n";
                    continue;
                }
                rows.emplace_back(std::move(pose), std::move(embedding));
            }
            return rows;
        }

        void WriteEmbeddings(std::filesystem::path const &file, std::vector<EnrollSample> const &samples)
        {
            std::ofstream out(file, std::ios::trunc);
            if (!out.is_open())
            {
                throw std::runtime_error("Gagal menulis " + file.string());
            }
            // max_digits10 (= 9 untuk float): angka yang ditulis lalu dibaca lagi PERSIS sama bitnya.
            out << std::setprecision(std::numeric_limits<float>::max_digits10);
            for (auto const &sample : samples)
            {
                out << sample.pose;
                for (float value : sample.embedding)
                {
                    out << ' ' << value;
                }
                out << '\n';
            }
            out.flush();
            if (!out)
            {
                throw std::runtime_error("Gagal menulis " + file.string() + " (disk penuh?)");
            }
        }

        void WriteInfo(std::filesystem::path const &file, std::string const &nrp,
                       std::vector<EnrollSample> const &samples, std::string_view modelName)
        {
            std::ofstream out(file, std::ios::trunc);
            out << "{\n"
                << "  \"nrp\": \"" << Common::JsonEscape(nrp) << "\",\n"
                << "  \"model\": \"" << Common::JsonEscape(modelName) << "\",\n"
                << "  \"enrolled_at\": \"" << Common::IsoLocalTime() << "\",\n"
                << "  \"poses\": [\n";
            for (std::size_t i = 0; i < samples.size(); ++i)
            {
                auto const &s = samples[i];
                out << "    {\"pose\": \"" << Common::JsonEscape(s.pose) << "\""
                    << ", \"det_score\": " << s.detectionScore
                    << ", \"face_width\": " << s.faceWidth
                    << ", \"faces_in_frame\": " << s.facesInFrame << "}"
                    << (i + 1 < samples.size() ? ",\n" : "\n");
            }
            out << "  ]\n}\n";
        }
    }

    EnrollmentStore::EnrollmentStore(std::filesystem::path root)
        : root_(std::move(root))
    {
        std::filesystem::create_directories(root_);
    }

    bool EnrollmentStore::IsValidNrp(std::string_view nrp)
    {
        if (nrp.empty() || nrp.size() > 32)
        {
            return false;
        }
        return std::all_of(nrp.begin(), nrp.end(), [](char ch)
                           { return std::isalnum(static_cast<unsigned char>(ch)) != 0; });
    }

    bool EnrollmentStore::exists(std::string const &nrp) const
    {
        return std::filesystem::exists(root_ / nrp / kEmbeddingsFile);
    }

    std::vector<std::string> EnrollmentStore::personFolders() const
    {
        std::vector<std::string> names;
        for (auto const &entry : std::filesystem::directory_iterator(root_))
        {
            std::string name = entry.path().filename().string();
            // Folder berawalan titik = folder sementara (.tmp-*, .old-*), bukan data orang.
            if (entry.is_directory() && !name.empty() && name.front() != '.')
            {
                names.push_back(std::move(name));
            }
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    std::vector<EnrolledPerson> EnrollmentStore::list() const
    {
        std::vector<EnrolledPerson> people;
        for (auto const &name : personFolders())
        {
            const auto rows = ReadEmbeddings(root_ / name / kEmbeddingsFile);
            if (!rows.empty())
            {
                people.push_back({name, rows.size()});
            }
        }
        return people;
    }

    SaveReport EnrollmentStore::savePerson(std::string const &nrp,
                                           std::vector<EnrollSample> const &samples,
                                           std::string_view modelName)
    {
        if (!IsValidNrp(nrp))
        {
            throw std::invalid_argument("NRP tidak sah: " + nrp);
        }
        if (samples.empty())
        {
            throw std::invalid_argument("Tidak ada pose untuk disimpan.");
        }
        for (auto const &sample : samples)
        {
            if (sample.embedding.size() != ArcFace::kEmbeddingSize)
            {
                throw std::invalid_argument("Embedding pose " + sample.pose + " tidak 512 angka.");
            }
        }

        SaveReport report;
        report.folder = root_ / nrp;
        const auto temp = root_ / (".tmp-" + nrp);
        const auto old = root_ / (".old-" + nrp);

        std::filesystem::remove_all(temp); // sisa percobaan sebelumnya yang gagal
        std::filesystem::create_directories(temp);

        // 1) Embedding dulu: inilah data yang benar-benar dipakai untuk mengenali. Kalau ini gagal, batal.
        WriteEmbeddings(temp / kEmbeddingsFile, samples);

        // 2) Foto: kalau gagal, cukup diberi peringatan (embedding sudah aman).
        for (auto const &sample : samples)
        {
            try
            {
                if (!sample.crop.empty())
                    Common::SavePng(temp / ("crop_" + sample.pose + ".png"), sample.crop);
                if (!sample.frame.empty())
                    Common::SaveJpeg(temp / ("frame_" + sample.pose + ".jpg"), sample.frame, 0.92F);
            }
            catch (std::exception const &error)
            {
                report.warnings.push_back("foto pose " + sample.pose + " gagal disimpan: " + error.what());
            }
        }
        try
        {
            WriteInfo(temp / "info.json", nrp, samples, modelName);
        }
        catch (std::exception const &error)
        {
            report.warnings.push_back(std::string("info.json gagal disimpan: ") + error.what());
        }

        // 3) Tukar folder: <nrp> lama -> .old-<nrp>, folder sementara -> <nrp>, lalu buang yang lama.
        std::filesystem::remove_all(old);
        if (std::filesystem::exists(report.folder))
        {
            std::filesystem::rename(report.folder, old);
        }
        std::filesystem::rename(temp, report.folder);
        std::error_code ignored;
        std::filesystem::remove_all(old, ignored);
        return report;
    }

    std::size_t EnrollmentStore::load(ArcFace::Gallery &into) const
    {
        std::size_t people = 0;
        for (auto const &name : personFolders())
        {
            auto rows = ReadEmbeddings(root_ / name / kEmbeddingsFile);
            for (auto &row : rows)
            {
                into.add(name, std::move(row.second)); // row.first = nama pose, tidak dipakai galeri
            }
            people += rows.empty() ? 0 : 1;
        }
        return people;
    }

    std::vector<std::pair<std::string, std::vector<float>>> EnrollmentStore::poses(std::string const &nrp) const
    {
        return ReadEmbeddings(root_ / nrp / kEmbeddingsFile);
    }
}
