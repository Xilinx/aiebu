// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Advanced Micro Devices, Inc. All rights reserved.
//
// Tests for the ELF32 4GB guards in common/elf_size_check.h:
// aiebu::check_elf32_size(), aiebu::check_elf32_section_growth(), and their
// use by aiebu::save_elf_to_vector().
//
// ELF32 keeps offsets and sizes in 32 bits and ELFIO narrows silently, so an
// image over 4GB is written out corrupt.  The tests build such images with the
// ELFIO API by setting sh_size only: no section data is attached, so nothing
// close to 4GB is ever allocated.

#include "common/elf_size_check.h"
#include "common/vector_ostreambuf.h"
#include "aiebu/aiebu_error.h"

#include <elfio/elfio.hpp>

#include <array>
#include <cstdint>
#include <exception>
#include <iostream>
#include <string>

struct result {
  bool passed = false;
  std::string message;
};

static result pass() { return {true, ""}; }
static result fail(const std::string& message) { return {false, message}; }

// 3.75GB: one such section fits in ELF32, two do not.
constexpr ELFIO::Elf_Xword BIG_SECTION = 0xF0000000;
// 512MB
constexpr ELFIO::Elf_Xword SMALL_SECTION = 0x20000000;

static void create_elf(ELFIO::elfio& elf, unsigned char elf_class)
{
  elf.create(elf_class, ELFIO::ELFDATA2LSB);
  elf.set_type(ELFIO::ET_EXEC);
}

// A section that claims `size` bytes without owning any data.
static ELFIO::section* add_sized_section(ELFIO::elfio& elf, const std::string& name,
                                         ELFIO::Elf_Word type, ELFIO::Elf_Xword size)
{
  ELFIO::section* sec = elf.sections.add(name);
  sec->set_type(type);
  sec->set_addr_align(1);
  sec->set_size(size);
  return sec;
}

static void add_three_big_sections(ELFIO::elfio& elf, ELFIO::Elf_Word type)
{
  add_sized_section(elf, ".big0", type, BIG_SECTION);
  add_sized_section(elf, ".big1", type, BIG_SECTION);
  add_sized_section(elf, ".big2", type, BIG_SECTION);
}

// `fn` must throw aiebu::error (invalid_asm) whose message mentions `expected`.
template <typename Fn>
static result expect_rejected(Fn fn, const std::string& expected)
{
  try {
    fn();
    return fail("no exception thrown");
  } catch (const aiebu::error& ex) {
    if (ex.get_code() != aiebu_invalid_asm)
      return fail("wrong error code " + std::to_string(ex.get_code()));
    if (std::string(ex.what()).find(expected) == std::string::npos)
      return fail(std::string("unexpected error message: ") + ex.what());
    return pass();
  } catch (const std::exception& ex) {
    return fail(std::string("unexpected exception type: ") + ex.what());
  }
}

// ---------------------------------------------------------------------------
// check_elf32_size
// ---------------------------------------------------------------------------

// One 3.75GB section fits.
static result test_single_big_section_fits()
{
  ELFIO::elfio elf;
  create_elf(elf, ELFIO::ELFCLASS32);
  add_sized_section(elf, ".big", ELFIO::SHT_PROGBITS, BIG_SECTION);

  aiebu::check_elf32_size(elf);
  return pass();
}

// Three 3.75GB sections each fit in sh_size, but the image does not fit.
static result test_total_over_limit_rejected()
{
  ELFIO::elfio elf;
  create_elf(elf, ELFIO::ELFCLASS32);
  add_three_big_sections(elf, ELFIO::SHT_PROGBITS);

  return expect_rejected([&elf] { aiebu::check_elf32_size(elf); }, "4GB ELF32 limit");
}

// A section that just fits in sh_size leaves no room for the header tables.
static result test_headers_count_towards_total()
{
  constexpr ELFIO::Elf_Xword almost_4gb = 0xFFFFFFF0;

  ELFIO::elfio elf;
  create_elf(elf, ELFIO::ELFCLASS32);
  add_sized_section(elf, ".almost", ELFIO::SHT_PROGBITS, almost_4gb);

  return expect_rejected([&elf] { aiebu::check_elf32_size(elf); }, "4GB ELF32 limit");
}

// SHT_NOBITS sections occupy no file space, whatever their size.
static result test_nobits_takes_no_file_space()
{
  ELFIO::elfio elf;
  create_elf(elf, ELFIO::ELFCLASS32);
  add_three_big_sections(elf, ELFIO::SHT_NOBITS);

  aiebu::check_elf32_size(elf);
  return pass();
}

// ELF64 has 64-bit offsets: nothing to reject.
static result test_elf64_not_limited()
{
  ELFIO::elfio elf;
  create_elf(elf, ELFIO::ELFCLASS64);
  add_three_big_sections(elf, ELFIO::SHT_PROGBITS);

  aiebu::check_elf32_size(elf);
  return pass();
}

