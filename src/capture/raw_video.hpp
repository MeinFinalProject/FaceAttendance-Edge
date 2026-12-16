#pragma once
// Rekaman video mentah NV12 (tanpa kompresi = tanpa artefak, piksel persis seperti yang diterima kamera).
//
// Format file .nv12:
//   header : 8 byte "NV12RAW1", lalu uint32 lebar, uint32 tinggi (little-endian)
//   isi    : frame demi frame, masing-masing lebar*tinggi*3/2 byte
//            (plane Y lebar*tinggi byte, lalu plane UV lebar*tinggi/2 byte, tanpa padding).
//   Tidak ada timestamp: urutan frame = nomor frame (frame ke-0, ke-1, ...).
//   Ukuran: 1280x720 = 1.382.400 byte/frame = ~41,5 MB/detik pada 30 fps (~2,5 GB/menit).
//
// Lihat/konversi ke MP4 untuk anotasi ground truth (perlu ffmpeg, header 16 byte dilewati):
//   ffmpeg -f rawvideo -pix_fmt nv12 -s 1280x720 -r 30 -skip_initial_bytes 16 -i rekaman.nv12 rekaman.mp4
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>
#include <d3d12.h>
#include <winrt/base.h>
#include <winrt/Windows.Media.Capture.Frames.h>
#include "capture/frame_source.hpp"
#include "gpu/command_recorder.hpp"
#include "gpu/nv12_bridge.hpp"

namespace FaceRuntime::Capture
{
    inline constexpr char kRawVideoMagic[8] = {'N', 'V', '1', '2', 'R', 'A', 'W', '1'};
    inline constexpr std::size_t kRawVideoHeaderBytes = 16;

    // MODE REKAM: menulis frame kamera ke file .nv12.
    // Frame harus datang dari kamera dengan CameraConfig::cpuFrames = true (SoftwareBitmap di memori CPU),
    // jadi tidak ada GPU sama sekali di jalur rekam: sederhana dan sudah pasti berjalan.
    class RawVideoWriter
    {
    public:
        RawVideoWriter(std::filesystem::path const &path,
                       std::uint32_t width,
                       std::uint32_t height);

        // Salin satu frame ke file. Frame TIDAK ditutup di sini; pemanggil tetap wajib frame.Close().
        void write(winrt::Windows::Media::Capture::Frames::MediaFrameReference const &frame);

        // Pastikan semua isi buffer sudah sampai ke disk, lalu tutup file.
        void close();

        [[nodiscard]] std::uint64_t framesWritten() const
        {
            return frames;
        }
        [[nodiscard]] std::uint64_t bytesWritten() const
        {
            return bytes;
        }
        // Frame terakhir yang ditulis (NV12 rapat, sama dengan isi file). Untuk tampilan jendela mode rekam.
        [[nodiscard]] std::vector<std::uint8_t> const &lastFrame() const
        {
            return pixels;
        }

    private:
        std::uint32_t width;
        std::uint32_t height;
        std::vector<char> streamBuffer; // buffer besar untuk ofstream: menulis 4 MB sekali jalan, bukan per baris
        std::ofstream file;
        std::vector<std::uint8_t> pixels; // satu frame tanpa padding
        std::uint64_t frames = 0;
        std::uint64_t bytes = 0;
    };

    // MODE REPLAY: membaca file .nv12 dan menyajikannya sebagai FrameSource,
    // sehingga pipeline tidak tahu bedanya dengan kamera.
    class RawVideoSource : public FrameSource
    {
    public:
        RawVideoSource(Gpu::GpuContext &gpu, std::filesystem::path const &path);

        bool next(Frame &out) override;
        [[nodiscard]] Preprocess::FrameSize size() const override
        {
            return frameSize;
        }
        [[nodiscard]] std::uint64_t frameCount() const
        {
            return totalFrames;
        }

    private:
        Gpu::GpuContext &gpu;
        Gpu::Nv12Bridge bridge; // hanya dipakai untuk membuat SRV plane Y dan UV
        Gpu::CommandRecorder recorder;
        std::ifstream file;
        Preprocess::FrameSize frameSize{};
        std::uint64_t totalFrames = 0;
        std::vector<std::uint8_t> pixels;

        winrt::com_ptr<ID3D12Resource> texture; // satu texture NV12 di GPU, ditimpa tiap frame
        winrt::com_ptr<ID3D12Resource> upload;  // buffer perantara CPU -> GPU
        winrt::com_ptr<ID3D12DescriptorHeap> srvHeap;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layouts[2]{};
        UINT numRows[2]{};
        UINT64 rowBytes[2]{};
    };
}
