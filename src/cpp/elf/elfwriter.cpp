// SPDX-License-Identifier: MIT
// Copyright (C) 2024-2025, Advanced Micro Devices, Inc. All rights reserved.

#include "elfwriter.h"
#include "elf_compression.h"
#include "logger.h"
#include "aiebu/aiebu_error.h"
#include "common/vector_ostreambuf.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aiebu {

ELFIO::section*
elf_writer::
add_section_by_name(const std::string& section_name)
{
  if (m_elfio.sections.size() >= max_sections)
    throw error(error::error_code::invalid_asm, "Maximum number of sections reached");
  ELFIO::section* sec = m_elfio.sections.add(section_name);
  m_section_by_name[section_name] = sec;
  return sec;
}

void
elf_writer::
resync_section_name_map()
{
  for (auto& s : m_elfio.sections) {
    const std::string& n = s->get_name();
    if (!n.empty())
      m_section_by_name[n] = s.get();
  }
}

ELFIO::section*
elf_writer::
lookup_section(const std::string& name)
{
  auto it = m_section_by_name.find(name);
  if (it != m_section_by_name.end())
    return it->second;
  ELFIO::section* s = m_elfio.sections[name];
  if (s)
    m_section_by_name.emplace(name, s);
  return s;
}

ELFIO::section*
elf_writer::
add_section(const elf_section& data)
{
  // add section
  ELFIO::section* sec = add_section_by_name(data.get_name());
  sec->set_type(data.get_type());
  sec->set_flags(data.get_flags());
  sec->set_addr_align(data.get_align());
  const std::vector<uint8_t>& buf = data.get_buffer();

  // ELF32 section sizes are 32-bit: fail loudly rather than truncate the data.
  if (m_elfio.get_class() == ELFIO::ELFCLASS32
      && buf.size() > elf32_size_limit)
    throw error(error::error_code::invalid_asm,
                "Section '" + data.get_name() + "' is " + std::to_string(buf.size())
                + " bytes, which exceeds the 4GB ELF32 section size limit");

  if (!buf.empty())
    sec->set_data(reinterpret_cast<const char*>(buf.data()), static_cast<ELFIO::Elf_Xword>(buf.size()));
  sec->set_info( data.get_info() );
  if (!data.get_link().empty())
  {
    const ELFIO::section* lsec = lookup_section(data.get_link());
    sec->set_link(lsec->get_index());
  }
  // set section address
  sec->set_address(data.get_addr());
  return sec;
}

ELFIO::segment*
elf_writer::
add_segment(const elf_segment& data)
{
  // add segment
  ELFIO::segment* seg = m_elfio.segments.add();
  seg->set_type(data.get_type());
  seg->set_virtual_address(data.get_vaddr());
  seg->set_physical_address(data.get_paddr());
  seg->set_flags(data.get_flags());
  seg->set_align(data.get_align());
  if (!data.get_link().empty())
  {
    const ELFIO::section* sec = lookup_section(data.get_link());
    seg->add_section_index(sec->get_index(),
                           sec->get_addr_align());
  }
  return seg;
}

ELFIO::string_section_accessor
elf_writer::
add_dynstr_section()
{
  ELFIO::string_section_accessor stra( dstr_sec );
  return stra;
}

void
elf_writer::
add_dynsym_section(ELFIO::string_section_accessor* stra, std::vector<symbol>& syms, const std::string&index_string)
{
  // Create symbol table writer
  ELFIO::symbol_section_accessor syma( m_elfio, dsym_sec );
  std::unordered_map<std::string, ELFIO::Elf_Word> hash;
  for (auto & sym : syms) {
    std::string key = sym.get_section_name() + index_string + "_" + sym.get_name() + "_" +
                      std::to_string(sym.get_size());
    auto it = hash.find(key);
    if (it == hash.end())
    {
      const ELFIO::section* sec = lookup_section(sym.get_section_name()+ index_string);
      auto index = syma.add_symbol(*stra, sym.get_name().c_str(), 0,
                                   sym.get_size(), ELFIO::STB_GLOBAL, ELFIO::STT_OBJECT,
                                   0, sec->get_index());
      hash.emplace(std::move(key), index);
      sym.set_index(index);
    }
    else
      sym.set_index(it->second);
  }

}

void
elf_writer::
add_reldyn_section(std::vector<symbol>& syms)
{
  // Create relocation table writer
  ELFIO::relocation_section_accessor rela( m_elfio, rel_sec );
  for (auto & sym : syms) {
      rela.add_entry(sym.get_pos(), sym.get_index(), (char)sym.get_schema(), (ELFIO::Elf_Sxword)sym.get_addend());
  }
}

