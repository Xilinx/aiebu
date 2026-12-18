// SPDX-License-Identifier: MIT
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef AIEBU_PATCH_TABLE_H_
#define AIEBU_PATCH_TABLE_H_

#include "aiebu/elf.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Internal, permanent relocation table built once while an ELF is parsed.
// It is immutable afterwards and shared read-only by every patch_context.
namespace aiebu::detail {

// Bytes a patch of this schema reads and writes, starting at the site offset.
// Zero for schemas that cannot be patched (uc_dma_remote_ptr, unknown).
size_t
patch_bytes(elf::patch_schema schema);

// Number of 32-bit words a patch of this schema may modify.
inline size_t
patch_words(elf::patch_schema schema)
{
  return patch_bytes(schema) / sizeof(uint32_t);
}

// One location in a buffer where a relocation writes an address, taken from a
// single .rela.dyn entry.
struct patch_site {
  uint64_t offset;          // absolute byte offset within the target buffer
  uint32_t base_bo_offset;  // added to the address for most schemas
  uint32_t mask;            // only meaningful for scalar_32bit
};

// What the base address of the mapped buffer must satisfy so that every
// nonzero-mask scalar_32bit site lands on a 4-byte boundary.
enum class align_rule : uint8_t {
  none,      // no site needs an aligned address
  uniform,   // every such site requires the same (base % 4) == residue
  per_site   // sites disagree; check each one
};

// One resolved relocation: every site that patches one argument in one buffer.
// The schema and buffer type are those of the first relocation seen for the
// key, as in the XRT patcher this replaces.
struct reloc_entry {
  elf::patch_schema schema;
  elf::buf_type     type;
  bool              supported;           // false: patch() must throw
  align_rule        align = align_rule::none;
  uint8_t           residue = 0;         // required (base % 4) for uniform
  uint64_t          max_end_offset = 0;  // max over sites of offset + patch_bytes
  std::vector<patch_site> sites;
};

// All relocations of one ctrl-code group.  The index of an entry in `entries`
// is its reloc_id.
struct group_table {
  using name_map    = std::map<std::string, uint32_t, std::less<>>;
  using section_map = std::map<std::string, name_map, std::less<>>;

  std::vector<reloc_entry> entries;

  // Indexed by buf_type, then section_id, then argument name.  section_id is
  // empty except for ctrlpkt buffers, where it names the section.
  std::array<section_map, static_cast<size_t>(elf::buf_type::buf_type_count)> by_type;

  // Resolve an argument by name, falling back to its positional index.
  std::optional<uint32_t>
  find(std::string_view name, std::optional<uint32_t> index,
       elf::buf_type type, std::string_view section_id) const;
};

// Every relocation of an ELF, grouped by ctrl-code id.  Filled once by the
// reader while parsing, then only read; patch_context points into it.
class patch_table
{
public:
  // Record one relocation site for (grp_idx, type, section_id, name).
  void
  add(uint32_t grp_idx, elf::buf_type type, std::string_view section_id,
      std::string_view name, elf::patch_schema schema, const patch_site& site);

  // nullptr if the group has no relocations.
  const group_table*
  group(uint32_t grp_idx) const;

private:
  std::map<uint32_t, group_table> m_groups;
};

} // namespace aiebu::detail

#endif // AIEBU_PATCH_TABLE_H_
