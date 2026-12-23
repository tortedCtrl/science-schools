cmake_minimum_required(VERSION 3.30)

if(DEFINED ENV{VCPKG_ROOT})
    set(
        CMAKE_TOOLCHAIN_FILE
        "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
        CACHE STRING ""
    )
endif()

project(
    BackendProject
    VERSION 0.1.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(
    SOCI 4.1
    COMPONENTS Core PostgreSQL
    CONFIG REQUIRED
)

find_package(CURL REQUIRED)
find_package(fmt CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(httplib CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_path(SENTENCEPIECE_INCLUDE_DIR sentencepiece_processor.h REQUIRED)
find_library(SENTENCEPIECE_LIBRARY sentencepiece REQUIRED)
find_package(OpenMP REQUIRED)
find_package(ZLIB REQUIRED)

include(FetchContent)
set(ONNXRUNTIME_ROOT "" CACHE PATH "Path to the ONNX Runtime C++ SDK")
if(NOT ONNXRUNTIME_ROOT)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        set(ort_arch aarch64)
        set(ort_hash 81a46251dd90da4122f4b9ceb4433f836fbc79ee1eddffca7c09033af81a1939)
    else()
        set(ort_arch x64)
        set(ort_hash bb169b7e374731730d2ae406fb39de7be4b315f413a9132efe896261c31bb503)
    endif()
    FetchContent_Declare(
        onnxruntime_sdk
        URL https://github.com/microsoft/onnxruntime/releases/download/v1.32.0/onnxruntime-linux-${ort_arch}-1.32.0.tgz
        URL_HASH SHA256=${ort_hash}
    )
    FetchContent_MakeAvailable(onnxruntime_sdk)
    set(ONNXRUNTIME_ROOT "${onnxruntime_sdk_SOURCE_DIR}")
endif()
add_library(onnxruntime SHARED IMPORTED)
set_target_properties(onnxruntime PROPERTIES
    IMPORTED_LOCATION "${ONNXRUNTIME_ROOT}/lib/libonnxruntime.so.1.32.0"
    INTERFACE_INCLUDE_DIRECTORIES "${ONNXRUNTIME_ROOT}/include"
)
add_library(sentencepiece UNKNOWN IMPORTED)
set_target_properties(sentencepiece PROPERTIES
    IMPORTED_LOCATION "${SENTENCEPIECE_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${SENTENCEPIECE_INCLUDE_DIR}"
)
FetchContent_Declare(
    AnyAny
    GIT_REPOSITORY https://github.com/kelbon/AnyAny.git
    GIT_TAG main
)
FetchContent_MakeAvailable(AnyAny)

# GVE-Leiden is header-only and has no CMakeLists.txt of its own. FetchContent
# downloads the exact revision and the interface target exposes its headers.
FetchContent_Declare(
    gve_leiden
    GIT_REPOSITORY https://github.com/puzzlef/leiden-communities-openmp.git
    GIT_TAG f741a40717a1b207d53289c5cdda36ce858477a7
)
FetchContent_MakeAvailable(gve_leiden)

FetchContent_Declare(
    graphchi_cpp
    GIT_REPOSITORY https://github.com/GraphChi/graphchi-cpp.git
    GIT_TAG 6461c89f217f63482e2468d776bb942067f8288c
)
FetchContent_MakeAvailable(graphchi_cpp)
add_executable(graphchi_worker src/graph_engine/graphchi_bridge.cpp)
target_include_directories(graphchi_worker PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(graphchi_worker SYSTEM PRIVATE "${graphchi_cpp_SOURCE_DIR}/src")
target_link_libraries(graphchi_worker PRIVATE OpenMP::OpenMP_CXX ZLIB::ZLIB)
set_target_properties(graphchi_worker PROPERTIES CXX_STANDARD 14 CXX_STANDARD_REQUIRED ON)

set(SNAP_SOURCE_DIR "" CACHE PATH "Directory containing snap-core and snap-adv")
if(NOT SNAP_SOURCE_DIR)
    FetchContent_Declare(
        snap_cpp
        GIT_REPOSITORY https://github.com/snap-stanford/snap.git
        GIT_TAG master
    )
    FetchContent_MakeAvailable(snap_cpp)
    set(SNAP_SOURCE_DIR "${snap_cpp_SOURCE_DIR}")
endif()
if(NOT EXISTS "${SNAP_SOURCE_DIR}/snap-adv/agmfast.h")
    message(FATAL_ERROR "SNAP_SOURCE_DIR must point to a SNAP source checkout")
endif()
# Fix upstream SNAP write() bug
set(_snap_fl "${SNAP_SOURCE_DIR}/glib-core/fl.cpp")

file(READ "${_snap_fl}" _snap_fl_content)

string(REPLACE
    [=[write(output, '\0', 1);]=]
    [=[write(output, "\0", 1);]=]
    _snap_fl_fixed "${_snap_fl_content}"
)

if(NOT _snap_fl_fixed STREQUAL _snap_fl_content)
    file(WRITE "${_snap_fl}" "${_snap_fl_fixed}")
endif()

unset(_snap_fl)
unset(_snap_fl_content)
unset(_snap_fl_fixed)

add_library(snap_bigclam STATIC
    "${SNAP_SOURCE_DIR}/snap-core/Snap.cpp"
    "${SNAP_SOURCE_DIR}/snap-adv/agm.cpp"
    "${SNAP_SOURCE_DIR}/snap-adv/agmfit.cpp"
    "${SNAP_SOURCE_DIR}/snap-adv/agmfast.cpp"
)
target_include_directories(snap_bigclam SYSTEM PUBLIC
    "${SNAP_SOURCE_DIR}/glib-core"
    "${SNAP_SOURCE_DIR}/snap-core"
    "${SNAP_SOURCE_DIR}/snap-adv"
)

set_target_properties(snap_bigclam PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_compile_definitions(snap_bigclam PUBLIC USE_OPENMP)
target_link_libraries(snap_bigclam PUBLIC OpenMP::OpenMP_CXX ZLIB::ZLIB)

# Adapter between C++26 backend and C++17 SNAP
add_library(snap_bigclam_bridge STATIC
    src/graph_engine/snap_bigclam_bridge.cpp
)

target_include_directories(snap_bigclam_bridge PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(snap_bigclam_bridge PRIVATE snap_bigclam)

set_target_properties(snap_bigclam_bridge PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

add_library(gve_leiden INTERFACE)
target_include_directories(
    gve_leiden
    SYSTEM INTERFACE
    "${gve_leiden_SOURCE_DIR}/inc"
)
target_compile_definitions(gve_leiden INTERFACE OPENMP)
target_link_libraries(gve_leiden INTERFACE OpenMP::OpenMP_CXX)

if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(
        -Wall
        -Wextra
        -Wpedantic
        -Wshadow
    )
endif()

add_subdirectory(src)

add_library(backend_embeddings STATIC
    src/semantic/e5_embedder.cpp
    src/api/semantic_routes.cpp
)
target_include_directories(backend_embeddings PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(backend_embeddings PUBLIC
    backend_core fmt::fmt onnxruntime sentencepiece httplib::httplib
    spdlog::spdlog nlohmann_json::nlohmann_json
)

add_executable(backend_server main.cpp)
target_link_libraries(backend_server PRIVATE backend_embeddings backend_core)

option(STATIC_RUNTIME "Link libstdc++ and libgcc statically" OFF)
if(STATIC_RUNTIME AND NOT MSVC)
    target_link_options(graphchi_worker PRIVATE -static-libstdc++ -static-libgcc)
    target_link_options(backend_server PRIVATE -static-libstdc++ -static-libgcc)
endif()

include(CTest)
if(BUILD_TESTING)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.8.1
    )
    FetchContent_MakeAvailable(Catch2)
    add_subdirectory(tests)
endif()
