# Pynini: Grammar compilation in Python

[![Pynini Wheels][wheels-badge]][wheels-url] [![PyPI][pypi-badge]][pypi-url]
[![Conda-Forge][conda-badge]][conda-url] [![Python][python-badge]][pypi-url]

```
    ,ggggggggggg,
   dP"""88""""""Y8,
   Yb,  88      `8b
    `"  88      ,8P                        gg                  gg
        88aaaad8P"                         ""                  ""
        88"""""  gg     gg   ,ggg,,ggg,    gg    ,ggg,,ggg,    gg
        88       I8     8I  ,8" "8P" "8,   88   ,8" "8P" "8,   88
        88       I8,   ,8I  I8   8I   8I   88   I8   8I   8I   88
        88      ,d8b, ,d8I ,dP   8I   Yb,_,88,_,dP   8I   Yb,_,88,_
        88      P""Y88P"8888P'   8I   `Y88P""Y88P'   8I   `Y88P""Y8
                      ,d8I'
                    ,dP'8I
                   ,8"  8I
                   I8   8I
                   `8, ,8I
                    `Y8P"
```

## Getting started

Pynini is a Python extension library for compiling, optimizing, and applying
grammar rules into weighted finite-state transducers (WFSTs), pushdown
transducers (PDTs), and multi-pushdown transducers (MPDTs) backed by
[OpenFst](https://www.openfst.org).

To get started, see [the docs](https://github.com/google-research/opengrm/blob/main/opengrm/pynini/docs/index.md) or [pynini.opengrm.org](https://pynini.opengrm.org).

For some more context, see
[How to get superior text processing in Python with Pynini](https://www.oreilly.com/ideas/how-to-get-superior-text-processing-in-python-with-pynini)
and
[Pynini: A Python library for weighted finite-state grammar compilation](http://openfst.cs.nyu.edu/twiki/pub/GRM/Pynini/pynini-paper.pdf).

## Open-source installation

Pynini supports CPython 3.11–3.15 and PyPy 3.11, with both top-level imports
(`import pynini`, `import pywrapfst`) and monorepo imports
(`from opengrm.pynini import pynini`, `from openfst import pywrapfst`):

| Distribution & install    | Platform /          | Python            | Build & release                          |
:                           : architecture        :                   :                                          :
| :------------------------ | :------------------ | :---------------- | :--------------------------------------: |
| **PyPI wheels**<br>`pip   | Linux `x86_64`      | CPython           | [![Pynini                                |
: install pynini`           : (`manylinux_2_28`)  : 3.11-3.15<br>PyPy : Wheels][wheels-badge]][wheels-url]       :
:                           :                     : 3.11              : [![PyPI][pypi-badge]][pypi-url]          :
| **PyPI `sdist` /          | From                | >= 3.11 (headers) | [✅ Built & checked in CI][wheels-url]    |
: source**<br>`pip install  : source<br>(C++17,   :                   :                                          :
: .`                        : CMake >= 3.22)      :                   :                                          :
| **Conda-Forge**<br>`conda | Linux (`64`,        | CPython 3.10-3.14 | [![Conda-Forge][conda-badge]][conda-url] |
: install -c conda-forge    : `aarch64`,          :                   :                                          :
: pynini`                   : `ppc64le`)<br>macOS :                   :                                          :
:                           : (`64`,              :                   :                                          :
:                           : `arm64`)<br>Windows :                   :                                          :
:                           : (`win-64`)          :                   :                                          :

> **Note:** To build from source without PyPI wheels, clone
> [`google-research/opengrm`](https://github.com/google-research/opengrm) and
> run `pip install .` from the repository root. macOS and Windows binary
> packages are published via Conda-Forge.

## Citation

If you use Pynini in your research, please cite:

> K. Gorman. 2016.
> [Pynini: A Python library for weighted finite-state grammar compilation](http://openfst.cs.nyu.edu/twiki/pub/GRM/Pynini/pynini-paper.pdf).
> In *Proc. ACL Workshop on Statistical NLP and Weighted Automata*, pages 75–80.

[wheels-badge]: https://github.com/google-research/opengrm/actions/workflows/wheels.yml/badge.svg
[wheels-url]: https://github.com/google-research/opengrm/actions/workflows/wheels.yml
[pypi-badge]: https://img.shields.io/pypi/v/pynini.svg
[pypi-url]: https://pypi.org/project/pynini/
[conda-badge]: https://img.shields.io/conda/vn/conda-forge/pynini.svg
[conda-url]: https://anaconda.org/conda-forge/pynini
[python-badge]: https://img.shields.io/badge/python-3.11%20%7C%203.12%20%7C%203.13%20%7C%203.14%20%7C%203.15%20%7C%20PyPy%203.11-blue.svg
