// SPDX-License-Identifier: MIT
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef AIEBU_ELF_H_
#define AIEBU_ELF_H_

#include "aiebu/aiebu_elf_constants.h"
#include "aiebu/detail/span.h"
#include "aiebu/aie_datatype.h"

#include <array>
#include <cstdint>
#include <functional>
#include <istream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ELFIO { class elfio; }

namespace aiebu {

class elf_reader;
class patch_context;

namespace detail { class patch_table; }

////////////////////////////////////////////////////////////////
// aiebu::elf - read-side representation of an AIE ELF binary
//
// Owns all parsed ELF data.  All span/reference accessors are
// valid for the lifetime of the elf object.
//
// This class is the canonical owner of AIE ELF knowledge inside
// AIEBU.  xrt::elf_impl delegates to it; direct ELFIO access is
// an implementation detail hidden here.
////////////////////////////////////////////////////////////////
class elf
{
public:
  ////////////////////////////////////////////////////////////////
  // Platform identity
  //
  // Canonical source for AIE OS/ABI values — replaces both
  // xrt::elf::platform and the aiebu::osabi_* constants.
  // Values match ELF e_ident[EI_OSABI].
  ////////////////////////////////////////////////////////////////
  enum class platform : uint8_t {
    aie2p         = aiebu::osabi_aie2p,        // 0x45
    aie2ps_legacy = aiebu::osabi_aie2ps_group, // 0x46 legacy group ELF
    aie2ps        = aiebu::osabi_aie2ps,       // 0x40 
    aie4          = aiebu::osabi_aie4,         // 0x4B
    aie4a         = aiebu::osabi_aie4a,        // 0x56
    aie4z         = aiebu::osabi_aie4z         // 0x69
  };

  ////////////////////////////////////////////////////////////////
  // Relocation types
  //
  // Permanent: aiebu::patch_context and its relocation table use these.
  // (patch_point, below, is the transitional one.)
  ////////////////////////////////////////////////////////////////

  // Identifies which ELF section a relocation targets.
  // Values and names mirror xrt_core::elf_patcher::buf_type.
  enum class buf_type : uint32_t {
    ctrltext        = 0,
    ctrldata        = 1,
    preempt_save    = 2,
    preempt_restore = 3,
    pdi             = 4,
    ctrlpkt_pm      = 5,
    pad             = 6,
    dump            = 7,
    ctrlpkt         = 8,
    buf_type_count  = 9
  };

  // Relocation type encoding — mirrors xrt_core::elf_patcher::symbol_type.
  enum class patch_schema : uint32_t {
    uc_dma_remote_ptr             = 1,
    shim_dma_base_addr            = 2,
    scalar_32bit                  = 3,
    control_packet_48             = 4,
    shim_dma_48                   = 5,
    shim_dma_aie4_base_addr       = 6,
    control_packet_57             = 7,
    address_64                    = 8,
    control_packet_57_aie4        = 9,
    unknown                       = 10,
    pl_ddr_64                     = 11
  };

  // One relocation entry expressed in AIEBU-owned types.
  // TRANSITIONAL: see "Transitional API" below for what is removed with it.
  struct patch_point {
    std::string  arg_name;
    patch_schema schema;
    buf_type     target_buf;
    uint64_t     section_offset;   // absolute offset into the assembled buffer
    uint32_t     base_bo_offset;   // from addend upper bits
    uint32_t     mask;             // only meaningful for scalar_32bit
  };

  ////////////////////////////////////////////////////////////////
  // Kernel metadata
  ////////////////////////////////////////////////////////////////

  struct arg {
    std::string name;
    std::string data_type;   // e.g. "void*", "char*"
    uint32_t    index = 0;
    bool        is_global = false;
  };

  struct kernel {
    std::string              name;
    std::vector<arg>         args;
    std::vector<std::string> instances;
  };

  ////////////////////////////////////////////////////////////////
  // Construction
  ////////////////////////////////////////////////////////////////

  explicit elf(const std::string& filename);
  explicit elf(std::istream& stream);
  elf(const void* data, size_t size);
  explicit elf(std::string_view data);

  ~elf();

  elf(const elf&) = delete;
  elf& operator=(const elf&) = delete;
  elf(elf&&) noexcept;
  elf& operator=(elf&&) noexcept;

  ////////////////////////////////////////////////////////////////
  // Platform / version
  ////////////////////////////////////////////////////////////////

  platform
  get_platform() const;

  uint8_t
  get_os_abi() const;

  // Returns (major, minor): upper nibble = major, lower nibble = minor
  std::pair<uint8_t, uint8_t>
  get_abi_version() const;

  ////////////////////////////////////////////////////////////////
  // Shape queries
  ////////////////////////////////////////////////////////////////

  // True when ELF contains .note.xrt.configuration (can replace xclbin)
  bool
  is_full_elf() const;

  // True when ELF uses .group sections (version-dependent)
  bool
  is_group_elf() const;

