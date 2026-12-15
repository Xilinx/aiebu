# AIE Binary Utilities (aiebu)

**aiebu** provides the library and utilities to work with AIE *ctrlcode*. It
assembles AI Engine control code binaries (TXN buffers or assembly files),
control packets, PM control packets, and address-patching metadata into
Executable and Loadable Format (**ELF**) files. The generated ELF files are
loaded by [XRT](https://github.com/Xilinx/XRT) and executed by NPU firmware,
with loadable sections patched at run time.

Source code: [github.com/Xilinx/aiebu](https://github.com/Xilinx/aiebu)

---

## Documentation

### ELF Specification

- [IPU Execution Buffer ELF Specification — Summary](./IPU_EXECUTION_BUFFER_ELF_SPEC_SUMMARY.md)

  Summary of the ELF container format used for IPU/NPU execution buffers:
  ELF header fields (`EM_AIECTRLCODE`, OS/ABI and ABI version encoding),
  program headers, section layout (`.ctrltext`, `.ctrldata`,
  `.preempt_save`/`.preempt_restore`, `.ctrlpkt.pm.*`, `.pdi.*`, group
  sections), dynamic symbol resolution and run-time address patching
  (`.dynsym`/`.dynstr`/`.dynamic`/`.reldyn`), XRT NOTE metadata sections,
  AIE coredump ELF, and section compression.

### Getting Started

- [README](https://github.com/Xilinx/aiebu/blob/main/README.rst)

  Build dependencies and instructions (Linux/Windows), public C/C++ headers
  and libraries, ISA stub/documentation generation, and the ELF OS/ABI and
  ABI-version tables with target-option behavior.

- [AIEBU User Manual](https://github.com/Xilinx/aiebu/blob/main/AIEBU_USER_MANUAL.rst)

  Reference for the `aiebu-asm` command-line assembler: supported targets
  (`aie2txn`, `aie2asm`, `aie2ps`), options, and usage examples.

### Key Components

| Component | Description |
|---|---|
| `libaiebu` | Static library with public C/C++ APIs (`aiebu.h`, `aiebu_assembler.h`, `aiebu_error.h`) for assembling ctrlcode into ELF |
| `aiebu-asm` | Command-line assembler producing ELF from control code, control packets, and patching JSON |
| ISA specification | AIE2PS/AIE4 ctrlcode ISA specs and generated stubs under `specification/` |
| Disassembler / analyzer / dtrace | Tools for inspecting and debugging generated ctrlcode ELF files |

### ELF Quick Reference

| Field | Value |
|---|---|
| Class / Endianness | 32-bit (`ELFCLASS32`), little endian |
| `e_machine` | 269 (`EM_AIECTRLCODE`) |
| `e_type` | `ET_EXEC` (executables), `ET_CORE` (AIE coredumps) |
| OS/ABI (`EI_OSABI`) | `aie2ps` 0x40, `aie2p` 0x45, `aie2ps_group` 0x46, `aie4` 0x4B, `aie4a` 0x56, `aie4z` 0x69 |
| ABI version (`EI_ABIVERSION`) | 0x02 non-config, 0x03 legacy config, 0x10 legacy AIE2P config (read-only), 0x20 config with `.target`, 0x21 merged sections |

See the [ELF specification summary](./IPU_EXECUTION_BUFFER_ELF_SPEC_SUMMARY.md)
and the [README](https://github.com/Xilinx/aiebu/blob/main/README.rst) for the
full details. Constants are defined in
[`src/cpp/elf/aie_elf_constants.h`](https://github.com/Xilinx/aiebu/blob/main/src/cpp/elf/aie_elf_constants.h).

---

## License

aiebu is licensed under the [MIT License](https://github.com/Xilinx/aiebu/blob/main/LICENSE).
