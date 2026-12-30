// SPDX-License-Identifier: MIT
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#include "aiebu/patch_context.h"
#include "patch_table.h"

#include <cstring>
#include <stdexcept>

namespace aiebu {

namespace {

using detail::align_rule;
using detail::patch_site;
using detail::reloc_entry;
using schema = elf::patch_schema;

// Word access to a descriptor that may not be 4-byte aligned.
class bd_words
{
  uint8_t* m_base;

public:
  explicit bd_words(uint8_t* base)
    : m_base(base)
  {}

  uint32_t
  get(size_t i) const
  {
    uint32_t v = 0;
    std::memcpy(&v, m_base + i * sizeof(v), sizeof(v));
    return v;
  }

  void
  set(size_t i, uint32_t v)
  {
    std::memcpy(m_base + i * sizeof(v), &v, sizeof(v));
  }
};

constexpr uint64_t
low32(uint64_t v)
{
  return v & 0xFFFFFFFFU;  // NOLINT
}

// Descriptor encoders.  `patch` is the value to add to the address already in
// the descriptor, as computed by the caller for each schema.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
void
patch64(bd_words w, uint64_t addr)
{
  w.set(0, static_cast<uint32_t>(low32(addr)));
  w.set(1, static_cast<uint32_t>(addr >> 32));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
}

void
patch32(bd_words w, uint64_t value, uint32_t mask)
{
  // Replace the bits of word 0 selected by mask with those of value.
  w.set(0, (w.get(0) & ~mask) | static_cast<uint32_t>(value & mask));
}

void
patch57(bd_words w, uint64_t patch)
{
  uint64_t base = ((static_cast<uint64_t>(w.get(8)) & 0x1FF) << 48) |  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
                  ((static_cast<uint64_t>(w.get(2)) & 0xFFFF) << 32) |  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
                  w.get(1);
  base += patch;
  w.set(1, static_cast<uint32_t>(low32(base)));
  w.set(2, (w.get(2) & 0xFFFF0000) | static_cast<uint32_t>((base >> 32) & 0xFFFF));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  w.set(8, (w.get(8) & 0xFFFFFE00) | static_cast<uint32_t>((base >> 48) & 0x1FF));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
}

void
patch57_aie4(bd_words w, uint64_t patch)
{
  uint64_t base = ((static_cast<uint64_t>(w.get(0)) & 0x1FFFFFF) << 32) | w.get(1);  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  base += patch;
  w.set(1, static_cast<uint32_t>(low32(base)));
  w.set(0, (w.get(0) & 0xFE000000) | static_cast<uint32_t>((base >> 32) & 0x1FFFFFF));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
}

void
patch_ctrl57(bd_words w, uint64_t patch)
{
  uint64_t base = ((static_cast<uint64_t>(w.get(3)) & 0xFFF) << 32) | w.get(2);  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  base += patch;
  w.set(2, static_cast<uint32_t>(base & 0xFFFFFFFC));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  w.set(3, (w.get(3) & 0xFFFF0000) | static_cast<uint32_t>(base >> 32));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
}

void
patch_ctrl48(bd_words w, uint64_t patch)
{
  patch_ctrl57(w, patch);  // same descriptor layout; only the bias differs
}

void
patch_shim48(bd_words w, uint64_t patch)
{
  uint64_t base = ((static_cast<uint64_t>(w.get(2)) & 0xFFFF) << 32) | w.get(1);  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  base += patch;
  w.set(1, static_cast<uint32_t>(base & 0xFFFFFFFC));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  w.set(2, (w.get(2) & 0xFFFF0000) | static_cast<uint32_t>(base >> 32));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
}

void
patch_ctrl57_aie4(bd_words w, uint64_t patch)
{
  uint64_t base = ((static_cast<uint64_t>(w.get(1)) & 0x1FFFFFF) << 32) | w.get(2);  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  base += patch;
  w.set(2, static_cast<uint32_t>(low32(base)));
  w.set(1, (w.get(1) & 0xFE000000) | static_cast<uint32_t>((base >> 32) & 0x1FFFFFF));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
}

void
patch_pl_ddr64(bd_words w, uint64_t patch)
{
  uint64_t base = (static_cast<uint64_t>(w.get(9)) << 32) | w.get(8);  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  base += patch;
  w.set(8, static_cast<uint32_t>(low32(base)));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  w.set(9, static_cast<uint32_t>(base >> 32));  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
}
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

void
write_site(const reloc_entry& e, const patch_site& s, uint8_t* buf,
           uint64_t addr, uint64_t ddr_bias)
{
  bd_words w{buf + s.offset};
  auto with_base = addr + s.base_bo_offset;

  switch (e.schema) {
  case schema::address_64:
    patch64(w, addr);
    break;
  case schema::scalar_32bit:
    if (s.mask)
      patch32(w, addr, s.mask);
    break;
  case schema::shim_dma_base_addr:
    patch57(w, with_base);
    break;
  case schema::shim_dma_aie4_base_addr:
    patch57_aie4(w, with_base + ddr_bias);
    break;
  case schema::control_packet_57:
    patch_ctrl57(w, with_base);
    break;
  case schema::control_packet_48:
    patch_ctrl48(w, with_base + ddr_bias);
    break;
  case schema::shim_dma_48:
    patch_shim48(w, with_base + ddr_bias);
    break;
  case schema::control_packet_57_aie4:
    patch_ctrl57_aie4(w, with_base + ddr_bias);
    break;
  case schema::pl_ddr_64:
    patch_pl_ddr64(w, with_base);
    break;
  default:
    throw std::runtime_error("patch: unsupported patch schema");
  }
}

void
check_alignment(const reloc_entry& e, const uint8_t* buf)
{
  auto base = reinterpret_cast<uintptr_t>(buf);
  switch (e.align) {
  case align_rule::none:
    return;
  case align_rule::uniform:
    if ((base & 3) != e.residue)
      throw std::runtime_error("address is not 4 byte aligned for patch32");

    return;
  case align_rule::per_site:
    for (const auto& s : e.sites)
      if (s.mask && ((base + s.offset) & 3) != 0)
        throw std::runtime_error("address is not 4 byte aligned for patch32");

    return;
  }
}

// Everything that can make a write fail is checked here, before any byte of
// buf changes.
void
check_writable(const reloc_entry& e, const uint8_t* buf, size_t buf_size)
{
  if (!e.supported)
    throw std::runtime_error("patch: unsupported patch schema");

  if (e.max_end_offset > buf_size)
    throw std::out_of_range("ELF patch offset exceeds buffer");

  check_alignment(e, buf);
}

void
write_sites(const reloc_entry& e, uint8_t* buf, uint64_t addr, uint64_t ddr_bias)
{
  for (const auto& s : e.sites)
    write_site(e, s, buf, addr, ddr_bias);
}

// Write every site of an argument that may be patched again.  Each site's
// original descriptor words are saved just before its first write and put
// back just before every later one.  This is done one site at a time, not for
// all sites up front, to match the XRT patcher this replaces: when two sites
// overlap, the words saved for the later site include the earlier site's write.
// `saved` must already hold room for every site's words.
void
write_sites_cached(const reloc_entry& e, uint8_t* buf, uint64_t addr, uint64_t ddr_bias,
                   std::vector<uint32_t>& saved, bool first)
{
  auto n = detail::patch_words(e.schema);
  for (size_t i = 0; i < e.sites.size(); ++i) {
    auto* site = buf + e.sites[i].offset;
    auto* words = &saved[i * n];
    if (first)
      std::memcpy(words, site, n * sizeof(uint32_t));
    else
      std::memcpy(site, words, n * sizeof(uint32_t));

    write_site(e, e.sites[i], buf, addr, ddr_bias);
  }
}

// pl_ddr_64 only needs words [8],[9] of its window synced.
patch_range
range_of(const reloc_entry& e, const patch_site& s)
{
  if (e.schema == schema::pl_ddr_64)
    return {s.offset + 8 * sizeof(uint32_t), 2 * sizeof(uint32_t)};  // NOLINT(cppcoreguidelines-avoid-magic-numbers)

  return {s.offset, static_cast<uint32_t>(detail::patch_bytes(e.schema))};
}

bool
writes_anything(const reloc_entry& e, const patch_site& s)
{
  return e.schema != schema::scalar_32bit || s.mask != 0;
}

} // namespace

////////////////////////////////////////////////////////////////
// patch_range_view
////////////////////////////////////////////////////////////////

patch_range_view::iterator::
iterator(const detail::reloc_entry* entry, size_t index)
  : m_entry(entry)
  , m_index(index)
{
  skip_unwritten();
}

void
patch_range_view::iterator::
skip_unwritten()
{
  if (!m_entry)
    return;

  while (m_index < m_entry->sites.size() &&
         !writes_anything(*m_entry, m_entry->sites[m_index]))
    ++m_index;
}

patch_range
patch_range_view::iterator::
operator*() const
{
  return range_of(*m_entry, m_entry->sites[m_index]);
}

patch_range_view::iterator&
patch_range_view::iterator::
operator++()
{
  ++m_index;
  skip_unwritten();
  return *this;
}

bool
patch_range_view::iterator::
operator==(const iterator& rhs) const
{
  return m_entry == rhs.m_entry && m_index == rhs.m_index;
}

patch_range_view::iterator
patch_range_view::
begin() const
{
  return iterator{m_entry, 0};
}

patch_range_view::iterator
patch_range_view::
end() const
{
  return iterator{m_entry, m_entry ? m_entry->sites.size() : 0};
}

bool
patch_range_view::
empty() const
{
  return begin() == end();
}

////////////////////////////////////////////////////////////////
// patch_context
////////////////////////////////////////////////////////////////

// MSVC's whole-program optimizer (/GL + LTCG) misreports an unreachable-code
// warning (C4702) somewhere in the inlined chain from this constructor through
// patch_table::group() -- only for some link-time call graphs (e.g. elf_reader
// tests), not others (e.g. patch_context tests) that compile this same
// function unchanged.  Rewriting this constructor (delegating vs. direct
// member-init) only relocates the misattributed warning, confirming it is not
// a real code path; suppress it rather than chase the optimizer's diagnostic.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4702)
#endif
patch_context::
patch_context(const elf& e, uint32_t grp_idx, uint64_t ddr_bias)
  : patch_context(e.patch_table().group(grp_idx), ddr_bias)
{}
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

patch_context::
patch_context(const detail::group_table* group, uint64_t ddr_bias)
  : m_group(group)
  , m_ddr_bias(ddr_bias)
{}

patch_context::~patch_context() = default;
patch_context::patch_context(patch_context&&) noexcept = default;
patch_context& patch_context::operator=(patch_context&&) noexcept = default;

uint32_t
patch_context::
expected_patch_count() const
{
  return m_group ? static_cast<uint32_t>(m_group->entries.size()) : 0;
}

std::optional<reloc_id>
patch_context::
find(std::string_view arg_name, std::optional<uint32_t> arg_index,
     elf::buf_type type, std::string_view section_id) const
{
  if (!m_group)
    return std::nullopt;

  auto idx = m_group->find(arg_name, arg_index, type, section_id);
  if (!idx)
    return std::nullopt;

  return static_cast<reloc_id>(*idx);
}

patch_result
patch_context::
patch(reloc_id id, uint8_t* buf, size_t buf_size, uint64_t addr, bool is_arg)
{
  auto idx = static_cast<uint32_t>(id);
  if (idx >= expected_patch_count())
    throw std::out_of_range("patch: reloc_id does not belong to this context");

  const auto& e = m_group->entries[idx];
  check_writable(e, buf, buf_size);

  // An argument can be patched again with a new address, so its original
  // descriptor words are kept and restored (see write_sites_cached).  Internal
  // addresses are patched once and need no such copy.
  if (is_arg) {
    auto it = m_bd_cache.find(idx);
    auto first = it == m_bd_cache.end();
    // Size the cache before it is inserted, so a failed allocation cannot leave
    // an empty entry that a retry would take for a saved copy.
    if (first)
      it = m_bd_cache.emplace(idx, std::vector<uint32_t>(
          e.sites.size() * detail::patch_words(e.schema))).first;

    write_sites_cached(e, buf, addr, m_ddr_bias, it->second, first);
  }
  else {
    write_sites(e, buf, addr, m_ddr_bias);
  }

  return patch_result{patch_range_view{&e}};
}

std::optional<patch_result>
patch_context::
patch_raw(uint8_t* buf, size_t buf_size, const elf& e, uint32_t grp_idx,
          std::string_view arg_name, std::optional<uint32_t> arg_index,
          uint64_t addr, elf::buf_type type, uint64_t ddr_bias)
{
  return patch_raw(buf, buf_size, e.patch_table().group(grp_idx), arg_name, arg_index,
                   addr, type, ddr_bias);
}

std::optional<patch_result>
patch_context::
patch_raw(uint8_t* buf, size_t buf_size, const detail::group_table* group,
          std::string_view arg_name, std::optional<uint32_t> arg_index,
          uint64_t addr, elf::buf_type type, uint64_t ddr_bias)
{
  if (!group)
    return std::nullopt;

  auto idx = group->find(arg_name, arg_index, type, {});
  if (!idx)
    return std::nullopt;

  const auto& entry = group->entries[*idx];
  check_writable(entry, buf, buf_size);
  write_sites(entry, buf, addr, ddr_bias);
  return patch_result{patch_range_view{&entry}};
}

} // namespace aiebu