void
elf_writer::
add_dynamic_section()
{
  ELFIO::dynamic_section_accessor dyn(m_elfio, dynamic_sec);
  dyn.add_entry(ELFIO::DT_RELA, rel_sec->get_index());
  dyn.add_entry(ELFIO::DT_RELASZ, rel_sec->get_size());
}

void
elf_writer::
add_note(ELFIO::Elf_Word type, const std::string& name, const std::vector<char>& dec)
{
  ELFIO::section* note_sec = add_section_by_name(name);
  note_sec->set_type( ELFIO::SHT_NOTE );
  note_sec->set_addr_align( 1 );

  ELFIO::note_section_accessor note_writer( m_elfio, note_sec );
  note_writer.add_note( type, "XRT", dec.data(), static_cast<ELFIO::Elf_Word>(dec.size()) );
}

// ELF32 stores every file offset (e_phoff, e_shoff, p_offset, sh_offset) and
// size (p_filesz, sh_size) in 32 bits.  ELFIO lays the file out with 64-bit
// arithmetic and silently truncates when writing the headers, so an image
// larger than 4GB would be emitted as a corrupt ELF.  Reject it up front.
//
// The size is estimated from the same layout rules ELFIO::save() applies:
//   ELF header + program header table
//   + file-backed section data (SHT_NOBITS / SHT_NULL take no file space)
//   + alignment padding (per section, and per segment start)
//   + section header table (placed last, 16-byte aligned)
// Padding is an upper bound, so the estimate may exceed the real size by a few
// bytes per section, never the other way round.
uint64_t
align_padding(uint64_t align)
{
  // sh_addralign / p_align of 0 or 1 means "no alignment".  Clamp so a bogus
  // huge alignment cannot overflow the running total.
  return align > 1 ? std::min(align - 1, elf32_size_limit) : 0;
}

void
check_elf32_size(const ELFIO::elfio& elf)
{
  if (elf.get_class() != ELFIO::ELFCLASS32)
    return;

  // Header tables use the entry sizes ELFIO will actually write.
  // The trailing 16 is an upper bound on the padding ELFIO inserts before the
  // section header table. ELFIO's layout_section_table() advances the file
  // position by `16 - (pos % 16)`, which is at most 16 bytes (the 16 case
  // happens when pos is already 16-byte aligned, so no padding is needed but
  // the formula still adds 16). Bounding it with 16 keeps the estimate safe.
  uint64_t total = elf.get_header_size()
                 + uint64_t(elf.segments.size()) * elf.get_segment_entry_size()
                 + uint64_t(elf.sections.size()) * elf.get_section_entry_size()
                 + 16; //NOLINT

  // Per-segment padding. Before laying out a segment, ELFIO moves the file
  // position forward so it is congruent to the segment's virtual address modulo
  // the segment alignment (see layout_segments_and_their_sections()). That adds
  // fewer than `align` bytes. ELFIO::save() first raises the segment alignment
  // to the largest sh_addralign of its sections (calc_segment_alignment()), so
  // do the same here to get the alignment ELFIO will really use.
  for (const auto& seg : elf.segments) {
    uint64_t seg_align = seg->get_align();
    for (ELFIO::Elf_Half i = 0; i < seg->get_sections_num(); ++i)
      seg_align = std::max<uint64_t>(seg_align,
                    elf.sections[seg->get_section_index_at(i)]->get_addr_align());
    total += align_padding(seg_align);     // padding before the segment's first section
  }

  // Per-section data. Every section that has file contents adds its size plus
  // the padding ELFIO inserts to honour its sh_addralign (a section is placed
  // at the next offset that is a multiple of its alignment, so the padding is
  // at most `align - 1` bytes).
  // A single section larger than 4GB is rejected by name first, so the error
  // points at the culprit instead of only reporting a too-large total. This
  // also catches sections that grew after add_section() validated them
  // (notes, .symtab, .dynsym, ... are filled through ELFIO accessors).
  for (const auto& sec : elf.sections) {
    if (sec->get_type() == ELFIO::SHT_NOBITS || sec->get_type() == ELFIO::SHT_NULL)
      continue;                            // occupies no file space

    const uint64_t size = sec->get_size();
    if (size > elf32_size_limit)
      throw error(error::error_code::invalid_asm,
                  "Section '" + sec->get_name() + "' is " + std::to_string(size) +
                  " bytes, which exceeds the 4GB ELF32 limit");

    total += size + align_padding(sec->get_addr_align());
  }

  if (total > elf32_size_limit)
    throw error(error::error_code::invalid_asm,
                "ELF is about " + std::to_string(total) +
                " bytes, which exceeds the 4GB ELF32 limit");
}

std::vector<char>
elf_writer::
finalize()
{
  add_note(NT_XRT_UID, ".note.xrt.UID", m_uid.calculate());
  log_info() << "UID:" << m_uid.str() << "\n";

  // Must run after the last section has been added (UID note above) and before
  // serialisation / compression: the compressor re-reads the serialised ELF, so
  // it needs valid 32-bit offsets even if the compressed result would be small.
  check_elf32_size(m_elfio);

  return m_compressor->compress(save_elf_to_vector(m_elfio));
}

