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
# Builds, tests, installs, and verifies OpenGrm against pre-installed Abseil
# (`ABSL_PREFIX`) and OpenFst (`OPENFST_PREFIX`) prefixes, checking installed
# CLI binaries, shared libraries, optional Pynini Python bindings, and the
# `cmake/install_test` `find_package(opengrm)` test project.

set -euo pipefail

resolve_lib_dirs() {
  local result="" prefix dir
  for prefix in "$@"; do
    for dir in "${prefix}/lib" "${prefix}/lib64"; do
      if [[ -d "${dir}" ]]; then
        result="${result:+${result}:}${dir}"
      fi
    done
  done
  printf '%s\n' "${result}"
}

verify_linux_shared_deps() {
  local opengrm_prefix="$1"
  local ld_path="$2"

  shopt -s nullglob
  local bins=("${opengrm_prefix}"/bin/*)
  local libs=(
    "${opengrm_prefix}"/lib/lib*.so*
    "${opengrm_prefix}"/lib64/lib*.so*
    "${opengrm_prefix}"/lib/fst/*.so*
    "${opengrm_prefix}"/lib64/fst/*.so*
  )
  shopt -u nullglob

  if (( ${#bins[@]} == 0 )); then
    echo "No installed executables found under ${opengrm_prefix}/bin" >&2
    return 1
  fi
  if (( ${#libs[@]} == 0 )); then
    echo "No installed shared libraries found under ${opengrm_prefix}" >&2
    return 1
  fi

  local target ldd_out
  for target in "${bins[@]}" "${libs[@]}"; do
    if [[ -L "${target}" ]]; then
      continue
    fi
    ldd_out="$(LD_LIBRARY_PATH="${ld_path}" ldd "${target}")"
    if grep -q 'not found' <<< "${ldd_out}"; then
      echo "Unresolved shared library in ${target}:" >&2
      echo "${ldd_out}" >&2
      return 1
    fi
  done
}

set_lib_path() {
  local lib_path="${1:-}"
  unset LD_LIBRARY_PATH DYLD_LIBRARY_PATH
  if [[ -n "${lib_path}" ]]; then
    if [[ "$(uname -s)" == "Darwin" ]]; then
      export DYLD_LIBRARY_PATH="${lib_path}"
    else
      export LD_LIBRARY_PATH="${lib_path}"
    fi
  fi
}

verify_installed_pynini() {
  local openfst_prefix="$1"
  local opengrm_prefix="$2"
  local dep_lib_path="$3"

  local py_ver
  py_ver="$(python3 -c 'import sys; print(f"{sys.version_info[0]}.{sys.version_info[1]}")')"
  local site_packages="${opengrm_prefix}/lib/python${py_ver}/site-packages"
  local openfst_site_packages="${openfst_prefix}/lib/python${py_ver}/site-packages"

  # Installed `pynini` embeds `$ORIGIN` + link-path RPATHs for OpenGrm shared
  # libraries, while OpenFst's `libfst*.so` libraries have no RPATH and require
  # `dep_lib_path` (OpenFst + Abseil) when `DT_RUNPATH` is non-transitive. Keep
  # `${opengrm_prefix}/lib` out of the library search path so Pynini's `$ORIGIN`
  # RPATH is still exercised, and pass `-P` outside `${repo_root}` so source
  # `opengrm/` does not shadow `site-packages/opengrm`.
  (
    cd "${opengrm_prefix}"
    set_lib_path "${dep_lib_path}"
    PYTHONPATH="${site_packages}:${openfst_site_packages}" \
      python3 -P - << 'EOF'
import openfst.pywrapfst as fst
import pynini

rule = pynini.cdrewrite(
    pynini.cross("a", "b"), "", "", pynini.union("a", "b").star
)
result = (pynini.accep("aba") @ rule).string()
assert result == "bbb", f"Unexpected cdrewrite output: {result!r}"
assert isinstance(pynini.accep("x"), fst.Fst)
EOF
  )
}

CLEANUP_WORK_DIR=""

cleanup() {
  if [[ -n "${CLEANUP_WORK_DIR}" ]]; then
    rm -rf "${CLEANUP_WORK_DIR}"
  fi
}

main() {
  local script_dir
  script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
  local repo_root
  repo_root="$(cd "${script_dir}/.." && pwd)"

  local absl_prefix="${ABSL_PREFIX:?ABSL_PREFIX must be set}"
  local openfst_prefix="${OPENFST_PREFIX:?OPENFST_PREFIX must be set}"
  local build_shared="${BUILD_SHARED_LIBS:-OFF}"
  local enable_pynini="${OPENGRM_ENABLE_PYNINI:-${build_shared}}"
  local nproc
  nproc="${NPROC:-$(getconf _NPROCESSORS_ONLN)}"

  local work_dir="${WORK_DIR:-}"
  if [[ -z "${work_dir}" ]]; then
    work_dir="$(mktemp -d "${RUNNER_TEMP:-/tmp}/opengrm-install-test.XXXXXX")"
    CLEANUP_WORK_DIR="${work_dir}"
    trap cleanup EXIT
  fi

  local build_dir="${BUILD_DIR:-${work_dir}/build}"
  local opengrm_prefix="${OPENGRM_PREFIX:-${work_dir}/opengrm-install}"
  local install_test_build="${work_dir}/install-test-build"

  local launcher_args=()
  if [[ "${USE_CCACHE:-0}" == "1" ]]; then
    launcher_args=(
      -DCMAKE_C_COMPILER_LAUNCHER=ccache
      -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
    )
  fi

  local python_args=()
  if [[ "${enable_pynini}" == "ON" ]]; then
    python_args=(-DPython3_EXECUTABLE="$(command -v python3)")
  fi

  # `-DOPENGRM_BUILD_TESTS=ON` both runs CTest (covering static builds not
  # exercised by `cmake_x64_linux.yml`) and ensures test-only helper targets do
  # not leak into `OpenGrmTargets`.
  cmake -S "${repo_root}" -B "${build_dir}" \
    -DCMAKE_BUILD_TYPE=Dev \
    ${launcher_args[@]+"${launcher_args[@]}"} \
    -DCMAKE_PREFIX_PATH="${openfst_prefix};${absl_prefix}" \
    -DBUILD_SHARED_LIBS="${build_shared}" \
    -DOPENGRM_ENABLE_INSTALL=ON \
    -DOPENGRM_USE_SYSTEM_ABSEIL=ON \
    -DOPENGRM_USE_SYSTEM_OPENFST=ON \
    -DOPENGRM_ENABLE_BIN=ON \
    -DOPENGRM_BUILD_TESTS=ON \
    -DOPENGRM_ENABLE_BAUMWELCH=ON \
    -DOPENGRM_ENABLE_NGRAM=ON \
    -DOPENGRM_ENABLE_SFST=ON \
    -DOPENGRM_ENABLE_THRAX=ON \
    -DOPENGRM_ENABLE_PYNINI="${enable_pynini}" \
    ${python_args[@]+"${python_args[@]}"}

  local dep_lib_path=""
  if [[ "${build_shared}" == "ON" ]]; then
    dep_lib_path="$(resolve_lib_dirs "${openfst_prefix}" "${absl_prefix}")"
  fi
  set_lib_path "${dep_lib_path}"

  cmake --build "${build_dir}" -j "${nproc}"
  ctest --test-dir "${build_dir}" --output-on-failure -j "${nproc}"
  cmake --install "${build_dir}" --prefix "${opengrm_prefix}"

  local runtime_lib_path=""
  if [[ "${build_shared}" == "ON" ]]; then
    runtime_lib_path="$(
      resolve_lib_dirs "${opengrm_prefix}" "${openfst_prefix}" "${absl_prefix}"
    )"

    if [[ "$(uname -s)" == "Linux" ]]; then
      verify_linux_shared_deps "${opengrm_prefix}" "${runtime_lib_path}"
    fi
  fi

  # Smoke-test installed CLI executables across all components and verify
  # built-in `vector` and `HistogramArc` registrations are retained. In static
  # builds, explicitly clear library search paths to ensure binaries have no
  # hidden `.so`/`.dylib` dependencies.
  set_lib_path "${runtime_lib_path}"

  printf '0 1 1 2\n1\n' \
    | "${openfst_prefix}/bin/fstcompile" \
    | "${opengrm_prefix}/bin/fstoptimize" \
    | "${openfst_prefix}/bin/fstinfo" > /dev/null

  "${opengrm_prefix}/bin/baumwelchrandomize" \
    "${repo_root}/opengrm/baumwelch/testdata/mono/lm.fst" \
    "${work_dir}/baumwelchrandomize.fst"

  "${opengrm_prefix}/bin/ngraminfo" \
    "${repo_root}/opengrm/ngram/testdata/earnest1.mod" > /dev/null

  "${opengrm_prefix}/bin/ngramhisttest" \
    --ifile="${repo_root}/opengrm/ngram/testdata/single_fst_ref.txt" \
    --syms="${repo_root}/opengrm/ngram/testdata/ab.sym" \
    --ofile="${work_dir}/ngramhisttest.fst"

  "${opengrm_prefix}/bin/sfstinfo" \
    "${repo_root}/opengrm/sfst/testdata/earnest.mod" > /dev/null

  (
    cd "${repo_root}"
    "${opengrm_prefix}/bin/thraxcompiler" \
      --input_grammar=opengrm/thrax/test/testdata/compilation/basic.grm \
      --output_far="${work_dir}/basic.far"
  )

  if [[ "${enable_pynini}" == "ON" ]]; then
    verify_installed_pynini \
      "${openfst_prefix}" "${opengrm_prefix}" "${dep_lib_path}"
  fi

  cmake -S "${repo_root}/cmake/install_test" -B "${install_test_build}" \
    -DCMAKE_PREFIX_PATH="${opengrm_prefix};${openfst_prefix};${absl_prefix}"
  cmake --build "${install_test_build}" -j "${nproc}"
  "${install_test_build}/install_test" "${work_dir}/install_test.far"
}

main "$@"
