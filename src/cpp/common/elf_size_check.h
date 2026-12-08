// SPDX-License-Identifier: MIT
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.
#ifndef AIEBU_COMMON_ELF_SIZE_CHECK_H_
#define AIEBU_COMMON_ELF_SIZE_CHECK_H_

#include "aiebu/aiebu_error.h"
#include "elfio/elfio.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>

namespace aiebu {

// ELF32 stores every file offset (e_phoff, e_shoff, p_offset, sh_offset) and
// size (p_filesz, sh_size) in 32 bits.  ELFIO does its arithmetic in 64 bits
// and narrows silently when it stores the result, so an oversized ELF32 image
// is written out corrupt instead of failing.  The two checks below turn that
// into an error.  Both do nothing for ELF64.
constexpr uint64_t elf32_size_limit = std::numeric_limits<uint32_t>::max();

// Call before appending `extra` bytes to `sec`, whether directly or through an
// ELFIO symbol / relocation / note / string accessor.
//
// Checking afterwards cannot work: ELFIO::section::set_size() narrows to the
// 32-bit sh_size, so a section grown past 4GB reads back a small get_size()
// and the next append lands inside the existing data.  Checking every append
// keeps get_size() exact, which this function and check_elf32_size() rely on.
inline void
check_elf32_section_growth(const ELFIO::elfio& elf, const ELFIO::section& sec, uint64_t extra)
{
  if (elf.get_class() != ELFIO::ELFCLASS32)
    return;

  const uint64_t size = sec.get_size();   // at most elf32_size_limit: sh_size is 32-bit
  if (extra > elf32_size_limit - size) {
    throw error(error::error_code::invalid_asm,
                "Section '" + sec.get_name() + "' cannot grow by " + std::to_string(extra)
                + " bytes from " + std::to_string(size)
                + ": it would exceed the 4GB ELF32 section size limit");
  }
}

// Call before serialising `elf`.  Throws if the image ELFIO::save() would write
// does not fit in ELF32.
//
// The size is estimated from the layout rules ELFIO::save() applies:
//   ELF header + program header table
//   + file-backed section data (SHT_NOBITS / SHT_NULL take no file space)
//   + padding: alignment per section and per segment start, and the gaps ELFIO
//     leaves inside a segment so that file offsets follow section addresses
//   + section header table (placed last, 16-byte aligned)
// Padding is counted at its upper bound, so the estimate can exceed the real
// size by a few bytes per section but never falls short of it.
inline void
check_elf32_size(const ELFIO::elfio& elf)
{
  if (elf.get_class() != ELFIO::ELFCLASS32)
    return;

  // sh_addralign / p_align of 0 or 1 means "no alignment".  Otherwise ELFIO
  // moves to the next multiple, which adds at most `alignment - 1` bytes.
  const auto padding = [](uint64_t alignment) -> uint64_t {
    return alignment > 1 ? alignment - 1 : 0;
  };
  const auto file_backed = [](const ELFIO::section& sec) {
    return sec.get_type() != ELFIO::SHT_NOBITS && sec.get_type() != ELFIO::SHT_NULL;
  };

  // ELFIO's layout_section_table() advances the file position by
  // `16 - (pos % 16)` before the section header table: 16 bytes at most (the
  // full 16 when pos is already aligned).
  constexpr uint64_t section_table_padding = 16;

  // Header tables use the entry sizes ELFIO will actually write.
  uint64_t total = elf.get_header_size()
                 + uint64_t(elf.segments.size()) * elf.get_segment_entry_size()
                 + uint64_t(elf.sections.size()) * elf.get_section_entry_size()
                 + section_table_padding;

  for (const auto& seg : elf.segments) {
    // Before a segment's first section ELFIO moves the file position so it is
    // congruent to p_vaddr modulo the segment alignment
    // (layout_segments_and_their_sections()).  ELFIO::save() first raises that
    // alignment to the largest sh_addralign of the segment's sections
    // (calc_segment_alignment()), so use the same value here.
    uint64_t seg_alignment = seg->get_align();

    // Inside a segment a section whose address was set is placed at file offset
    // `sh_addr - p_vaddr` from the segment start (write_segment_data()), so an
    // address gap between two sections becomes padding in the file.  ELFIO does
    // not expose whether the address was set, so the gap is counted whenever
    // the address asks for one.  aiebu writes one section per segment with
    // sh_addr == p_vaddr, which leaves no gap; this covers other layouts.
    uint64_t offset = 0;   // file offset reached inside the segment
    uint64_t gaps = 0;
    for (ELFIO::Elf_Half i = 0; i < seg->get_sections_num(); ++i) {
      const ELFIO::section* sec = elf.sections[seg->get_section_index_at(i)];
      seg_alignment = std::max<uint64_t>(seg_alignment, sec->get_addr_align());
      if (!file_backed(*sec) || sec->get_size() == 0)
        continue;

      if (sec->get_address() >= seg->get_virtual_address()) {
        const uint64_t required = sec->get_address() - seg->get_virtual_address();
        if (required > offset) {
          gaps += required - offset;
          offset = required;
        }
      }
      offset += sec->get_size();
    }

    // One segment's gaps alone can already exceed the limit; capping them keeps
    // the running total from overflowing whatever the segment count.
    total += padding(seg_alignment) + std::min(gaps, elf32_size_limit);
  }

  for (const auto& sec : elf.sections) {
    total += padding(sec->get_addr_align());
    if (file_backed(*sec))
      total += sec->get_size();
  }

  if (total > elf32_size_limit) {
    throw error(error::error_code::invalid_asm,
                "ELF is about " + std::to_string(total) +
                " bytes, which exceeds the 4GB ELF32 limit");
  }
}

}
#endif // AIEBU_COMMON_ELF_SIZE_CHECK_H_