// Two 512MB sections of one segment.  `second_address` decides how far apart
// ELFIO places them in the file.
static void build_two_section_segment(ELFIO::elfio& elf, ELFIO::Elf64_Addr second_address)
{
  create_elf(elf, ELFIO::ELFCLASS32);

  ELFIO::section* first = add_sized_section(elf, ".first", ELFIO::SHT_PROGBITS, SMALL_SECTION);
  first->set_address(0);
  ELFIO::section* second = add_sized_section(elf, ".second", ELFIO::SHT_PROGBITS, SMALL_SECTION);
  second->set_address(second_address);

  ELFIO::segment* seg = elf.segments.add();
  seg->set_type(ELFIO::PT_LOAD);
  seg->set_virtual_address(0);
  seg->set_align(1);
  seg->add_section_index(first->get_index(), first->get_addr_align());
  seg->add_section_index(second->get_index(), second->get_addr_align());
}

// Sections that follow each other in the address space add no padding.
static result test_contiguous_segment_fits()
{
  ELFIO::elfio elf;
  build_two_section_segment(elf, SMALL_SECTION);

  aiebu::check_elf32_size(elf);
  return pass();
}

// ELFIO pads the file so the second section sits at its address offset from
// the segment start: 1GB of data becomes a 4.25GB image.
static result test_address_gap_counts_towards_total()
{
  ELFIO::elfio elf;
  build_two_section_segment(elf, BIG_SECTION);

  return expect_rejected([&elf] { aiebu::check_elf32_size(elf); }, "4GB ELF32 limit");
}

// ---------------------------------------------------------------------------
// check_elf32_section_growth
// ---------------------------------------------------------------------------

constexpr ELFIO::Elf_Xword NEARLY_FULL = 0xFFFFFFF0;
constexpr uint64_t ROOM_LEFT = 0xF;

// A section can grow up to exactly the largest 32-bit size.
static result test_growth_up_to_limit_allowed()
{
  ELFIO::elfio elf;
  create_elf(elf, ELFIO::ELFCLASS32);
  const ELFIO::section* sec = add_sized_section(elf, ".grow", ELFIO::SHT_PROGBITS, NEARLY_FULL);

  aiebu::check_elf32_section_growth(elf, *sec, 0);
  aiebu::check_elf32_section_growth(elf, *sec, ROOM_LEFT);
  return pass();
}

// One byte more would wrap sh_size; the error names the section.
static result test_growth_past_limit_rejected()
{
  ELFIO::elfio elf;
  create_elf(elf, ELFIO::ELFCLASS32);
  const ELFIO::section* sec = add_sized_section(elf, ".grow", ELFIO::SHT_PROGBITS, NEARLY_FULL);

  return expect_rejected([&elf, sec] { aiebu::check_elf32_section_growth(elf, *sec, ROOM_LEFT + 1); },
                         "'.grow'");
}

// The same growth is fine in ELF64.
static result test_growth_elf64_not_limited()
{
  ELFIO::elfio elf;
  create_elf(elf, ELFIO::ELFCLASS64);
  const ELFIO::section* sec = add_sized_section(elf, ".grow", ELFIO::SHT_PROGBITS, NEARLY_FULL);

  aiebu::check_elf32_section_growth(elf, *sec, BIG_SECTION);
  return pass();
}

// ---------------------------------------------------------------------------
// save_elf_to_vector
// ---------------------------------------------------------------------------

// Serialising an oversized ELF32 fails instead of returning an image with
// truncated offsets.  elf_writer, the compressor and the decompressor all
// serialise through this function.
static result test_save_rejects_oversized_elf32()
{
  ELFIO::elfio elf;
  create_elf(elf, ELFIO::ELFCLASS32);
  add_three_big_sections(elf, ELFIO::SHT_PROGBITS);

  return expect_rejected([&elf] { aiebu::save_elf_to_vector(elf); }, "4GB ELF32 limit");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
struct test_case {
  const char* name;
  result (*fn)();
};

static int run_tests()
{
  const std::array tests = {
    test_case{"single_big_section_fits",          test_single_big_section_fits},
    test_case{"total_over_limit_rejected",        test_total_over_limit_rejected},
    test_case{"headers_count_towards_total",      test_headers_count_towards_total},
    test_case{"nobits_takes_no_file_space",       test_nobits_takes_no_file_space},
    test_case{"elf64_not_limited",                test_elf64_not_limited},
    test_case{"contiguous_segment_fits",          test_contiguous_segment_fits},
    test_case{"address_gap_counts_towards_total", test_address_gap_counts_towards_total},
    test_case{"growth_up_to_limit_allowed",       test_growth_up_to_limit_allowed},
    test_case{"growth_past_limit_rejected",       test_growth_past_limit_rejected},
    test_case{"growth_elf64_not_limited",         test_growth_elf64_not_limited},
    test_case{"save_rejects_oversized_elf32",     test_save_rejects_oversized_elf32},
  };

  int failures = 0;
  for (const auto& t : tests) {
    result r;
    try {
      r = t.fn();
    } catch (const std::exception& ex) {
      r = fail(std::string("unexpected exception: ") + ex.what());
    }
    if (r.passed) {
      std::cout << "PASS: " << t.name << "\n";
    } else {
      std::cout << "FAIL: " << t.name << " - " << r.message << "\n";
      ++failures;
    }
  }
  return failures > 0 ? 1 : 0;
}

int main()
{
  try {
    return run_tests();
  } catch (...) {
    return 1;
  }
}
