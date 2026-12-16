cmake_minimum_required(VERSION 3.21)

project(FaceRuntime LANGUAGES CXX)

find_program(FXC_EXECUTABLE fxc REQUIRED)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/generated)

# Sumber TUNGGAL ukuran thread group: diteruskan ke fxc (/D GROUP) dan ke C++ (FACE_GROUP_SIZE).
set(GROUP_SIZE 16)

# Folder shader sekarang di src/vision/preprocess (dulu src/preprocess).
set(SHADER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/vision/preprocess)

# ---------------------------------------------------------------------------
# 1) HLSL -> header C++ (array byte) dengan fxc.exe milik Windows SDK
#    add_hlsl_header(warp_tensorize) -> generated/warp_tensorize.h berisi `const BYTE g_warp_tensorize[]`
# ---------------------------------------------------------------------------
function(add_hlsl_header name)
    set(out ${CMAKE_CURRENT_BINARY_DIR}/generated/${name}.h)
    add_custom_command(
        OUTPUT ${out}
        COMMAND ${FXC_EXECUTABLE} /nologo /T cs_5_0 /E main /O3 /D GROUP=${GROUP_SIZE}
                /I ${SHADER_DIR}
                /Fh ${out} /Vn g_${name}
                ${SHADER_DIR}/${name}.hlsl
        DEPENDS ${SHADER_DIR}/${name}.hlsl
                ${SHADER_DIR}/nv12_helpers.hlsl
        VERBATIM
    )
    set(SHADER_HEADERS ${SHADER_HEADERS} ${out} PARENT_SCOPE)
endfunction()

add_hlsl_header(warp_tensorize)

# ---------------------------------------------------------------------------
# 2) face_core: semua kode kecuali main (urutan mengikuti lapisan: common -> capture -> gpu -> vision -> storage -> sync -> ui)
# ---------------------------------------------------------------------------
add_library(face_core STATIC
    # common: alat bantu umum
    src/common/image_io.cpp
    src/common/nv12.cpp
    src/common/sha256.cpp

    # capture: mendapatkan frame (kamera live, rekam, replay)
    src/capture/camera.cpp
    src/capture/frame_source.cpp
    src/capture/camera_source.cpp
    src/capture/raw_video.cpp

    # gpu: D3D12 dasar
    src/gpu/gpu_context.cpp
    src/gpu/nv12_bridge.cpp
    src/gpu/command_recorder.cpp
    src/gpu/compute_kernel.cpp
    src/gpu/tensor_buffer.cpp

    # vision: prapemrosesan, model, tracking, pipeline
    src/vision/preprocess/similarity_transform.cpp
    src/vision/preprocess/warp.cpp
    src/vision/preprocess/frame_snapshot.cpp
    src/vision/models/onnx_model.cpp
    src/vision/models/scrfd.cpp
    src/vision/models/liveness.cpp
    src/vision/models/arcface.cpp
    src/vision/tracking/byte_tracker.cpp
    src/vision/pipeline.cpp

    # storage: data lokal (folder daftar wajah; SQLite outbox + galeri)
    src/storage/enrollment_store.cpp
    src/storage/local_store.cpp

    # sync: agen sinkronisasi dan klien server (bagian 2)
    src/sync/device_config.cpp
    src/sync/wire_format.cpp
    src/sync/server_api.cpp
    src/sync/device_channel.cpp
    src/sync/sync_agent.cpp

    # ui: tampilan jendela (Win32 + Direct2D) atau headless; hanya bergantung pada common
    src/ui/view.cpp
    src/ui/preview_window.cpp
)

target_compile_features(face_core PUBLIC cxx_std_20)

target_link_libraries(face_core PUBLIC
    d3d11.lib
    d3d12.lib
    dxgi.lib
    strmiids
    ole32
    oleaut32
    windowscodecs   # WIC: simpan PNG/JPEG
    winsqlite3      # SQLite bawaan Windows (outbox dan galeri)
    bcrypt          # SHA-256 model ArcFace
    d2d1            # Direct2D: menggambar jendela tampilan
    dwrite          # DirectWrite: teks di jendela tampilan
)

add_custom_target(preprocess_shaders DEPENDS ${SHADER_HEADERS})
add_dependencies(face_core preprocess_shaders)
target_sources(face_core PRIVATE ${SHADER_HEADERS})

target_include_directories(face_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)

target_compile_definitions(face_core PUBLIC
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    FACE_GROUP_SIZE=${GROUP_SIZE}
    # Folder data (daftar wajah, rekaman, hasil) = <folder proyek>/data, DI LUAR build/.
    # Bisa diganti saat menjalankan dengan variabel lingkungan FACE_DATA_DIR.
    FACE_DEFAULT_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
)

# MSVC: baca file sumber sebagai UTF-8 (komentar berbahasa Indonesia aman).
if(MSVC)
    target_compile_options(face_core PUBLIC /utf-8)
endif()

# ---------------------------------------------------------------------------
# 3) Program
# ---------------------------------------------------------------------------
add_executable(FaceRuntime
    src/app/main.cpp
    src/app/console.cpp
    src/app/enroll_mode.cpp
    src/app/record_mode.cpp
    src/app/run_mode.cpp
    src/app/upload_mode.cpp
    src/app/preview.cpp
    src/app/results_csv.cpp
)
target_link_libraries(FaceRuntime PRIVATE face_core)

# Salin folder models/ ke samping FaceRuntime.exe setiap build.
add_custom_command(TARGET FaceRuntime POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/models"
            "$<TARGET_FILE_DIR:FaceRuntime>/models"
    COMMENT "Mengopi folder models ke direktori output..."
)
