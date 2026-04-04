#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
ESPEAK_ROOT="${ROOT_DIR}/third_party/espeak-ng"
ESPEAK_BUILD_DIR="${ROOT_DIR}/build/third_party/espeak-ng"
MAIN_BUILD_DIR="${ROOT_DIR}/build/linux"
ESPEAK_RUNTIME_DIR="${ROOT_DIR}/runtimes/espeak_ng/lib"
ESPEAK_DATA_DIR="${ROOT_DIR}/assets/linguistic/espeak-ng-data"

reset_stale_cmake_cache() {
  local source_dir="$1"
  local build_dir="$2"
  local cache_file="${build_dir}/CMakeCache.txt"

  if [[ ! -f "${cache_file}" ]]; then
    return
  fi

  local cached_source
  cached_source="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "${cache_file}" | head -n 1)"
  if [[ -n "${cached_source}" && "${cached_source}" != "${source_dir}" ]]; then
    echo "Detected stale CMake cache in ${build_dir}"
    echo "  cached source: ${cached_source}"
    echo "  current source: ${source_dir}"
    echo "Removing stale build directory and re-configuring..."
    rm -rf "${build_dir}"
  fi
}

need_espeak_build=0
if [[ "${FORCE_ESPEAK_BUILD:-0}" == "1" ]]; then
  need_espeak_build=1
elif ! compgen -G "${ESPEAK_RUNTIME_DIR}/libespeak-ng.so*" > /dev/null; then
  need_espeak_build=1
elif [[ ! -d "${ESPEAK_DATA_DIR}" ]]; then
  need_espeak_build=1
fi

if [[ -d "${ESPEAK_ROOT}" && ${need_espeak_build} -eq 1 ]]; then
  reset_stale_cmake_cache "${ESPEAK_ROOT}" "${ESPEAK_BUILD_DIR}"
  cmake -S "${ESPEAK_ROOT}" -B "${ESPEAK_BUILD_DIR}" \
    -DBUILD_SHARED_LIBS=ON \
    -DENABLE_TESTS=OFF \
    -DUSE_ASYNC=OFF \
    -DUSE_LIBPCAUDIO=OFF \
    -DUSE_LIBSONIC=OFF \
    -DUSE_SPEECHPLAYER=OFF \
    -DUSE_MBROLA=OFF
  cmake --build "${ESPEAK_BUILD_DIR}" -j"$(nproc)"

  mkdir -p "${ESPEAK_RUNTIME_DIR}"
  cp -P "${ESPEAK_BUILD_DIR}/src/libespeak-ng/libespeak-ng.so"* "${ESPEAK_RUNTIME_DIR}/"

  mkdir -p "${ROOT_DIR}/assets/linguistic"
  rm -rf "${ROOT_DIR}/assets/linguistic/espeak-ng-data"
  cp -r "${ESPEAK_BUILD_DIR}/espeak-ng-data" "${ROOT_DIR}/assets/linguistic/"
elif [[ ${need_espeak_build} -eq 1 ]]; then
  echo "Warning: ${ESPEAK_ROOT} not found, skipping eSpeak build."
else
  echo "Using existing eSpeak runtime assets under:"
  echo "  ${ESPEAK_RUNTIME_DIR}"
  echo "  ${ESPEAK_DATA_DIR}"
fi

reset_stale_cmake_cache "${ROOT_DIR}" "${MAIN_BUILD_DIR}"
cmake -S "${ROOT_DIR}" -B "${MAIN_BUILD_DIR}" -DCMAKE_BUILD_TYPE=Release
cmake --build "${MAIN_BUILD_DIR}" -j"$(nproc)"

echo "Build done: ${ROOT_DIR}/examples/cli/dist/offline_tts_cli"
