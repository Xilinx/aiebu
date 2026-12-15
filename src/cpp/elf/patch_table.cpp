// SPDX-License-Identifier: MIT
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#include "patch_table.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>

namespace aiebu::detail {

namespace {

constexpr size_t
words(size_t n)
{
  return n * sizeof(uint32_t);
}

size_t
bounds_check_index(elf::buf_type type)
{
  auto idx = static_cast<size_t>(type);
  if (idx >= static_cast<size_t>(elf::buf_type::buf_type_count))
    throw std::runtime_error("patch_table: invalid buffer type");

  return idx;
}

reloc_entry
make_entry(elf::patch_schema schema, elf::buf_type type)
{
  reloc_entry e{};
  e.schema = schema;
  e.type = type;
  e.supported = patch_bytes(schema) != 0;
  return e;
}

// A nonzero-mask scalar_32bit site is written through a 32-bit store at
// (buffer base + offset), which must be 4-byte aligned.  That holds when
// (base % 4) equals (-offset) % 4, so record that residue and whether every
// such site agrees on it.  Checking base and offset separately would reject
// valid combinations, e.g. base % 4 == 1 with offset % 4 == 3.
void
note_alignment(reloc_entry& e, const patch_site& site)
{
  if (e.schema != elf::patch_schema::scalar_32bit || !site.mask)
    return;

  auto residue = static_cast<uint8_t>((4 - (site.offset & 3)) & 3);
  if (e.align == align_rule::none) {
    e.align = align_rule::uniform;
    e.residue = residue;
  }
  else if (e.align == align_rule::uniform && e.residue != residue) {
    e.align = align_rule::per_site;
  }
}

void
add_site(reloc_entry& e, const patch_site& site)
{
  auto bytes = patch_bytes(e.schema);
  if (site.offset > std::numeric_limits<uint64_t>::max() - bytes)
    throw std::runtime_error("patch_table: relocation offset overflow");

  e.max_end_offset = std::max<uint64_t>(e.max_end_offset, site.offset + bytes);
  note_alignment(e, site);
  e.sites.push_back(site);
}

uint32_t
entry_for(group_table& grp, elf::buf_type type, std::string_view section_id,
          std::string_view name, elf::patch_schema schema)
{
  auto& sections = grp.by_type[bounds_check_index(type)];
  auto sit = sections.find(section_id);
  if (sit == sections.end())
    sit = sections.emplace(std::string(section_id), group_table::name_map{}).first;

  auto& names = sit->second;
  auto nit = names.find(name);
  if (nit != names.end())
    return nit->second;

  auto id = static_cast<uint32_t>(grp.entries.size());
  grp.entries.push_back(make_entry(schema, type));
  names.emplace(std::string(name), id);
  return id;
}

} // namespace

size_t
patch_bytes(elf::patch_schema schema)
{
  switch (schema) {
  case elf::patch_schema::address_64:
    return words(2);   // words [0],[1]
  case elf::patch_schema::scalar_32bit:
    return words(1);   // word [0]
  case elf::patch_schema::shim_dma_base_addr:
    return words(9);   // words [1],[2],[8]; buffer must cover [0..8]  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  case elf::patch_schema::shim_dma_aie4_base_addr:
    return words(2);   // words [0],[1]
  case elf::patch_schema::control_packet_57:
  case elf::patch_schema::control_packet_48:
    return words(4);   // words [2],[3]; buffer must cover [0..3]
  case elf::patch_schema::shim_dma_48:
  case elf::patch_schema::control_packet_57_aie4:
    return words(3);   // words [1],[2]; buffer must cover [0..2]
  case elf::patch_schema::pl_ddr_64:
    return words(10);  // words [8],[9]; buffer must cover [0..9]  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  default:
    // uc_dma_remote_ptr and unknown have no write function.  Such ELFs still
    // load; patching one of these relocations is what fails.
    return 0;
  }
}

std::optional<uint32_t>
group_table::
find(std::string_view name, std::optional<uint32_t> index,
     elf::buf_type type, std::string_view section_id) const
{
  auto tidx = static_cast<size_t>(type);
  if (tidx >= by_type.size())
    return std::nullopt;

  const auto& sections = by_type[tidx];
  auto sit = sections.find(section_id);
  if (sit == sections.end())
    return std::nullopt;

  const auto& names = sit->second;
  if (auto nit = names.find(name); nit != names.end())
    return nit->second;

  if (!index)
    return std::nullopt;

  char digits[16];  // NOLINT: enough for any uint32_t
  auto res = std::to_chars(digits, digits + sizeof(digits), *index);
  auto iit = names.find(std::string_view(digits, static_cast<size_t>(res.ptr - digits)));
  if (iit == names.end())
    return std::nullopt;

  return iit->second;
}

void
patch_table::
add(uint32_t grp_idx, elf::buf_type type, std::string_view section_id,
    std::string_view name, elf::patch_schema schema, const patch_site& site)
{
  auto& grp = m_groups[grp_idx];
  auto id = entry_for(grp, type, section_id, name, schema);
  add_site(grp.entries[id], site);
}

const group_table*
patch_table::
group(uint32_t grp_idx) const
{
  auto it = m_groups.find(grp_idx);
  return it == m_groups.end() ? nullptr : &it->second;
}

} // namespace aiebu::detail
