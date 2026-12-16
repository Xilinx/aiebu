.. _README.rst:

..
    comment:: SPDX-License-Identifier: MIT
    comment:: Copyright (C) 2024-2026 Advanced Micro Devices, Inc.

============================
AIE Binary Utilities (aiebu)
============================

This repository contains library and utilities to work with AIE *ctrlcode*

Init workspace, including submodules
====================================

::

   git submodule update --init --recursive

Build Dependencies
==================

 * cmake 3.18 or above (3.24 on windows)
 * c++17 compiler
 * Boost (header only) minimum version supported is 1.76
 * cxxopts (included as submodule)
 * ELFIO (included as submodule)
 * zstd (included as submodule)

Python Dependencies (optional)
------------------------------

 * pylint
 * markdown (for regenerating ISA stubs and documentation)
 * pyyaml (for regenerating ISA stubs and documentation)
 * Jinja2 (for regenerating ISA stubs and documentation)
 * GitPython (for testing)

Build Instruction
=================
Linux
-----
Ubuntu minimum supported version is 24.04
Fedora minimum supported version is 45

::

   cd build
   ./build.sh

Windows
-------

aiebu uses *hybrid* linking on Windows which involves static linking with C++ but
dynamic linking with Universal C Runtime. There is no dependency on MS VCRT.

::

   cd build
   ./build22.bat

Test
----

aiebu comes with more than 250 tests that are executed via CTest. The tests exercise command line tools: aiebu-asm and aiebu-dump, and aiebu public C/C++ APIs. Tests are automatically executed as part of the build.

Directories ``test/cpp_test`` and ``test/cmake-test/sample`` contain sample code to show usage of public C/C++ APIs.


Public Header Files
-------------------

::

   opt/xilinx/aiebu/include
   └── aiebu
       ├── aiebu_assembler.h
       ├── aiebu_error.h
       └── aiebu.h

Compiled Libraries
------------------

By default aiebu produces a static library for static linking with clients like `XRT <https://github.com/Xilinx/XRT>`_.

::

   opt/xilinx/aiebu/lib
   └── libaiebu.a

Generating ISA Stubs and HTML Documentation
===========================================

AIE4 ctrlcode ISA stubs and documentation can be generated on Linux if desired. It requires python packages listed above in Python Dependencies above.

Linux
-----

::

   cd build/Release
   make isa-spec-gen

ELF Format for AIE Architectures
================================

aiebu generates ELF files for AIE ctrlcode. The ELF header contains OS/ABI
(``e_ident[EI_OSABI]``) and ABI version (``e_ident[EI_ABIVERSION]``) fields
that identify the target architecture and ELF format version. OS/ABI values
are chosen with high Hamming distance for robustness against bit flips. The
ABI version uses major.minor encoding: upper nibble = major version, lower
nibble = minor version.

The complete ELF specification — header fields, OS/ABI and ABI version
values, program headers, section layout, dynamic address patching, NOTE
metadata, coredump format and compression — is documented in the
`AMD NPU ctrlcode ELF Specification <https://xilinx.github.io/aiebu/ctrlcode_elf_spec.html>`_.

The sections below describe aiebu assembler behavior that is specific to this
repository.

Behavior by Target Option
-------------------------

The following table shows how the ``-t`` option and ``.target`` directive
affect ELF version and OS/ABI:

.. list-table:: ELF Output by Target
   :header-rows: 1
   :widths: 30 20 15 35

   * - -t Option
     - .target in ASM
     - ELF Version
     - OS/ABI
   * - aie2ps/aie4 (non-config)
     - Any (ignored)
     - 0x02
     - aie2ps_group (0x46)
   * - aie2ps_config/aie4_config
     - Not present
     - 0x03
     - aie2ps_group (0x46)
   * - aie2ps_config/aie4_config
     - Present
     - 0x20
     - Based on .target value
   * - aie2_config/aie2p_config
     - N/A (binary input)
     - 0x20
     - aie2p (0x45)
   * - aie2/aie2p (non-config)
     - N/A (binary input)
     - 0x02
     - aie2p (0x45)

**Key points:**

* Non-config ELFs always use version 0x02, regardless of ``.target`` directive
* Config ELFs use version 0x20 only when ``.target`` directive is present
* Version 0x20 enables architecture-specific OS/ABI values

Version and OS/ABI compatibility rules for ELF readers are documented in the
`AMD NPU ctrlcode ELF Specification <https://xilinx.github.io/aiebu/ctrlcode_elf_spec.html>`_.

Constants Definition
--------------------

All OS/ABI (``osabi_*``) and ELF version (``elf_version_*``) constants are
defined in a single header file: ``src/cpp/elf/aie_elf_constants.h``.
