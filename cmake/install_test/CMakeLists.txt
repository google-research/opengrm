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

cmake_minimum_required(VERSION 3.22)
project(opengrm_install_test LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(opengrm REQUIRED)

add_executable(install_test main.cc)

# On Linux, targets containing self-registering objects (`hist-arc` and
# `thrax_walker`) must be force-linked so static initializers are retained.
set(_always_link_targets opengrm::hist-arc opengrm::thrax_walker)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  get_target_property(_target_type opengrm::hist-arc TYPE)
  if(_target_type STREQUAL "STATIC_LIBRARY")
    set(_always_link_targets
        "-Wl,--whole-archive"
        ${_always_link_targets}
        "-Wl,--no-whole-archive"
    )
  elseif(_target_type STREQUAL "SHARED_LIBRARY")
    set(_always_link_targets
        "-Wl,--no-as-needed"
        ${_always_link_targets}
        "-Wl,--as-needed"
    )
  endif()
endif()

target_link_libraries(
  install_test
  PRIVATE opengrm::compat
          opengrm::paths
          opengrm::pathsscript
          opengrm::string
          opengrm::stringscript
          opengrm::rewrite
          opengrm::operators
          opengrm::operatorsscript
          opengrm::baumwelch
          opengrm::baumwelchscript
          opengrm::ngram
          opengrm::sfst
          opengrm::sfst_arpa
          opengrm::thrax_ast
          opengrm::thrax_core
          opengrm::thrax_compiler_lib
          opengrm::thrax_rewrite-tester_lib
          ${_always_link_targets}
          openfst::fst
          openfst::fstscript
          absl::random_random
)
