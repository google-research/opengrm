#!/bin/bash

# Copyright 2026 The OpenGrm Authors.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# Clones, builds, and installs the OpenFst commit pinned in the top-level
# CMakeLists.txt against a pre-installed Abseil prefix (`ABSL_PREFIX`).
#
# Scraping `GIT_REPOSITORY` and `GIT_TAG` directly from `CMakeLists.txt` keeps
# CI aligned with the pinned `FetchContent_Declare(openfst ...)` revision
# without duplication.

set -euo pipefail

read_pinned_openfst() {
  local cmake_file="$1"
  python3 - "${cmake_file}" << 'EOF'
import pathlib
import re
import sys

text = pathlib.Path(sys.argv[1]).read_text()
m = re.search(
    r"FetchContent_Declare\(\s*openfst\b[^)]*"
    r"\bGIT_REPOSITORY\s+(\S+)[^)]*"
    r"\bGIT_TAG\s+(\S+)",
    text,
)
if not m:
  raise SystemExit("Failed to locate openfst GIT_REPOSITORY and GIT_TAG in CMakeLists.txt")
print(m.group(1), m.group(2))
EOF
}

OPENFST_WORK_DIR=""

cleanup() {
  if [[ -n "${OPENFST_WORK_DIR}" ]]; then
    rm -rf "${OPENFST_WORK_DIR}"
  fi
}

main() {
  local script_dir
  script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
  local repo_root
  repo_root="$(cd "${script_dir}/.." && pwd)"

  local openfst_spec openfst_repo openfst_tag
  openfst_spec="$(read_pinned_openfst "${repo_root}/CMakeLists.txt")"
  read -r openfst_repo openfst_tag <<< "${openfst_spec}"

  if [[ "${1:-}" == "--print-tag" ]]; then
    echo "${openfst_tag}"
    return 0
  fi

  local absl_prefix="${ABSL_PREFIX:?ABSL_PREFIX must be set}"
  local openfst_prefix="${OPENFST_PREFIX:?OPENFST_PREFIX must be set}"
  local build_shared="${BUILD_SHARED_LIBS:-OFF}"
  local enable_python="${OPENFST_ENABLE_PYTHON:-${build_shared}}"
  local nproc
  nproc="${NPROC:-$(getconf _NPROCESSORS_ONLN)}"
  OPENFST_WORK_DIR="$(mktemp -d "${RUNNER_TEMP:-/tmp}/opengrm-openfst.XXXXXX")"
  trap cleanup EXIT

  local openfst_src="${OPENFST_WORK_DIR}/openfst-src"
  local openfst_build="${OPENFST_WORK_DIR}/openfst-build"

  git init "${openfst_src}"
  git -C "${openfst_src}" remote add origin "${openfst_repo}"
  git -C "${openfst_src}" fetch --depth 1 origin "${openfst_tag}"
  git -C "${openfst_src}" -c advice.detachedHead=false checkout FETCH_HEAD

  local python_args=()
  if [[ "${enable_python}" == "ON" ]]; then
    python_args=(-DPython3_EXECUTABLE="$(command -v python3)")
  fi

  cmake -S "${openfst_src}" -B "${openfst_build}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="${absl_prefix}" \
    -DBUILD_SHARED_LIBS="${build_shared}" \
    -DOPENFST_ENABLE_INSTALL=ON \
    -DOPENFST_USE_SYSTEM_ABSEIL=ON \
    -DOPENFST_BUILD_TESTS=OFF \
    -DOPENFST_ENABLE_BIN=ON \
    -DOPENFST_ENABLE_GRM=ON \
    -DOPENFST_ENABLE_SPECIAL=ON \
    -DOPENFST_ENABLE_COMPACT_FSTS=ON \
    -DOPENFST_ENABLE_PYTHON="${enable_python}" \
    ${python_args[@]+"${python_args[@]}"}
  cmake --build "${openfst_build}" -j "${nproc}"
  cmake --install "${openfst_build}" --prefix "${openfst_prefix}"
}

main "$@"
