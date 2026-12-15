# IPU Execution Buffer ELF Specification — Summary

> Summary of the Confluence page
> [IPU Execution Buffer ELF Specification](https://amd.atlassian.net/wiki/spaces/AIE/pages/779178481/IPU+Execution+Buffer+ELF+Specification)
> (AIE space, page id `779178481`, summarized from version 95).
>
> The page defines the ELF container format for execution sequences (ctrlcode,
> control packets, etc.) executed by IPU firmware. The ELF is produced by XRT
> assembler tools (runtime or compile-time, e.g. AIEBU) and consumed by
> XRT / drivers / firmware.

---

## 1. Overall ELF Definition

- **Format:** 32-bit ELF (`Elf32_Ehdr`), little endian.
- **Layout:** ELF Header → Program Header Table → sections
  (`.ctrltext`/instruction sections, optional `.ctrldata`, optional symbol
  tables) → optional Section Header Table.
- The instruction buffer and control-packet buffer are carried in **two
  loadable program segments**; additional sections carry relocation
  (address-patching) info, debug info, and metadata.

## 2. ELF Header

| Offset | Size | Field | Value | Comment |
|---|---|---|---|---|
| 0x00 | 4 | `e_ident[EI_MAG0..3]` | `7F 45 4C 46` | ELF magic |
| 0x04 | 1 | `e_ident[EI_CLASS]` | 1 | 32-bit addresses |
| 0x05 | 1 | `e_ident[EI_DATA]` | 1 | Little endian |
| 0x06 | 1 | `e_ident[EI_VERSION]` | 1 | Original version |
| 0x07 | 1 | `e_ident[EI_OSABI]` | see below | Target AIE architecture |
| 0x08 | 1 | `e_ident[EI_ABIVERSION]` | see below | ABI version |
| 0x09 | 7 | `e_ident[EI_PAD]` | 0 | Reserved padding |
| 0x10 | 2 | `e_type` | 0x02 | `ET_EXEC` (executable) |
| 0x12 | 2 | `e_machine` | **269** | `EM_AIECTRLCODE` — officially assigned machine code for AIE ctrlcode |
| 0x14 | 4 | `e_version` | 1 | Original ELF version |
| 0x18 | 4 | `e_entry` | 0 | Decided by XRT |
| 0x1C | 4 | `e_phoff` | 0x34 | Program header table immediately follows ELF header |
| 0x20 | 4 | `e_shoff` | TBD | Section header table offset |
| 0x24 | 4 | `e_flags` | N/A | Not used |
| 0x28 | 2 | `e_ehsize` | 52 | Header size (32-bit format) |
| 0x2A | 2 | `e_phentsize` | 32 | Program header entry size |
| 0x2C | 2 | `e_phnum` | 2 | Starts at 2 (`.ctrltext` and `.ctrldata`) |
| 0x2E | 2 | `e_shentsize` | TBD | N/A if no section header table |
| 0x30 | 2 | `e_shnum` | TBD | N/A if no section header table |
| 0x32 | 2 | `e_shstrndx` | TBD | N/A if no section header table |

### 2.1 EI_OSABI values (target architecture)

| Value (dec) | Value (hex) | Architecture |
|---|---|---|
| 69 | 0x45 | AMD AIE2P |
| 64 | 0x40 | AMD AIE2PS |
| 70 | 0x46 | AMD AIE2PS group |
| 75 | 0x4B | AMD AIE4 |
| 86 | 0x56 | AMD AIE4A |
| 105 | 0x69 | AMD AIE4Z |

### 2.2 EI_ABIVERSION values

ELF readers use the ABI version to determine valid OS/ABI values, per the
compatibility column below.

| ABI (Major.Minor) | Hex | Meaning | Valid OS/ABI (compatibility) |
|---|---|---|---|
| 0.1 | 0x01 | Addend's lower 5 bits used as *patching schema*. AIE2P non-group sections (legacy ELFs); also AIE2PS/AIE4 V0.1. | `aie2p` (0x45) |
| 0.2 | 0x02 | No patching schema in addend; ELF **without** group sections. Non-group ELFs; AIE2PS/AIE4 default to OSABI `0x46` (aie2ps_group), architecture not encoded in OSABI. | `aie2ps_group` (0x46) or `aie2p` (0x45). Used for all non-config ELFs. |
| 0.3 | 0x03 | No patching schema in addend; ELF **with** group sections (OSABI `0x46` for all aie2ps/aie4 targets). | `aie2ps_group` (0x46) only. Used for AIE2PS/AIE4 config ELFs without `.target` directive. |
| 1.0 | 0x10 | No patching schema in addend; AIE2P with group sections. | `aie2p` (0x45) only. Legacy AIE2P config; no longer written by the assembler, supported for reading existing ELF files only. |
| 2.0 | 0x20 | Group sections; OSABI now encodes the real target architecture. All new ELFs. | All OS/ABI values valid (`aie2ps`, `aie2p`, `aie2ps_group`, `aie4`, `aie4a`, `aie4z`). Used for config ELFs with `.target` directive or AIE2/AIE2P config. |
| 2.1 | 0x21 | Group sections **plus merged sections**: all pages per column packed into a single `.ctrltext.<col>` section, no separate `.ctrldata` sections. | All OS/ABI values valid (`aie2ps`, `aie2p`, `aie2ps_group`, `aie4`, `aie4a`, `aie4z`). |

The `.target` directive in assembly source determines whether the new config
format (version 0x20) is used. For config ELFs, when `.target` is present,
the assembler validates it against the `-t` command-line option and sets the
specific OS/ABI value. Non-config ELFs always use legacy values regardless of
the `.target` directive.

## 3. Program Headers

Each loadable segment uses a standard `Elf32_Phdr`:

| Offset | Size | Field | Value | Comment |
|---|---|---|---|---|
| 0x00 | 4 | `p_type` | 0x1 | `PT_LOAD` loadable segment |
| 0x04 | 4 | `p_offset` | TBD | Segment offset in file |
| 0x08 | 4 | `p_vaddr` | 0 | Instruction and control-packet buffers are allocated/loaded separately, so vaddr is 0 for both |
| 0x0C | 4 | `p_addr` | 0 | Reserved (physical address) |
| 0x10 | 4 | `p_filesz` | TBD | Segment size in file |
| 0x14 | 4 | `p_memsz` | TBD | Segment size in memory |
| 0x18 | 4 | `p_flags` | — | `.ctrltext`: `PF_X \| PF_R` (101b); `.ctrldata`: `PF_W \| PF_R` (110b) |
| 0x1C | 4 | `p_align` | 4 | 16-byte alignment |

## 4. Sections / Segments

### 4.1 Current (defined) sections

**Loadable segments:**

| Section name | OSABI/version | Purpose |
|---|---|---|
| `.ctrltext` | AIE2P V0.1/V0.2/V1.0 | Control code blob |
| `.ctrldata.<idx>` | AIE2P V0.1/V0.2/V1.0 | Control-packet data used by shim DMA to program shim DMA (`idx` makes the name unique) |
| `.preempt_save` | AIE2P V0.1/V0.2/V1.0 | Instructions for save operation during preemption |
| `.preempt_restore` | AIE2P V0.1/V0.2/V1.0 | Instructions for restore operation during preemption |
| `.ctrlpkt.pm.<id>` | AIE2P V0.1/V0.2/V1.0 | PM control-packet blob with PM ID `id` |
| `.pdi.<id>` | AIE2P V3 | AXI-MM PDI blob with `id` |
| `.ctrltext.<col>.<page>.<idx>` | AIE2PS_AIE4 V1 | Control code of a page on a column |
| `.ctrldata.<col>.<page>.<idx>` | AIE2PS_AIE4 V1 | Control data of a page on a column |

**Non-loadable sections:**

| Section name | OSABI/version | Purpose |
|---|---|---|
| `.group.<idx>` | AIE2P V1.0, AIE2PS_AIE4 V0.1 | Group of ctrlcode/ctrlpkt section indices for a given `kernel:instance` |
| `.note.xrt.configuration` | AIE2P V1.0, AIE2PS_AIE4 V0.1 | Partition size (number of columns); all kernels in one ELF must use the same column count and all control code must be relocatable |
| `.symtab` | AIE2P V1.0, AIE2PS_AIE4 V0.1 | `FUNC` symbols define the **kernel** signature via name mangling; `SECTION` symbols define the **instance** name, with `Ndx` referencing the owning kernel's `.symtab` index |
| `.dynsym` | all | Fixed-length external symbols |
| `.dynstr` | all | Symbol name strings |
| `.dynamic` | all | Pointer to the relocation section and its size |
| `.reldyn` | all | Dynamic relocations: addresses of symbols to patch at runtime |

### 4.2 Proposal (WIP) sections

Runtime configuration segments: `.rounting` (default routing), `.init`
(partition initialization), `.error_handling` (non-privileged error-handling
routines), `.default_pdi` (default DM/PM for partition), and paired
`.reconfig_instruction_<n>` / `.reconfig_pdi_<n>` (runtime PDI swap per
workload). Runtime execution: `.ctrltext`, `.ctrldata`, `.preempt_save`,
`.preempt_restore`. Runtime patching: `.dynsym`, `.dynstr`, `.dynamic`,
`.reldyn`.

### 4.3 Customized sections (AIE2PS and AIE4 only)

`xrt::elf` exposes an API to get a customized section blob by name, at three
scoping levels:

1. Global: `"section_name"`
2. Per kernel: `"kernel_name:section_name"`
3. Per kernel instance: `"kernel_name:instance_name:section_name"`

## 5. Symbol Resolution / Dynamic Address Patching

### 5.1 `.dynsym` entry fields

| Field | Meaning |
|---|---|
| `st_name` | Symbol name (index into `.dynstr`). Identifies the symbol at runtime for address patching; must match the CU argument name in the XCLBIN |
| `st_value` | Sub-symbol name under `st_name` (debug only, not used at runtime) |
| `st_size` | Size/mask, overloaded per patching schema: `shim_dma_48` → DMA size; `scaler_32` → mask; `scratch-pad-mem` (preemption) → required scratch-pad memory size; otherwise 0 |
| `st_info` | Symbol type `STT_RELC` (**8**): relocatable symbol with addend |
| `st_shndx` | Section in which this symbol is relocated |

### 5.2 `.dynstr`

Symbol string table. Example entries: `"weight"` (main symbol),
`"weight-layer[0]"` / `"weight-layer[1]"` (sub-symbols), `"control-packet"`
(control-packet patching), `"scratch-pad-mem"` (preemption).

### 5.3 `.dynamic`

Points to the `.reldyn` section and its size; uses tags `DT_RELA` (7) /
`DT_RELASZ` (8) since relocations carry addends.

### 5.4 `.reldyn` (relocation entries)

| Field | Meaning |
|---|---|
| `r_offset` | Where the symbol must be patched; depending on schema it points to the beginning of a BD or of a control-packet |
| `r_info` | Index into `.dynsym` of the symbol to patch |
| `r_addend` | Bits [31:5]: addend (address offset added to the symbol value at runtime before patching). Bits [4:0]: **patching schema** (ABI V0.1 only; removed in later ABI versions) |

**Patching schema values (in addend low bits, ABI 0.1):**

| Value | Schema |
|---|---|
| 1 | `uc_dma_remote_ptr` |
| 2 | `shim_dma_base_addr` (57-bit address) |
| 3 | 32-bit scalar |
| 4 | control-packet (48-bit address) |
| 5 | shim_dma (48-bit address) |

### 5.5 Patching use cases

- **Instruction buffer (shim-DMA-programs-shim-DMA flow):** the
  control-packet buffer address (BD data) and CU arguments (`ifm`, `ofm`,
  etc.) are patched into BD `Base_Address_Low` / `Base_Address_High` words in
  `.text_instr` at offsets given by `.reldyn`.
- **Control-packet buffer:** resolved symbol values are patched into
  `.data_ctrl` at locations given by `.reldyn`.
- **Preemption:** two `"scratch-pad-mem"` symbols — one targeting
  `.preempt_save` and one `.preempt_restore` — are patched when the
  scratch-pad address is known.
- **LOAD_PDI TXN opcode:** `"pdi-id-#"` symbols patch the `PDI_Address`
  field of the `XAIE_IO_LOAD_PDI` opcode (opcode 7; layout: byte 0 opcode,
  byte 1 padding, bytes 2–3 `PDI_ID`, bytes 4–7 `PDI_Size`, bytes 8–15
  `PDI_Address`) inside `.text_instr`.
- **XAIE_IO_LOAD_PM_START opcode (opcode 9):** PM blobs live in
  `.ctrlpkt.pm.<n>` sections; layout: byte 0 opcode, bytes 1–3 loading
  sequence operations, bytes 4–7 PM Load ID.
- **Shim48 patching caveat:** when the same kernel runs multiple times with
  different inputs, the original `bd_data_ptr[1]`/`bd_data_ptr[2]` values
  must be cached (hash-map keyed by offset), because patching adds to the
  base address (`base + patch + 0x80000000 DDR offset`) and would otherwise
  accumulate across runs.

## 6. Metadata NOTE Sections

| Name | Content | `n_type` | Example |
|---|---|---|---|
| `.note.xrt.uid` | UID string of the ELF | 4 | `00992969-bf04-4985-b2e2-5f49753b65b4` |
| (reserved) | — | 5 | — |
| `.note.xrt.configuration` | Partition configuration (number of columns) | 6 | `3` |
| `.note.xrt.datatype` | Datatypes used by this ELF | 7 | BFLOAT16, INT8, … |

### 6.1 `.note.xrt.datatype` details

- Section header: `sh_type = SHT_NOTE` (7), `sh_flags = 0`, `sh_addr = 0`,
  `sh_addralign = 4`, `sh_entsize = 0`, `sh_link = 0`, `sh_info = 0`.
- NOTE header: `n_namesz = 4`, `n_descsz = 8 + 2 × count` bytes,
  `n_type = 7` (`NT_XRT_DATATYPE`); owner name `"XRT\0"`.
- Descriptor:

  ```c
  typedef struct {
      uint16_t version;
      uint16_t count;
      uint32_t flags;
      /* uint16_t datatypes[count]; */
  } xrt_datatypes_desc_t;
  ```

- Actual datatype enum values are TBD.

## 7. AIE Coredump in ELF

AIE coredumps (full AIE address space content) are packaged as a standard ELF:

- **ELF header differences:** `e_type = 0x04` (`ET_CORE`),
  `EI_ABIVERSION = 0x21` (latest), `e_phnum = 2` (one `PT_NOTE` + one
  `PT_LOAD`), `e_shnum = 0` (no sections). Same `EI_CLASS`/`EI_DATA`/OSABI
  values as above.
- **PT_LOAD:** the raw AIE address-space dump.
  `p_filesz`: AIE2P → 0x300_0000 (48 MB = 6 tiles × 8 cols × 1 MB/tile);
  AIE4 → 0x1B0_0000 (27 MB = (6 tiles × 1 MB + 1 memtile × 3 MB) × 3 cols).
  `p_memsz = p_filesz`.
- **PT_NOTE entries:**
  - `NT_PRPSINFO` (3), name `"CORE\0"` — host process info (Linux
    `elfcore.h` layout); `pr_fname` can carry the name of the executable ELF
    loaded onto the AIE.
  - `NT_AIE_DUMP_HDR` (0x1000, vendor-specific, optional), name
    `"AMDAIE_CORE\0"` — scalable note with coredump timestamp, driver
    version, FW version, device (AIE array) info, key context status.

## 8. Compression

- Compressible sections: `.ctrltext`, `.ctrldata`, `.ctrlpkt`.
- Default algorithm: **zstd level 3** (no streaming, no dictionary).
- Compressed sections set `SHF_COMPRESSED`; the original `SHF_ALLOC` and
  `SHF_EXECINSTR` flags are removed to conform to the gABI.

## 9. Related Items (from the page)

- Debug sections use DWARF (separate spec page).
- Python-based assembler (`ipu_code_decoder.py`, `control_asm_disam.py`) and
  the AIEBU runtime assembler/library generate these ELFs; XRT provides
  `xrt::elf` / `xrt::module` APIs to parse them.
- A WIP proposal unifies ctrlcode and xclbin/PDI into ELF (same ELF in
  different sections, or separate ELFs with dependencies, plus an opcode for
  on-demand PDI loading).
- Tracked under Epic **VITIS-11489**; all core tasks (spec, assembler,
  XRT library, MCDM/Linux drivers, FW support) are marked Done.