std::vector<uint32_t>
elf_writer::
add_text_data_section(const std::vector<std::shared_ptr<writer>>& mwriter, std::vector<symbol>& syms, const std::string& index_string)
{
  std::vector<uint32_t> section_index_list;
  for (const auto& element : mwriter)
  {
    auto buffer = std::dynamic_pointer_cast<section_writer>(element);
    if (buffer->get_data().size() == 0)
      continue;

    // DWARF .debug_* sections: no SHF_ALLOC, no PT_LOAD, no UID contribution.
    // Section names must be exactly ".debug_info", ".debug_line", etc. — no
    // group-ELF suffix — so that GNU Binutils and llvm tools recognise them.
    if (buffer->get_type() == code_section::debug) {
      elf_section dbg_sec;
      dbg_sec.set_name(buffer->get_name());
      dbg_sec.set_type(ELFIO::SHT_PROGBITS);
      dbg_sec.set_flags(0);   // no SHF_ALLOC
      dbg_sec.set_align(1);
      dbg_sec.set_link("");
      dbg_sec.set_info(0);
      dbg_sec.set_addr(0);
      dbg_sec.set_buffer(buffer->take_data_for_emit());
      section_index_list.push_back(add_section(dbg_sec)->get_index());
      // No PT_LOAD segment and no UID update for DWARF sections
      continue;
    }

    // Size must be captured before take_data_for_emit() clears the writer buffer;
    // prev_seg_size drives the next section's virtual address via get_virtual_addr().
    const uint64_t emit_size = buffer->get_data().size();

    m_uid.update(buffer->get_data());
    elf_section sec_data;
    sec_data.set_name(buffer->get_name()+index_string);
    sec_data.set_link("");
    sec_data.set_info(0);
    if (buffer->get_type() == code_section::custom)
      sec_data.set_type(SHT_CUSTOM_SECTION);
    else
      sec_data.set_type(ELFIO::SHT_PROGBITS);

    if (buffer->get_type() == code_section::text)
      sec_data.set_flags(ELFIO::SHF_ALLOC | ELFIO::SHF_EXECINSTR);
    else
      sec_data.set_flags(ELFIO::SHF_ALLOC | ELFIO::SHF_WRITE);
    sec_data.set_align(align);
    sec_data.set_buffer(buffer->take_data_for_emit());
    // set section address equal to segment virtual address as segment:section has 1:1 mapping
    cur_addr = get_virtual_addr(prev_virtual_addr, prev_seg_size);
    sec_data.set_addr(cur_addr);

    elf_segment seg_data;
    seg_data.set_type(ELFIO::PT_LOAD);
    if (buffer->get_type() == code_section::text)
      seg_data.set_flags(ELFIO::PF_X | ELFIO::PF_R);
    else
      seg_data.set_flags(ELFIO::PF_W | ELFIO::PF_R);
    // set segment virtual address
    seg_data.set_vaddr(cur_addr);
    seg_data.set_paddr(0x0);
    seg_data.set_link(buffer->get_name()+index_string);
    seg_data.set_align(text_align);

    section_index_list.push_back(add_section(sec_data)->get_index());
    add_segment(seg_data);
    if (buffer->hassymbols())
    {
      auto lsyms = buffer->get_symbols();
      syms.insert(syms.end(), lsyms.begin(), lsyms.end());
    }

    // Update for next iteration
    prev_virtual_addr = cur_addr;
    prev_seg_size = emit_size;
  }
  return section_index_list;
}

void
elf_writer::
init_symtab()
{
  str_sec = add_section_by_name(".strtab");
  str_sec->set_type(ELFIO::SHT_STRTAB);
  str_sec->set_entry_size(0);
  sym_sec = add_section_by_name(".symtab");
  sym_sec->set_type(ELFIO::SHT_SYMTAB);
  sym_sec->set_info(1);
  sym_sec->set_addr_align(0x4);
  sym_sec->set_entry_size(m_elfio.get_default_entry_size(ELFIO::SHT_SYMTAB));
  sym_sec->set_link(str_sec->get_index());
}

ELFIO::Elf_Word
elf_writer::
add_symtab(const std::string& name)
{
  ELFIO::string_section_accessor stra(str_sec);
  // Create symbol table writer
  ELFIO::symbol_section_accessor syma( m_elfio, sym_sec );
  // Another way to add symbol
  return syma.add_symbol( stra, name.c_str(), 0x00000000, 0, ELFIO::STB_WEAK, ELFIO::STT_FUNC, 0,
                   ELFIO::SHN_UNDEF );
}

