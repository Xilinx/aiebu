// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Advanced Micro Devices, Inc. All rights reserved.

#ifndef AIEBU_DEBUG_H_
#define AIEBU_DEBUG_H_

#include <cstdint>
#include <memory>
#include <string>

/**
 * Please note that aiebu_debug.h file is _not_ part of aiebu public API. This
 * file is for private consumption by XRT which uses aiebu as a submodule and
 * statically links it. ELFIO is only forward declared here; consumers do not
 * need the ELFIO headers.
 */

namespace ELFIO {
class elfio;
}

namespace aiebu {

// Forward declarations — consumers of this header do not need the full types.
class dwarf_reader;
class elf;

/**
 * @struct opcode_information
 * @brief Decoded opcode result returned by AIEDebug::get_opcode_information().
 *
 * Populated from the .dump section when present (provides source file and line),
 * or from an ISA binary walk as a fallback (provides argument values).
 * Check the `found` field before using other members.
 */
struct opcode_information {
  bool        found       = false;  // true if the opcode was successfully decoded
  std::string opcode_name;          // e.g. "MASK_POLL_32"
  std::string args_str;             // argument values as a formatted string.
                                    // Dump path: lowercased source text (e.g. "0x1400fdfc, 0x1, 0x1").
                                    // ISA walk path: tile/actor args as symbolic names (e.g. "TILE_2_1");
                                    // address args as lowercase hex; small integer args as decimal.
  uint64_t    opcode_size = 0;      // instruction size in bytes; 0 if unknown
  uint64_t    page_offset = 0;      // absolute byte offset within the section (dump path)
  uint32_t    line        = 0;      // source line number; 0 if unknown
  std::string source_file;          // source file path; empty if unknown
  std::string diag_info;            // diagnostic detail on decode failure. This field contains a human-readable
                                    // explanation: which section was searched, offset within page header and why
                                    // the decode failed (section not found, offset out of range, unrecognised
                                    // opcode byte, or a malformed .dump JSON)
};

/**
 * @class AIEDebug
 * @brief Decodes opcode information from AIE2PS / AIE4 (AIE4A, AIE4Z) ELF binaries.
 *
 * Binds to a pre-parsed ELFIO object and exposes opcode decode operations.
 *
 * Construct once per ELF, then call get_opcode_information() with the
 * firmware-reported (uc_idx, page_idx, offset) triple.
 */
class AIEDebug {
public:
  /**
   * Construct an AIEDebug bound to the given ELF.
   * The ELFIO object must outlive this AIEDebug instance.
   */
  explicit AIEDebug(const ELFIO::elfio& elf);

  /**
   * Construct an AIEDebug from an aiebu::elf.
   * Delegates to the ELFIO constructor via elf.get_elfio().
   * The elf object must outlive this AIEDebug instance.
   */
  explicit AIEDebug(const elf& elf);

  /**
   * Internal constructor — not part of the external API.
   * Borrows an already-parsed dwarf_reader, avoiding a second ELF scan.
   * shared_dwarf may be null (treated as no DWARF available); when non-null
   * the caller must ensure it outlives this AIEDebug instance.
   * Used by dtrace utilities (build_debug_map) and trace_probe.
   */
  AIEDebug(const ELFIO::elfio& elf, const dwarf_reader* shared_dwarf);

  ~AIEDebug();  // defined in .cpp where decode_cache is complete

  /**
   * get_opcode_information() - Decode the opcode at a firmware-reported location.
   *
   * Prefers the .dump section (richer output: source file, line number) and falls
   * back to an ISA binary walk when no dump section is present.
   *
   * For multi-instance (group) ELFs the kernel_name selects the correct instance
   * by locating its .group.N section via the ELF symbol table; the N suffix is
   * then used to find the matching .dump.N and .ctrltext sections.
   *
   * @param kernel_name  Kernel/instance identifier in "kernel:instance" format
   *                     (e.g. "DPU:dpu0"). Pass an empty string for
   *                     single-instance ELFs that have no .group sections.
   * @param uc_idx       Microcontroller index reported by firmware at timeout.
   * @param page_idx     Page index reported by firmware at timeout.
   * @param offset       Byte offset within the page reported by firmware at timeout.
   * @return             Populated opcode_information; check `found` before use.
   */
  opcode_information get_opcode_information(const std::string& kernel_name,
                                             uint32_t uc_idx,
                                             uint32_t page_idx,
                                             uint32_t offset) const;

  /**
   * resolve_group_name_id() - Resolve a "kernel:instance" identifier to its
   * COMDAT group index N (the numeric suffix of the ".group.N" ELF section).
   *
   * Returned value is intended to be passed to format_operation() for
   * efficient batch decoding without repeated symbol-table scans.
   * Returns UINT32_MAX if the instance is not found or the ELF has no groups.
   */
  uint32_t resolve_group_name_id(const std::string& kernel_name) const;

  /**
   * format_operation() - Decode the instruction at (uc_idx, page_idx, offset)
   * and return a formatted "opcode_name args" string suitable for probe output.
   *
   * name_id must come from resolve_group_name_id().  Returns an empty string
   * when the instruction cannot be decoded (section not found, bad offset, etc.).
   * Opcode name and args are both lowercased to match the .dump path format.
   *
   * Use this in combination with resolve_group_name_id() when decoding many
   * addresses for the same instance — avoids repeating the symbol-table scan.
   */
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) — name_id/uc_idx/page_idx/offset are semantically distinct
  std::string format_operation(uint32_t name_id, uint32_t uc_idx,
                                uint32_t page_idx, uint32_t offset) const;

private:
  const ELFIO::elfio& m_elf;              // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  std::unique_ptr<dwarf_reader> m_dwarf;  // Non-null when this instance owns the DWARF reader.
  const dwarf_reader* m_dwarf_ref = nullptr; // Non-owning borrow; set by shared_dwarf constructor.
                                             // Caller must ensure the reader outlives this instance.

  /// Return whichever DWARF reader is available — owned or borrowed.
  const dwarf_reader* get_dwarf() const noexcept
  {
    return m_dwarf ? m_dwarf.get() : m_dwarf_ref;
  }

  // Opaque cache for ISA map pointer and disassembler state.
  // mutable: state is reset and reused across const decode_opcode() calls.
  struct decode_cache;
  mutable std::unique_ptr<decode_cache> m_cache; // NOLINT(cppcoreguidelines-avoid-mutable-member-variables)

  std::string get_dump_json_from_elf(uint32_t name_id) const;

  // Decode the instruction at (uc_idx, page_idx, offset).
  // Always populates result.found, opcode_name, args_str, opcode_size.
  // Also populates result.source_file and result.line via find_row(kernel_name)
  // when kernel_name is provided — required by get_opcode_information() for health
  // reporting.
  // format_operation() omits kernel_name (uses the default) because
  // it only needs the opcode string; skipping find_row avoids a redundant O(N) scan
  opcode_information decode_opcode(uint32_t uc_idx, uint32_t page_idx,
                                    uint32_t offset, uint32_t name_id,
                                    const std::string& kernel_name = {}) const;
};

} // namespace aiebu

#endif // AIEBU_DEBUG_H_