  ////////////////////////////////////////////////////////////////
  // Metadata
  ////////////////////////////////////////////////////////////////

  std::array<uint8_t, 16> // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  get_cfg_uuid() const;

  uint32_t
  get_partition_size() const;

  // Returns the AMD AIE datatype enum values recorded in the
  // .note.xrt.datatypes section, sorted in ascending order.
  // Returns an empty vector when the section is absent (ELF has no datatype info).
  std::vector<aie_datatype>
  get_datatypes() const;

  ////////////////////////////////////////////////////////////////
  // Kernel metadata
  ////////////////////////////////////////////////////////////////

  const std::vector<kernel>&
  get_kernels() const;

  ////////////////////////////////////////////////////////////////
  // Section access
  //
  // Returned spans are zero-copy views into memory owned by this
  // elf object.  Do not use after the elf is destroyed.
  ////////////////////////////////////////////////////////////////

  // Named access for sections AIEBU does not model explicitly.
  // Returns empty span when section is not found.
  aiebu::detail::span<const std::byte>
  get_section(std::string_view name) const;

  // Serialise the ELF back to a stream (replaces elfio.save() call sites).
  void
  save(std::ostream& stream) const;

  // Get the underlying ELFIO object.
  // Used internally within aiebu.
  const ELFIO::elfio&
  get_elfio() const;

  ////////////////////////////////////////////////////////////////
  // Group / ctrl-code navigation
  //
  // Low-level scaffolding used by xrt::elf_impl during the
  // transition.  Will be replaced by a higher-level API later.
  ////////////////////////////////////////////////////////////////

  // section index -> group index  (UINT32_MAX = legacy / no group)
  const std::map<uint32_t, uint32_t>&
  get_section_to_group_map() const;

  // group index -> member section indices
  const std::map<uint32_t, std::vector<uint32_t>>&
  get_group_to_sections_map() const;

  // "kernel_name + subkernel_name" -> group index
  const std::map<std::string, uint32_t>&
  get_kernel_name_to_id_map() const;

  // Name of section at given index; empty string if index not found.
  std::string
  get_section_name(uint32_t index) const;

  // Ctrl-code id for a named kernel/subkernel.
  // Accepts "kernel:subkernel" or bare "kernel" (single-instance only).
  // For legacy ELFs (no .group sections) pass an empty string — the single
  // anonymous ctrl-code is stored under "" and maps to UINT32_MAX.
  uint32_t
  get_ctrlcode_id(const std::string& name) const;

  ////////////////////////////////////////////////////////////////
  // Buffer access — size + copy pairs (AIE gen2 / gen2plus)
  //
  // All buffers are exposed as (size, copy) pairs so callers can
  // allocate a destination of the correct size and copy directly
  // from ELFIO-owned memory, with no intermediate heap allocation.
  // Returns 0 / no-op when the ctrl_code_id or symbol is not found.
  ////////////////////////////////////////////////////////////////

  // ---- AIE gen2 (AIE2P) instruction and preemption buffers ----

  size_t get_instr_buf_size(uint32_t ctrl_code_id) const;
  void   copy_instr_buf(uint32_t ctrl_code_id, aiebu::detail::span<std::byte> dest) const;

  size_t get_ctrl_packet_size(uint32_t ctrl_code_id) const;
  void   copy_ctrl_packet(uint32_t ctrl_code_id, aiebu::detail::span<std::byte> dest) const;

  size_t get_preempt_save_size(uint32_t ctrl_code_id) const;
  void   copy_preempt_save(uint32_t ctrl_code_id, aiebu::detail::span<std::byte> dest) const;

  size_t get_preempt_restore_size(uint32_t ctrl_code_id) const;
  void   copy_preempt_restore(uint32_t ctrl_code_id, aiebu::detail::span<std::byte> dest) const;

  // True when at least one ctrl-code group has paired preempt_save/restore sections.
  bool has_preemption() const;

  // True when any .pdi.* section is present in the ELF (drives ERT opcode selection).
  // Based on section presence, not relocation presence — an ELF with a .pdi section
  // always selects ERT_START_NPU_PREEMPT_ELF regardless of relocation count.
  bool has_pdi() const;

  // ---- AIE gen2 PDI / preemption ctrl-pkt buffers ----

  // Set of PDI symbol names that need patching for a given ctrl-code-id.
  // O(1) lookup into the pre-computed m_ctrl_pdi_map.  Returns empty set
  // when the ctrl-code-id has no PDI relocations.
  const std::unordered_set<std::string>&
  get_pdi_symbols(uint32_t ctrl_code_id) const;

  size_t get_pdi_size(const std::string& symbol_name) const;
  void   copy_pdi(const std::string& symbol_name, aiebu::detail::span<std::byte> dest) const;

  // Returns a const reference into the internal dynsym set — no copy, no allocation.
  const std::set<std::string>& get_ctrlpkt_pm_dynsyms() const;

