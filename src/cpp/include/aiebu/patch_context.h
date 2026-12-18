// SPDX-License-Identifier: MIT
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef AIEBU_PATCH_CONTEXT_H_
#define AIEBU_PATCH_CONTEXT_H_

#include "aiebu/elf.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aiebu {

// Internal patch-table types, declared here only so the public API can refer
// to them; their definitions are private to AIEBU.
namespace detail {
struct reloc_entry;
struct group_table;
} // namespace detail

// Stable, dense identifier of one resolved relocation within a patch_context's
// group: 0 <= id < expected_patch_count().  Valid for the life of the elf.
enum class reloc_id : uint32_t {};

// A byte range of the patched buffer that was written and must be synced to
// the device.
struct patch_range {
  uint64_t offset;
  uint32_t size;
};

// Forward-iterable view of the ranges written by one patch() call.  Ranges
// are computed from the relocation's site records while iterating; nothing is
// stored per call.  The view stays valid as long as the aiebu::elf lives.
class patch_range_view
{
public:
  // Walks the sites of one relocation, skipping those that write nothing,
  // and yields each site's sync range by value.
  class iterator
  {
  public:
    patch_range operator*() const;
    iterator& operator++();
    bool operator==(const iterator& rhs) const;
    bool operator!=(const iterator& rhs) const { return !(*this == rhs); }

  private:
    friend class patch_range_view;
    iterator(const detail::reloc_entry* entry, size_t index);
    void skip_unwritten();

    const detail::reloc_entry* m_entry;
    size_t m_index;
  };

  patch_range_view() = default;

  iterator begin() const;
  iterator end() const;
  bool empty() const;  // true when no site wrote anything (zero-mask scalar_32bit)

private:
  friend class patch_context;
  explicit patch_range_view(const detail::reloc_entry* entry) : m_entry(entry) {}

  const detail::reloc_entry* m_entry = nullptr;
};

// What patch() returns: the byte ranges the caller must sync to the device.
struct patch_result {
  patch_range_view ranges;
};

////////////////////////////////////////////////////////////////
// patch_context - applies kernel argument addresses to a patched buffer
//
// One instance per run.  It holds a pointer into the elf's immutable patch
// table plus the per-run state needed to re-patch an argument: the original
// descriptor words, cached the first time an argument is patched.  The
// instance is not thread safe; concurrent runs use separate instances.
//
// AIEBU never touches xrt::bo.  The caller maps the buffer, passes a raw
// pointer and size, and syncs the ranges that patch() reports.
////////////////////////////////////////////////////////////////
class patch_context
{
public:
  // O(1).  Succeeds when the group has no relocations; find() then always
  // returns nullopt and expected_patch_count() is 0.  Throws std::logic_error
  // if AIEBU was built without AIEBU_PATCH_CONTEXT, since no relocation table
  // exists then.
  //
  // ddr_bias is added to the address by the schemas that need it
  // (shim_dma_48, control_packet_48, shim_dma_aie4_base_addr,
  // control_packet_57_aie4).  Callers pass the platform's DDR offset;
  // patch() takes the address unchanged.
  patch_context(const elf& e, uint32_t grp_idx, uint64_t ddr_bias = 0);

  // Used by the constructor above; also lets tests supply a hand-built group.
  patch_context(const detail::group_table* group, uint64_t ddr_bias);

  ~patch_context();
  patch_context(const patch_context&) = delete;
  patch_context& operator=(const patch_context&) = delete;
  patch_context(patch_context&&) noexcept;
  patch_context& operator=(patch_context&&) noexcept;

  // Metadata-only lookup; touches no buffer.
  //
  // arg_name:   argument name from the ELF .dynsym table.
  // arg_index:  positional fallback tried when arg_name is not found;
  //             nullopt skips the fallback.
  // type:       the buffer the relocation targets.
  // section_id: names the ctrlpkt section the relocation belongs to (the
  //             section name without its trailing group index, e.g.
  //             ".ctrlpkt-57").  Empty for every other buffer type.
  std::optional<reloc_id>
  find(std::string_view arg_name, std::optional<uint32_t> arg_index,
       elf::buf_type type, std::string_view section_id = {}) const;

  // Write addr at every site of id.  id must come from this context's find().
  //
  // is_arg:  true  - a kernel argument; the original descriptor words are
  //                  cached on first use and restored before each re-patch.
  //          false - an internal address patched once and never changed; no
  //                  cache is kept.
  //
  // All sites are validated before any is written, so a failure leaves buf
  // untouched.  Throws std::out_of_range if buf_size cannot hold every site,
  // std::runtime_error if the schema cannot be patched or a nonzero-mask
  // scalar_32bit site would be misaligned at buf's address.
  patch_result
  patch(reloc_id id, uint8_t* buf, size_t buf_size, uint64_t addr,
        bool is_arg = true);

  uint32_t
  expected_patch_count() const;

  // Stateless find-and-write for callers without a long-lived context.
  // Returns nullopt when neither arg_name nor arg_index resolves, or the
  // group has no relocations.  Throws as patch() does.
  static std::optional<patch_result>
  patch_raw(uint8_t* buf, size_t buf_size, const elf& e, uint32_t grp_idx,
            std::string_view arg_name, std::optional<uint32_t> arg_index,
            uint64_t addr, elf::buf_type type, uint64_t ddr_bias = 0);

  // Same, for a hand-built group (used by tests); a null group has no
  // relocations.
  static std::optional<patch_result>
  patch_raw(uint8_t* buf, size_t buf_size, const detail::group_table* group,
            std::string_view arg_name, std::optional<uint32_t> arg_index,
            uint64_t addr, elf::buf_type type, uint64_t ddr_bias = 0);

private:
  const detail::group_table* m_group;
  uint64_t m_ddr_bias;
  std::unordered_map<uint32_t, std::vector<uint32_t>> m_bd_cache;
};

} // namespace aiebu

#endif // AIEBU_PATCH_CONTEXT_H_
