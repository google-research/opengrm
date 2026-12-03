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

find_package(
  Python3 3.11
  COMPONENTS Interpreter Development.Module
  REQUIRED
)
find_program(CYTHON_EXECUTABLE NAMES cython3 cython REQUIRED)

if(Python3_FOUND AND CYTHON_EXECUTABLE)
  message(STATUS "Found Python3: ${Python3_EXECUTABLE}")
  message(STATUS "Found Cython: ${CYTHON_EXECUTABLE}")

  set(PYNINI_CC ${CMAKE_CURRENT_BINARY_DIR}/pynini.cc)

  # Sets up Cython include paths.
  set(CYTHON_INCLUDES -I ${CMAKE_SOURCE_DIR})
  if(openfst_SOURCE_DIR)
    list(
      APPEND
      CYTHON_INCLUDES
      -I
      ${openfst_SOURCE_DIR}
    )
  else()
    if(NOT OpenFst_PYTHON_DIR
       OR NOT EXISTS
          "${OpenFst_PYTHON_DIR}/openfst/extensions/python/pywrapfst.pxd"
    )
      message(
        FATAL_ERROR
          "OPENGRM_ENABLE_PYNINI with OPENGRM_USE_SYSTEM_OPENFST=ON requires "
          "an installed OpenFst Python extension with Cython headers "
          "(openfst/extensions/python/pywrapfst.pxd), which was not found. "
          "Install OpenFst with -DOPENFST_ENABLE_PYTHON=ON for Python "
          "${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}, pass "
          "-DOpenFst_PYTHON_DIR=<site-packages directory>, or use bundled "
          "OpenFst (-DOPENGRM_USE_SYSTEM_OPENFST=OFF)."
      )
    endif()
    list(
      APPEND
      CYTHON_INCLUDES
      -I
      ${OpenFst_PYTHON_DIR}
    )
  endif()

  # Generates C++ source from Cython file for Pynini.
  add_custom_command(
    OUTPUT ${PYNINI_CC}
    COMMAND ${CYTHON_EXECUTABLE} -3 --cplus ${CYTHON_INCLUDES} -o ${PYNINI_CC}
            ${CMAKE_CURRENT_SOURCE_DIR}/pynini.pyx
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/pynini.pyx
            ${CMAKE_CURRENT_SOURCE_DIR}/cpynini.pxd
    COMMENT "Generating C++ source from Cython file for Pynini"
  )

  # Defines the `pynini` Python extension module. When built as a PEP 517 wheel
  # via `scikit-build-core`, prefer its `SKBUILD_SOABI` over CMake's detected
  # `Python3_SOABI` for PyPy and cross-compilation compatibility.
  if(SKBUILD_SOABI)
    set(Python3_SOABI "${SKBUILD_SOABI}")
  endif()
  Python3_add_library(pynini MODULE WITH_SOABI ${PYNINI_CC})

  target_include_directories(pynini PRIVATE ${CMAKE_SOURCE_DIR})

  target_link_libraries(
    pynini
    PRIVATE grm_operatorsscript
            grm_pathsscript
            grm_stringscript
            openfst::mpdtscript
            openfst::pdtscript
            openfst::fst
            openfst::fstscript
  )

  if(UNIX AND NOT APPLE)
    target_link_options(pynini PRIVATE "-Wl,--no-as-needed")
  endif()

  # Prepares package structure for testing and installation.
  file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/opengrm)
  file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini)

  # Copies `__init__.py` from parent directory (tracks source changes at
  # configure time so `install(FILES ...)` always sees an up-to-date file).
  configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../__init__.py
                 ${CMAKE_CURRENT_BINARY_DIR}/opengrm/__init__.py COPYONLY
  )

  # Creates `pynini/__init__.py`.
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/__init__.py
       "from .pynini import *\nfrom .pynini import __version__\n"
  )

  # Copies `runfiles.py`.
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/open_source/runfiles.py)
    set(RUNFILES_PY_SRC ${CMAKE_CURRENT_SOURCE_DIR}/open_source/runfiles.py)
  else()
    set(RUNFILES_PY_SRC ${CMAKE_CURRENT_SOURCE_DIR}/runfiles.py)
  endif()
  configure_file(${RUNFILES_PY_SRC}
                 ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/runfiles.py
                 COPYONLY
  )

  add_custom_command(
    TARGET pynini
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:pynini>
            ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/
    COMMENT "Copying pynini to opengrm/pynini/ package directory"
  )

  # Syncs `lib`, `export`, and `examples` at build time so edits, renames, and
  # deletions of Python sources are reflected on incremental builds without
  # re-configuring CMake.
  add_custom_target(
    pynini_python_sources ALL
    COMMAND
      ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/lib
      ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/export
      ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/examples
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/lib
            ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/lib
    COMMAND
      ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/export
      ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/export
    COMMAND
      ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/examples
      ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/examples
    COMMENT "Syncing Pynini Python packages to build directory"
  )
  add_dependencies(pynini pynini_python_sources)

  # Sets up `openfst` runtime path for testing and installation. Cython
  # generates the extensions under `openfst/extensions/python`, which is the
  # only way we could get the Bazel build to work.
  if(openfst_SOURCE_DIR)
    set(OPENFST_TEST_ENV ${CMAKE_CURRENT_BINARY_DIR}/openfst_test_env)
    file(MAKE_DIRECTORY ${OPENFST_TEST_ENV}/openfst/extensions/python)
    configure_file(${openfst_SOURCE_DIR}/openfst/__init__.py
                   ${OPENFST_TEST_ENV}/openfst/__init__.py COPYONLY
    )
    configure_file(${openfst_SOURCE_DIR}/openfst/extensions/__init__.py
                   ${OPENFST_TEST_ENV}/openfst/extensions/__init__.py COPYONLY
    )
    configure_file(${openfst_SOURCE_DIR}/openfst/extensions/python/__init__.py
                   ${OPENFST_TEST_ENV}/openfst/extensions/python/__init__.py
                   COPYONLY
    )
    configure_file(${openfst_SOURCE_DIR}/openfst/pywrapfst.py
                   ${OPENFST_TEST_ENV}/openfst/pywrapfst.py COPYONLY
    )
  else()
    set(OPENFST_TEST_ENV "${OpenFst_PYTHON_DIR}")
  endif()

  if(TARGET pywrapfst)
    add_dependencies(pynini pywrapfst)
    add_custom_command(
      TARGET pynini
      POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:pywrapfst>
              ${OPENFST_TEST_ENV}/openfst/extensions/python/
      COMMENT "Copying pywrapfst to test environment structure"
    )
  endif()

  # ---------------------------------------------------------------------------
  # Installation rules for Python wheel builds (`SKBUILD`) and standalone CMake
  # installation (`OPENGRM_ENABLE_INSTALL`).
  # ---------------------------------------------------------------------------

  # Recursively collects the build-tree output directories
  # (`$<TARGET_FILE_DIR>`) of all project-built shared libraries (`grm_*`,
  # `openfst`, `abseil-cpp`).
  #
  # By default, `cmake --install` strips the build-tree RPATH from installed
  # targets. During a PEP 517 wheel build (`SKBUILD`), preserving these
  # build-tree directories in `INSTALL_RPATH` allows wheel-repair tools
  # (`auditwheel repair` on Linux and `delocate-wheel` on macOS) as well as
  # local from-source installs (`pip install .`) to locate the compiled C++
  # shared libraries in the build directory.
  function(_pynini_collect_shared_lib_dirs dir out_dirs)
    get_property(
      _targets
      DIRECTORY "${dir}"
      PROPERTY BUILDSYSTEM_TARGETS
    )
    set(_collected_dirs "${${out_dirs}}")
    foreach(_tgt IN LISTS _targets)
      if(TARGET "${_tgt}")
        get_target_property(_imported "${_tgt}" IMPORTED)
        get_target_property(_alias "${_tgt}" ALIASED_TARGET)
        get_target_property(_type "${_tgt}" TYPE)
        if(NOT _imported
           AND NOT _alias
           AND _type STREQUAL "SHARED_LIBRARY"
        )
          list(APPEND _collected_dirs "$<TARGET_FILE_DIR:${_tgt}>")
        endif()
      endif()
    endforeach()
    get_property(
      _subdirs
      DIRECTORY "${dir}"
      PROPERTY SUBDIRECTORIES
    )
    foreach(_subdir IN LISTS _subdirs)
      _pynini_collect_shared_lib_dirs("${_subdir}" _collected_dirs)
    endforeach()
    list(REMOVE_DUPLICATES _collected_dirs)
    set(${out_dirs} "${_collected_dirs}" PARENT_SCOPE)
  endfunction()

  # Installation supports two modes:
  #
  # Mode 1: PEP 517 Python wheel builds (`SKBUILD` is defined automatically by
  # the `scikit-build-core` build backend declared in `pyproject.toml`). Here
  # `CMAKE_INSTALL_PREFIX` points directly to the root of the wheel staging
  # directory, so Python packages are installed to `.`, and `INSTALL_RPATH`
  # retains the build-tree shared library directories so `auditwheel` /
  # `delocate` can resolve and bundle `libgrm_*`, `libfst*`, and `libabsl_*`
  # into the repaired wheel.
  #
  # Mode 2: Standalone CMake installation (`OPENGRM_ENABLE_INSTALL=ON` without
  # `SKBUILD`, e.g., `cmake -DOPENGRM_ENABLE_INSTALL=ON && cmake --install`).
  # Here `CMAKE_INSTALL_PREFIX` is a standard prefix (such as `/usr/local`, or
  # overridden via `cmake --install --prefix`), so Python packages are installed
  # under `lib/python<MAJOR>.<MINOR>/site-packages` (matching OpenFst's
  # `pywrapfst` CMake install layout) and `INSTALL_RPATH` points to the
  # installed `${CMAKE_INSTALL_LIBDIR}` relative to the module directory (the
  # five `..` undo `${PYNINI_PYTHON_INSTALL_DIR}/opengrm/pynini`).
  if(SKBUILD OR OPENGRM_ENABLE_INSTALL)
    if(SKBUILD)
      set(PYNINI_PYTHON_INSTALL_DIR ".")
      _pynini_collect_shared_lib_dirs("${CMAKE_SOURCE_DIR}"
                                      PYNINI_INSTALL_RPATH
      )
    else()
      set(PYNINI_PYTHON_INSTALL_DIR
          "lib/python${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}/site-packages"
      )
      if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
        set(PYNINI_INSTALL_RPATH "${CMAKE_INSTALL_LIBDIR}")
      elseif(APPLE)
        set(PYNINI_INSTALL_RPATH
            "@loader_path/../../../../../${CMAKE_INSTALL_LIBDIR}"
        )
      else()
        set(PYNINI_INSTALL_RPATH
            "$ORIGIN/../../../../../${CMAKE_INSTALL_LIBDIR}"
        )
      endif()
    endif()

    set_target_properties(
      pynini
      PROPERTIES INSTALL_RPATH
                 "${PYNINI_INSTALL_RPATH}"
                 INSTALL_RPATH_USE_LINK_PATH
                 TRUE
    )
    if(TARGET pywrapfst)
      set_target_properties(
        pywrapfst
        PROPERTIES INSTALL_RPATH
                   "${PYNINI_INSTALL_RPATH}"
                   INSTALL_RPATH_USE_LINK_PATH
                   TRUE
      )
    endif()

    # Creates a temporary staging directory for generated `__init__.py` wrappers
    # and PEP 561 `py.typed` marker files.
    set(WHEEL_STAGE_DIR ${CMAKE_CURRENT_BINARY_DIR}/wheel_stage)
    file(MAKE_DIRECTORY ${WHEEL_STAGE_DIR})
    file(WRITE ${WHEEL_STAGE_DIR}/empty_init.py "")
    file(WRITE ${WHEEL_STAGE_DIR}/py.typed "")

    # Section 1: Installs the canonical `opengrm.pynini` package hierarchy
    # (`from opengrm.pynini import pynini`, `from opengrm.pynini.lib import
    # ...`).
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/opengrm/__init__.py
            DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/opengrm
    )
    install(TARGETS pynini
            DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/opengrm/pynini
    )
    install(
      FILES ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/__init__.py
            ${CMAKE_CURRENT_BINARY_DIR}/opengrm/pynini/runfiles.py
            ${CMAKE_CURRENT_SOURCE_DIR}/pynini.pyi
            ${WHEEL_STAGE_DIR}/py.typed
      DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/opengrm/pynini
    )

    # Installs `lib`, `export`, and `examples` subpackages (excluding unit
    # tests) under `opengrm/pynini/<subpkg>`, and generates thin forwarding
    # modules under top-level `pynini/<subpkg>` for backwards compatibility with
    # legacy PyPI imports (`from pynini.lib import ...`).
    foreach(SUBPKG lib export examples)
      install(
        FILES ${WHEEL_STAGE_DIR}/empty_init.py
        DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/opengrm/pynini/${SUBPKG}
        RENAME __init__.py
      )
      install(FILES ${WHEEL_STAGE_DIR}/py.typed
              DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/opengrm/pynini/${SUBPKG}
      )
      file(
        GLOB SUBPKG_MODULES
        LIST_DIRECTORIES false
        "${CMAKE_CURRENT_SOURCE_DIR}/${SUBPKG}/*.py"
      )
      list(
        FILTER
        SUBPKG_MODULES
        EXCLUDE
        REGEX
        "_test\\.py$"
      )
      install(FILES ${SUBPKG_MODULES}
              DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/opengrm/pynini/${SUBPKG}
      )

      file(MAKE_DIRECTORY ${WHEEL_STAGE_DIR}/pynini/${SUBPKG})
      file(WRITE ${WHEEL_STAGE_DIR}/pynini/${SUBPKG}/__init__.py "")
      foreach(MOD_PATH ${SUBPKG_MODULES})
        get_filename_component(MOD_NAME ${MOD_PATH} NAME_WE)
        file(WRITE ${WHEEL_STAGE_DIR}/pynini/${SUBPKG}/${MOD_NAME}.py
             "from opengrm.pynini.${SUBPKG}.${MOD_NAME} import *\n"
        )
      endforeach()
      install(DIRECTORY ${WHEEL_STAGE_DIR}/pynini/${SUBPKG}/
              DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/pynini/${SUBPKG}
      )
      install(FILES ${WHEEL_STAGE_DIR}/py.typed
              DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/pynini/${SUBPKG}
      )
    endforeach()

    # Section 2: Installs the top-level `pynini` compatibility package (`import
    # pynini`) that re-exports all symbols and `__version__` from
    # `opengrm.pynini.pynini`.
    file(MAKE_DIRECTORY ${WHEEL_STAGE_DIR}/pynini)
    file(
      WRITE ${WHEEL_STAGE_DIR}/pynini/__init__.py
      "from opengrm.pynini.pynini import *\nfrom opengrm.pynini.pynini import __version__\n"
    )
    install(FILES ${WHEEL_STAGE_DIR}/pynini/__init__.py
                  ${WHEEL_STAGE_DIR}/py.typed
            DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/pynini
    )

    # Section 3: Installs bundled OpenFst Python bindings under both the
    # monorepo namespace (`from openfst import pywrapfst`) and the legacy
    # top-level PyPI namespace (`import pywrapfst`).
    if(TARGET pywrapfst)
      install(TARGETS pywrapfst
              DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/openfst/extensions/python
      )
      install(
        FILES ${OPENFST_TEST_ENV}/openfst/__init__.py
              ${OPENFST_TEST_ENV}/openfst/pywrapfst.py
              ${WHEEL_STAGE_DIR}/py.typed
        DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/openfst
      )
      install(FILES ${OPENFST_TEST_ENV}/openfst/extensions/__init__.py
              DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/openfst/extensions
      )
      install(FILES ${OPENFST_TEST_ENV}/openfst/extensions/python/__init__.py
                    ${WHEEL_STAGE_DIR}/py.typed
              DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/openfst/extensions/python
      )

      file(MAKE_DIRECTORY ${WHEEL_STAGE_DIR}/pywrapfst)
      file(WRITE ${WHEEL_STAGE_DIR}/pywrapfst/__init__.py
           "from openfst.extensions.python.pywrapfst import *\n"
      )
      install(FILES ${WHEEL_STAGE_DIR}/pywrapfst/__init__.py
                    ${WHEEL_STAGE_DIR}/py.typed
              DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/pywrapfst
      )
      if(openfst_SOURCE_DIR
         AND EXISTS
             ${openfst_SOURCE_DIR}/openfst/extensions/python/pywrapfst.pyi
      )
        install(
          FILES ${openfst_SOURCE_DIR}/openfst/extensions/python/pywrapfst.pyi
          DESTINATION ${PYNINI_PYTHON_INSTALL_DIR}/openfst/extensions/python
        )
      endif()
    endif()
  endif()

  if(OPENGRM_BUILD_TESTS)
    # Fail fast at configure time if `absl-py` is missing (OpenFst's own check
    # is skipped when `OPENFST_BUILD_TESTS` is OFF).
    execute_process(
      COMMAND ${Python3_EXECUTABLE} -P -c "import absl.testing.absltest"
      RESULT_VARIABLE _absl_py_exit_code
      OUTPUT_QUIET ERROR_QUIET
    )
    if(_absl_py_exit_code)
      message(
        FATAL_ERROR
          "Python package 'absl-py' is required for Pynini tests but was not "
          "found. Install it (e.g., `pip install absl-py`) or disable tests "
          "(-DOPENGRM_BUILD_TESTS=OFF)."
      )
    endif()

    # Test data setup
    set(TEST_RUNFILES_DIR ${CMAKE_CURRENT_BINARY_DIR}/testrunfiles)

    function(prepare_testdata src_dir dest_rel_path)
      if(EXISTS ${src_dir})
        file(COPY ${src_dir} DESTINATION ${TEST_RUNFILES_DIR}/${dest_rel_path})
      else()
        message(WARNING "Testdata source not found: ${src_dir}")
      endif()
    endfunction()

    if(openfst_SOURCE_DIR)
      prepare_testdata(${openfst_SOURCE_DIR}/openfst/test/testdata openfst/test)
      prepare_testdata(${openfst_SOURCE_DIR}/openfst/extensions/far/testdata
                       openfst/extensions/far
      )
      prepare_testdata(${openfst_SOURCE_DIR}/openfst/extensions/mpdt/testdata
                       openfst/extensions/mpdt
      )
      prepare_testdata(${openfst_SOURCE_DIR}/openfst/extensions/pdt/testdata
                       openfst/extensions/pdt
      )
    endif()

    prepare_testdata(${CMAKE_SOURCE_DIR}/opengrm/string/testdata opengrm/string)
    prepare_testdata(${CMAKE_SOURCE_DIR}/opengrm/operators/testdata
                     opengrm/operators
    )
    prepare_testdata(${CMAKE_CURRENT_SOURCE_DIR}/examples/testdata
                     opengrm/pynini/examples
    )

    if(UNIX)
      set(PATH_SEP ":")
    else()
      set(PATH_SEP ";")
    endif()

    set(TEST_PYTHONPATH
        "${CMAKE_CURRENT_BINARY_DIR}${PATH_SEP}${OPENFST_TEST_ENV}"
    )

    # Register all Python unit tests that do not require build-time FAR/LM
    # generation (`examples/latin/verbs_test.py` and
    # `examples/chatspeak_model_test.py` depend on generated fixtures).
    set(_pynini_tests
        pynini_test.py
        runfiles_test.py
        lib/byte_test.py
        lib/edit_transducer_test.py
        lib/features_test.py
        lib/paradigms_test.py
        lib/pynutil_test.py
        lib/rewrite_test.py
        lib/rule_cascade_test.py
        lib/stringfile_test.py
        lib/tagger_test.py
        lib/utf8_test.py
        export/export_test.py
        export/grm_test.py
        export/multi_grm_test.py
        examples/case_test.py
        examples/chatspeak_test.py
        examples/dates_test.py
        examples/g2p_test.py
        examples/numbers_test.py
        examples/plurals_test.py
        examples/t9_test.py
        examples/weather_test.py
    )
    if(NOT openfst_SOURCE_DIR)
      # `pynini_test.py` and `runfiles_test.py` read uninstalled `.fst`/`.far`
      # fixtures from OpenFst's source tree (`openfst/*/testdata`).
      list(
        REMOVE_ITEM
        _pynini_tests
        pynini_test.py
        runfiles_test.py
      )
    endif()

    foreach(_test_rel IN LISTS _pynini_tests)
      string(
        REGEX
        REPLACE "\\.py$"
                ""
                _test_name
                "${_test_rel}"
      )
      string(
        REPLACE "/"
                "_"
                _test_name
                "${_test_name}"
      )
      if(_test_rel MATCHES "/")
        set(_test_name "pynini_${_test_name}")
      endif()
      set(_test_tmpdir "${CMAKE_CURRENT_BINARY_DIR}/tmp/${_test_name}")
      file(MAKE_DIRECTORY "${_test_tmpdir}")
      # Pass `-P` (Python 3.11+) so the script directory is not prepended to
      # `sys.path` (otherwise `examples/numbers.py` shadows stdlib `numbers`).
      add_test(NAME ${_test_name}
               COMMAND ${Python3_EXECUTABLE} -P
                       ${CMAKE_CURRENT_SOURCE_DIR}/${_test_rel}
      )
      set_tests_properties(
        ${_test_name}
        PROPERTIES
          ENVIRONMENT
            "PYTHONPATH=${TEST_PYTHONPATH};TEST_SRCDIR=${TEST_RUNFILES_DIR};TEST_TMPDIR=${_test_tmpdir}"
      )
    endforeach()
  endif()

else()
  message(STATUS "Python3 or Cython not found. Skipping Pynini build.")
endif()