ELFIO::Elf_Word
elf_writer::
add_symtab_section(const std::string& name, ELFIO::Elf_Word index)
{
  ELFIO::string_section_accessor stra(str_sec);
  // Create symbol table writer
  ELFIO::symbol_section_accessor syma( m_elfio, sym_sec );
  // Another way to add symbol
  return syma.add_symbol( stra, name.c_str(), 0x00000000, 0, ELFIO::STB_WEAK, ELFIO::STT_OBJECT, 0,
                   static_cast<ELFIO::Elf_Half>(index) );
}

void
elf_writer::
init_dynamic_sections()
{
  std::call_once(dynamic_flag, [this] {
    dstr_sec = add_section_by_name( ".dynstr" );
    dstr_sec->set_type( ELFIO::SHT_STRTAB );
    dstr_sec->set_entry_size( 0 );
    ELFIO::string_section_accessor stra( dstr_sec );

    dsym_sec = add_section_by_name(".dynsym");
    dsym_sec->set_type( ELFIO::SHT_DYNSYM );
    dsym_sec->set_addr_align( phdr_align );
    dsym_sec->set_entry_size(m_elfio.get_default_entry_size(ELFIO::SHT_SYMTAB));
    dsym_sec->set_link( dstr_sec->get_index() );
    dsym_sec->set_info( 1 );


    rel_sec = add_section_by_name( ".rela.dyn" );
    rel_sec->set_type( ELFIO::SHT_RELA );
    rel_sec->set_addr_align(phdr_align);
    rel_sec->set_entry_size(m_elfio.get_default_entry_size(ELFIO::SHT_RELA));
    rel_sec->set_link( dsym_sec->get_index() );

    dynamic_sec = add_section_by_name( ".dynamic" );
    dynamic_sec->set_type( ELFIO::SHT_DYNAMIC );
    dynamic_sec->set_addr_align( phdr_align );
    dynamic_sec->set_link( dstr_sec->get_index() );
    dynamic_sec->set_entry_size(m_elfio.get_default_entry_size(ELFIO::SHT_DYNAMIC));
    dynamic_sec->set_info( 0 );
  });
}

std::vector<uint32_t>
elf_writer::
process_common_helper(const std::vector<std::shared_ptr<writer>>& mwriter, const std::string& index_string)
{
  // add sections
  std::vector<symbol> syms;
  auto section_index_list = add_text_data_section(mwriter, syms, index_string);
  if (syms.size())
  {
    init_dynamic_sections();
    ELFIO::string_section_accessor str = add_dynstr_section();
    add_dynsym_section(&str, syms, index_string);
    add_reldyn_section(syms);
  }
  return section_index_list;
}

void
elf_writer::
process_global_custom_sections_if_any(const std::vector<std::shared_ptr<writer>>& global_sections)
{
  if (global_sections.empty())
    return;
  process_common_helper(global_sections, "");
}

void
elf_writer::
process_global_debug_sections_if_any(const std::vector<std::shared_ptr<writer>>& global_sections)
{
  process_global_custom_sections_if_any(global_sections);
}

std::vector<char>
elf_writer::
process(std::vector<std::shared_ptr<writer>>& mwriter)
{
  process_common_helper(mwriter, "");
  if (dstr_sec)
    add_dynamic_section();
  return finalize();
}

void
elf_writer::
add_group(const std::string& name, const std::vector<uint32_t>& member, ELFIO::Elf_Word info_index)
{
  // add section
  ELFIO::section* sec = add_section_by_name(name);
  sec->set_type(ELFIO::SHT_GROUP);
  sec->set_addr_align(align);
  sec->set_info(info_index);
  sec->set_entry_size(4);

  if(member.size())
    sec->set_data(reinterpret_cast<const char*>(member.data()), static_cast<ELFIO::Elf_Word>(member.size()*4));

  const ELFIO::section* lsec = lookup_section(".symtab");
  sec->set_link(lsec->get_index());

  // ELF spec requires every section belonging to a group to have SHF_GROUP set
  // in its sh_flags.  member[0] is the group flags word (GRP_COMDAT = 1), not a
  // section index — start from member[1].
  for (size_t i = 1; i < member.size(); ++i) {
    ELFIO::section* msec = m_elfio.sections[static_cast<ELFIO::Elf_Half>(member[i])];
    if (msec)
      msec->set_flags(msec->get_flags() | ELFIO::SHF_GROUP);
  }
}

// align address to 16 bytes.
uint64_t
elf_writer::align_address(uint64_t address)
{
  return (address + 15) & ~15ULL;
}

// Calcualte the next section address based on previous section address and size.
uint64_t
elf_writer::get_virtual_addr(uint64_t in_prev_virtual_addr, uint64_t in_prev_seg_size)
{
  return align_address(in_prev_virtual_addr + in_prev_seg_size);
}

}