  size_t get_ctrlpkt_pm_buf_size(const std::string& symbol_name) const;
  void   copy_ctrlpkt_pm_buf(const std::string& symbol_name, aiebu::detail::span<std::byte> dest) const;

  // Control scratch-pad memory size derived from dynsym (AIE gen2 only).
  size_t get_ctrl_scratch_pad_mem_size() const;

  // ---- AIE gen2plus (AIE2PS / AIE4) column ctrl-code buffers ----

  // Number of columns (uC indices) for a given ctrl-code-id.
  size_t get_column_count(uint32_t ctrl_code_id) const;

  size_t get_ctrlcode_size(uint32_t ctrl_code_id, uint32_t col) const;
  void   copy_ctrlcode(uint32_t ctrl_code_id, uint32_t col, aiebu::detail::span<std::byte> dest) const;

  // Names of .ctrlpkt sections for a given ctrl-code-id.
  // Prefer for_each_ctrlpkt() when iterating — it avoids heap allocation.
  std::vector<std::string> get_ctrlpkt_section_names(uint32_t ctrl_code_id) const;

  // Iterate ctrlpkt sections for ctrl_code_id without allocating a name vector.
  // Calls f(name, uncompressed_size) for each section in map order.
  // f is invoked inline — no heap allocation for the callback itself.
  void
  for_each_ctrlpkt(uint32_t ctrl_code_id,
                   const std::function<void(const std::string&, size_t)>& f) const;

  size_t get_ctrlpkt_size(uint32_t ctrl_code_id, const std::string& name) const;
  void   copy_ctrlpkt(uint32_t ctrl_code_id, const std::string& name, aiebu::detail::span<std::byte> dest) const;

  size_t get_dump_buf_size(uint32_t ctrl_code_id) const;
  void   copy_dump_buf(uint32_t ctrl_code_id, aiebu::detail::span<std::byte> dest) const;

  ////////////////////////////////////////////////////////////////
  // Transitional API: for XRT versions that still patch for themselves
  //
  // XRT before its move to aiebu::patch_context read the patch points below to
  // build its own patching tables.  Newer XRT patches through patch_context and
  // never calls these.  They exist only to keep older XRT working against this
  // AIEBU, and which of the two ways of patching AIEBU supports is chosen when it
  // is built, by AIEBU_PATCH_CONTEXT (CMakeLists.txt):
  //
  //   off:  the patch points are built and these functions work.  patch_context
  //         is unavailable.  This is how AIEBU behaved before patch_context.
  //   on:   the relocation table behind patch_context is built, and the patch
  //         points are not.  get_patch_points() throws std::logic_error and
  //         clear_patch_points() does nothing.
  //
  // Remove all of the following together once no supported XRT calls them
  // (Step 2.1d of docs/design/elf-aiebu-migration.md in the XRT repository):
  //
  //   - elf::patch_point                      (this header)
  //   - elf::get_patch_points()               (below)
  //   - elf::clear_patch_points()             (below)
  //   - elf_reader::m_patch_points, make_key() and add_to_patch_points(), and
  //     the two add_to_patch_points() calls in init_patchers()   (elf_reader.cpp)
  //   - the AIEBU_PATCH_CONTEXT CMake option and its #ifdefs (CMakeLists.txt,
  //     src/cpp/CMakeLists.txt, and elf_reader.cpp); the table is then always
  //     built
  //   - tests guarded by #ifndef AIEBU_PATCH_CONTEXT in elf_reader_test.cpp:
  //     test_patch_points(), test_clear_patch_points() and
  //     test_pdi_symbols_crosscheck(), which compares get_pdi_symbols() with the
  //     PDI patch points and needs rewriting, not just removing
  //
  // Not transitional, and kept: elf::buf_type, elf::patch_schema, patch_context
  // and its relocation table (m_patch_table).
  ////////////////////////////////////////////////////////////////

  // Returns all patch points grouped by ctrl-code-id.
  // The key string encodes arg_name + buf_type (see elf_patcher::generate_key_string).
  // Returned by const reference — no copy; valid until clear_patch_points() is called.
  // Throws std::logic_error if AIEBU was built with AIEBU_PATCH_CONTEXT.
  const std::map<uint32_t, std::map<std::string, std::vector<patch_point>>>&
  get_patch_points() const;

  // Release the patch-point map.  Older XRT calls this once it has copied the
  // patch points into its own tables.  Calling get_patch_points() after this
  // returns an empty map.  Does nothing if AIEBU was built with
  // AIEBU_PATCH_CONTEXT, which does not build the map.
  void
  clear_patch_points();

private:
  friend class patch_context;

  // Permanent relocation table backing patch_context; built while parsing when
  // AIEBU is configured with AIEBU_PATCH_CONTEXT (instead of the patch points).
  // Throws std::logic_error if it was not.
  const detail::patch_table&
  patch_table() const;

  std::unique_ptr<elf_reader> m_reader;
};

} // namespace aiebu

#endif // AIEBU_ELF_H_
