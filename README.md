![OpenGrm Logo](docs/images/logo.svg)

# OpenGrm Libraries

[![GitHub license](https://img.shields.io/badge/license-Apache2-blue.svg)](https://github.com/google-research/opengrm/blob/main/LICENSE)
[![C++ version](https://img.shields.io/badge/C++17-blue.svg?style=flat&logo=c%2B%2B)](https://en.cppreference.com/w/cpp/17)
[![Bazel (x64 Linux)](https://github.com/google-research/opengrm/actions/workflows/bazel_x64_linux.yml/badge.svg)](https://github.com/google-research/opengrm/actions/workflows/bazel_x64_linux.yml)
[![CMake (x64 Linux)](https://github.com/google-research/opengrm/actions/workflows/cmake_x64_linux.yml/badge.svg)](https://github.com/google-research/opengrm/actions/workflows/cmake_x64_linux.yml)
[![Bazel (arm64 macOS)](https://github.com/google-research/opengrm/actions/workflows/bazel_arm64_macos.yml/badge.svg)](https://github.com/google-research/opengrm/actions/workflows/bazel_arm64_macos.yml)
[![CMake (arm64 macOS)](https://github.com/google-research/opengrm/actions/workflows/cmake_arm64_macos.yml/badge.svg)](https://github.com/google-research/opengrm/actions/workflows/cmake_arm64_macos.yml)
[![Pynini Wheels](https://github.com/google-research/opengrm/actions/workflows/wheels.yml/badge.svg)](https://github.com/google-research/opengrm/actions/workflows/wheels.yml)

OpenGrm is a collection of open-source libraries for constructing, combining,
applying and searching formal grammars and related representations, using the
[OpenFst](https://github.com/google-research/openfst) library for their
underlying finite-state models. This collection includes:

*   [Baum-Welch](/opengrm/baumwelch/README.md): parameter estimation and decoding using a
    channel model represented as weighted finite-state transducers (WFSTs).
*   [NGram](/opengrm/ngram/README.md): making and modifying n-gram language models
    encoded as WFSTs.
*   [Pynini](/opengrm/pynini/README.md): a Python
    library for compiling a grammar of strings, regular expressions, and
    context-dependent rewrite rules into WFSTs.
*   [SFst](/opengrm/sfst/README.md): normalizing, sampling, combining, and approximating
    stochastic finite-state transducers, including making and modifying n-gram
    language models encoded as WFSTs.
*   [Thrax](/opengrm/thrax/README.md): a set of tools for compiling grammars expressed as
    regular expressions and context-dependent rewrite rules into WFSTs.
*   Several helper libraries for formal grammar compilation
    [functions](/opengrm/operators/README.md), [path](/opengrm/paths/README.md) iteration,
    [rewrite](/opengrm/rewrite/README.md) rule operations, and [string](/opengrm/string/README.md)
    automata manipulation.
*   Bazel scaffolding for grammar [testing](/opengrm/testing/README.md).

Please also see https://www.opengrm.org for extensive documentation.

## Building

### Prerequisites

*   A C++17 compatible compiler such as
    [gcc >= 7.5.0 or clang >= 14.0.0](https://github.com/google/oss-policies-info/blob/main/foundational-cxx-support-matrix.md#compilers-tools-build-systems).

### Bazel

OpenGrm can be built and tested using [Bazel](https://bazel.build) 9.1.1 or
newer.

```bash
# Build the entire project
bazel build //...

# Run all tests
bazel test //...
```

Alternatively, [Bazelisk](https://github.com/bazelbuild/bazelisk) can be used
for building.

#### Example: Baum-Welch trainer

The following example builds Baum-Welch trainer using Bazelisk on macOS:

```shell
# Get OpenGrm and download Bazelisk.
BAZELISK_VERSION=...
git clone https://github.com/google-research/opengrm.git
wget https://github.com/bazelbuild/bazelisk/releases/download/v${BAZELISK_VERSION}/bazelisk-darwin-arm64
chmod +x bazelisk-darwin-arm64

# Build all the Baum-Welch tools and libraries, and run the tests.
cd opengrm
../bazelisk-darwin-arm64 build -c opt opengrm/baumwelch/...
../bazelisk-darwin-arm64 test -c opt opengrm/baumwelch/...

# Use the tool.
bazel-bin/opengrm/baumwelch/baumwelchtrain --help
```

### CMake

OpenGrm can also be built with [CMake](https://cmake.org) 3.22 or higher.

#### Prerequisites

*   If you are building Thrax grammar compiler, the required prerequisite is
    [GNU Bison](https://en.wikipedia.org/wiki/GNU_Bison) parser generator
    (version 3.0 or higher), which on Linux can be installed using the system
    package manager, e.g., `sudo apt-get install bison`.
*   For building Python components (e.g., Pynini):
    *   Python 3.11 or higher and development headers (e.g., `python3-dev`).
    *   [Cython](https://cython.org/) (`pip install cython`).
    *   [absl-py](https://github.com/abseil/abseil-py) (`pip install absl-py`)
        at runtime and to run tests.

#### Build and Test

By default, dependencies like [Abseil](https://github.com/abseil/abseil-cpp),
[GoogleTest](https://github.com/google/googletest),
[Google Protocol Buffers](https://github.com/protocolbuffers/protobuf), and
[OpenFst](https://github.com/google-research/openfst) are automatically
downloaded using `FetchContent`:

```bash
# Configure the project.
# Use -DOPENGRM_BUILD_TESTS=OFF to skip building tests.
cmake -S . -B build \
  -DOPENGRM_ENABLE_BAUMWELCH=ON -DOPENGRM_ENABLE_SFST=ON \
  -DOPENGRM_ENABLE_NGRAM=ON -DOPENGRM_ENABLE_THRAX=ON

# Build the project.
# On Linux, `-j$(nproc)` can be used to reduce typing.
# https://man7.org/linux/man-pages/man1/nproc.1.html
cmake --build build -j$(getconf _NPROCESSORS_ONLN)

# Run tests.
ctest --test-dir build --output-on-failure -j$(getconf _NPROCESSORS_ONLN)
```

Building Python extensions requires `-DBUILD_SHARED_LIBS=ON`:

```bash
# Configure Pynini.
cmake -S . -B build -DOPENGRM_ENABLE_PYNINI=ON -DBUILD_SHARED_LIBS=ON

# Build.
cmake --build build -j$(getconf _NPROCESSORS_ONLN)

# Run tests.
ctest --test-dir build --output-on-failure -j$(getconf _NPROCESSORS_ONLN)
```

#### Install

Installing OpenGrm requires `-DOPENGRM_ENABLE_INSTALL=ON` along with
pre-installed [Abseil](https://github.com/abseil/abseil-cpp)
(`-DOPENGRM_USE_SYSTEM_ABSEIL=ON`) and
[OpenFst](https://github.com/google-research/openfst)
(`-DOPENGRM_USE_SYSTEM_OPENFST=ON`, built with `-DOPENFST_ENABLE_GRM=ON`, plus
`-DOPENFST_ENABLE_SPECIAL=ON -DOPENFST_ENABLE_COMPACT_FSTS=ON` if building
Baum-Welch tests with `-DOPENGRM_BUILD_TESTS=ON`). Pass
`-DCMAKE_PREFIX_PATH=<prefix>` if Abseil or OpenFst is installed in a
non-standard prefix. OpenGrm is tested against the Abseil release pinned in the
top-level `CMakeLists.txt`; older releases may lack required targets such as
`absl::nullability` or `absl::vlog_is_on`.

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DOPENGRM_ENABLE_INSTALL=ON \
  -DOPENGRM_USE_SYSTEM_ABSEIL=ON \
  -DOPENGRM_USE_SYSTEM_OPENFST=ON \
  -DOPENGRM_BUILD_TESTS=OFF \
  -DOPENGRM_ENABLE_BAUMWELCH=ON -DOPENGRM_ENABLE_SFST=ON \
  -DOPENGRM_ENABLE_NGRAM=ON -DOPENGRM_ENABLE_THRAX=ON
cmake --build build -j$(getconf _NPROCESSORS_ONLN)

# Use --prefix to specify an installation directory.
cmake --install build --prefix /usr/local
```

To also install Pynini via CMake, add `-DOPENGRM_ENABLE_PYNINI=ON` and
`-DBUILD_SHARED_LIBS=ON` against a shared Abseil installation
(`-DBUILD_SHARED_LIBS=ON`) and a shared OpenFst installation built with
`-DOPENFST_ENABLE_PYTHON=ON` for the same Python version (pass
`-DOpenFst_PYTHON_DIR=<site-packages>` if OpenFst's Python package is installed
elsewhere). For a standalone Python install without pre-installed Abseil or
OpenFst, use `pip install .` (see
[Python Wheels (Pynini)](#python-wheels-pynini)).

#### Configuration Options

General build, install, and dependency options:

Option                        | Description                       | Default
:---------------------------- | :-------------------------------- | :------
`BUILD_SHARED_LIBS`           | Build shared libraries            | `OFF`
`OPENGRM_BUILD_TESTS`         | Build unit tests                  | `ON`
`OPENGRM_ENABLE_BIN`          | Build command-line executables    | `ON`
`OPENGRM_ENABLE_INSTALL`      | Enable `cmake --install` targets  | `OFF`
`OPENGRM_RUN_SLOW_TESTS`      | Run slow tests as part of `ctest` | `OFF`
`OPENGRM_USE_SYSTEM_ABSEIL`   | Use installed Abseil              | `OFF`
`OPENGRM_USE_SYSTEM_GTEST`    | Use installed GoogleTest          | `OFF`
`OPENGRM_USE_SYSTEM_OPENFST`  | Use installed OpenFst             | `OFF`
`OPENGRM_USE_SYSTEM_PROTOBUF` | Use installed Protobuf            | `OFF`

Component options:

Option                     | Description                          | Default
:------------------------- | :----------------------------------- | :------
`OPENGRM_ENABLE_BAUMWELCH` | Build Baum-Welch trainer and decoder | `OFF`
`OPENGRM_ENABLE_NGRAM`     | Build N-gram library and tools       | `OFF`
`OPENGRM_ENABLE_PYNINI`    | Build Pynini (requires shared libs)  | `OFF`
`OPENGRM_ENABLE_SFST`      | Build stochastic transducers         | `OFF`
`OPENGRM_ENABLE_THRAX`     | Build Thrax grammar compiler         | `OFF`

Example usage:

```bash
cmake -S . -B build -DOPENGRM_ENABLE_SFST=ON -DBUILD_SHARED_LIBS=ON
```

### Python Wheels (Pynini)

Pynini (along with bundled `pywrapfst` OpenFst Python bindings) can also be
installed directly from [PyPI](https://pypi.org/project/pynini/) (`x86_64` Linux
`manylinux_2_28` binary wheels and source distributions) or built locally from
the repository root via PEP 517:

```bash
# Installs from PyPI.
pip install pynini

# Builds and installs from a local OpenGrm checkout.
pip install .
```

To build, repair (`auditwheel`), and smoke/unit-test `manylinux_2_28_x86_64`
wheels inside an isolated container using Docker BuildKit (either for all
supported Python 3.11–3.15 runtimes or a single runtime shard):

```bash
# Builds, tests, and exports wheels for all supported Python runtimes to ./wheelhouse.
docker buildx build -f opengrm/pynini/Dockerfile \
  --target=export-wheels \
  --output type=local,dest=./wheelhouse .

# Or builds, tests, and exports a single Python runtime shard (e.g., CPython 3.12).
docker buildx build -f opengrm/pynini/Dockerfile \
  --target=export-wheels \
  --build-arg PYTHON_TAGS=cp312-cp312 \
  --output type=local,dest=./wheelhouse .
```

For the automated GitHub Actions wheel build and PyPI release runbook, see [Releasing Pynini wheels](/opengrm/pynini/docs/releasing.md).

## Release History

The `main` branch includes the full historic release lineage of OpenGrm's
constituent libraries (`ngram`, `thrax`, `pynini`, `sfst`, `baumwelch`) prior to
their consolidation into a single repository.

### Listing Tags and Releases

To list all historic component release tags:

```bash
git tag -l
```

Release tags follow the format `<component>-<version>` (e.g., `thrax-1.3.8`,
`pynini-2.1.5`, `ngram-1.3.14`).

### Checking Out or Viewing a Specific Release

To check out a specific historic release:

```bash
git checkout <tag-name>
```

To view the change history of a specific component:

```bash
git log --full-history -- <component>/
```

For example, to trace the commit history of Thrax or Pynini:

```bash
git log --full-history -- thrax/
git log --full-history -- pynini/
```

## Citing OpenGrm

See the directories of individual OpenGrm components, such as Pynini or SFst,
for component-specific references. To cite OpenGrm as a whole in a publication,
please cite [Roark et al. (2012)](https://aclanthology.org/P12-3011):

```bibtex
@inproceedings{roark-etal-2012-opengrm,
    title = "The {O}pen{G}rm open-source finite-state grammar software libraries",
    author = "Roark, Brian and Sproat, Richard and Allauzen, Cyril and Riley, Michael and Sorensen, Jeffrey and Tai, Terry",
    editor = "Zhang, Min",
    booktitle = "Proceedings of the {ACL} 2012 System Demonstrations",
    month = jul,
    year = "2012",
    address = "Jeju Island, Korea",
    publisher = "Association for Computational Linguistics",
    url = "https://aclanthology.org/P12-3011/",
    pages = "61--66"
}
```

## Pull Requests

At this time, we do not accept pull requests.

Commits may be force-pushed at any time until we start accepting them.

## License

OpenGrm is licensed under the terms of the Apache license. See
[LICENSE](LICENSE) for more information.

## Disclaimer

This is not an officially supported Google product. This project is not eligible
for the
[Google Open Source Software Vulnerability Rewards Program](https://bughunters.google.com/open-source-security).
