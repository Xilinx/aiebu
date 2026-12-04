// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Advanced Micro Devices, Inc. All rights reserved.
//
// Tests for aiebu::vector_ostreambuf and aiebu::save_elf_to_vector().
//
// vector_ostreambuf replaces std::ostringstream as the sink ELFIO saves into.
// ELFIO does not write an image front to back: it pads up to an offset, seeks
// to the end to find the current size, and seeks back to write the segment
// headers after the section data.  The stream buffer tests below cover each of
// those access patterns; the ELF tests check that a real ELFIO image comes out
// byte-identical to what std::ostringstream produces, and that a failed save
// is reported instead of returning a partial image.

#include "common/vector_ostreambuf.h"
#include "aiebu/aiebu_error.h"

#include <elfio/elfio.hpp>

#include <array>
#include <exception>
#include <ios>
#include <iostream>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

struct result {
  bool passed = false;
  std::string message;
};

static result pass() { return {true, ""}; }
static result fail(const std::string& message) { return {false, message}; }

static std::string to_string(const std::vector<char>& v)
{
  return {v.begin(), v.end()};
}

static void write(std::ostream& os, const std::string& s)
{
  os.write(s.data(), static_cast<std::streamsize>(s.size()));
}

static std::streampos pos(std::size_t offset)
{
  return {static_cast<std::streamoff>(offset)};
}

// ---------------------------------------------------------------------------
// vector_ostreambuf
// ---------------------------------------------------------------------------

// Sequential writes through write(), put() and operator<< all land in the
// vector, and tellp() tracks the number of bytes written.
static result test_sequential_write()
{
  std::vector<char> out;
  aiebu::vector_ostreambuf sbuf(out);
  std::ostream os(&sbuf);
  const std::string expected = "abcdefgh";

  write(os, "abc");
  os.put('d');
  os << "ef" << 'g' << "h";

  if (!os)
    return fail("stream failed after sequential writes");
  if (to_string(out) != expected)
    return fail("unexpected content: " + to_string(out));
  if (os.tellp() != pos(expected.size()))
    return fail("tellp() does not match the number of bytes written");
  return pass();
}

// Seeking back and writing overwrites in place without changing the size;
// this is how ELFIO writes the segment headers after the section data.
static result test_overwrite_in_place()
{
  std::vector<char> out;
  aiebu::vector_ostreambuf sbuf(out);
  std::ostream os(&sbuf);
  const std::string initial = "0123456789";

  write(os, initial);
  os.seekp(2);
  write(os, "XY");

  if (!os)
    return fail("stream failed after seek and overwrite");
  if (os.tellp() != pos(4))
    return fail("tellp() wrong after overwrite");
  if (to_string(out) != "01XY456789")
    return fail("unexpected content: " + to_string(out));

  // Seeking to the end reports the full size and appends from there.
  os.seekp(0, std::ios_base::end);
  if (os.tellp() != pos(initial.size()))
    return fail("seek to end does not report the vector size");
  os.put('Z');
  if (to_string(out) != "01XY456789Z")
    return fail("append after seek to end failed: " + to_string(out));
  return pass();
}

// Seeks relative to the current position and to the end.
static result test_relative_seek()
{
  std::vector<char> out;
  aiebu::vector_ostreambuf sbuf(out);
  std::ostream os(&sbuf);

  write(os, "abcdef");
  os.seekp(-2, std::ios_base::cur);
  os.put('X');
  os.seekp(-1, std::ios_base::end);
  os.put('Y');

  if (!os)
    return fail("stream failed after relative seeks");
  if (to_string(out) != "abcdXY")
    return fail("unexpected content: " + to_string(out));
  return pass();
}

// Writing after a seek past the end zero-fills the gap.
static result test_seek_past_end_zero_fills()
{
  std::vector<char> out;
  aiebu::vector_ostreambuf sbuf(out);
  std::ostream os(&sbuf);

  write(os, "ab");
  os.seekp(4);
  os.put('c');

  const std::vector<char> expected = {'a', 'b', '\0', '\0', 'c'};
  if (!os)
    return fail("stream failed after seek past end");
  if (out != expected)
    return fail("gap was not zero-filled");
  return pass();
}

// A seek before the start, or a seek of the (non-existent) get area, fails
// and leaves the data untouched.
static result test_invalid_seek()
{
  std::vector<char> out;
  aiebu::vector_ostreambuf sbuf(out);
  std::ostream os(&sbuf);
  const std::streambuf::pos_type failed(std::streambuf::off_type(-1));

  write(os, "ab");

  if (sbuf.pubseekoff(0, std::ios_base::cur, std::ios_base::in) != failed)
    return fail("seek of the get area did not fail");
  if (sbuf.pubseekoff(-3, std::ios_base::cur, std::ios_base::out) != failed)
    return fail("seek before the start did not fail");

  os.seekp(-1, std::ios_base::beg);
  if (!os.fail())
    return fail("ostream did not report the failed seek");
  if (to_string(out) != "ab")
    return fail("failed seek modified the data: " + to_string(out));
  return pass();
}

// A stream buffer attached to a non-empty vector appends to it.
static result test_append_to_existing_vector()
{
  std::vector<char> out = {'x', 'y'};
  aiebu::vector_ostreambuf sbuf(out);
  std::ostream os(&sbuf);

  if (os.tellp() != pos(2))
    return fail("initial position is not the end of the vector");
  os.put('z');
  if (to_string(out) != "xyz")
    return fail("unexpected content: " + to_string(out));
  return pass();
}

// ---------------------------------------------------------------------------
// save_elf_to_vector
// ---------------------------------------------------------------------------

constexpr std::size_t TEXT_SIZE = 64;
constexpr std::size_t DATA_SIZE = 300;
constexpr ELFIO::Elf_Xword SECTION_ALIGN = 16;
constexpr ELFIO::Elf64_Addr TEXT_ADDRESS = 0x0;
constexpr ELFIO::Elf64_Addr DATA_ADDRESS = 0x100;

// Non-repeating printable pattern, so misplaced bytes are detected.
static std::string make_pattern(std::size_t size, char seed)
{
  constexpr std::size_t period = 61;
  std::string data(size, '\0');
  for (std::size_t i = 0; i < size; ++i)
    data[i] = static_cast<char>(seed + static_cast<char>(i % period));
  return data;
}

static std::string text_data() { return make_pattern(TEXT_SIZE, 'a'); }
static std::string ctrl_data() { return make_pattern(DATA_SIZE, '0'); }

static ELFIO::section* add_loaded_section(ELFIO::elfio& elf, const std::string& name,
                                          const std::string& data, ELFIO::Elf64_Addr address)
{
  ELFIO::section* sec = elf.sections.add(name);
  sec->set_type(ELFIO::SHT_PROGBITS);
  sec->set_flags(ELFIO::SHF_ALLOC);
  sec->set_addr_align(SECTION_ALIGN);
  sec->set_address(address);
  sec->set_data(data.data(), data.size());
  return sec;
}

static ELFIO::segment* add_load_segment(ELFIO::elfio& elf, ELFIO::Elf64_Addr address)
{
  ELFIO::segment* seg = elf.segments.add();
  seg->set_type(ELFIO::PT_LOAD);
  seg->set_virtual_address(address);
  seg->set_physical_address(address);
  seg->set_flags(ELFIO::PF_R);
  seg->set_align(SECTION_ALIGN);
  return seg;
}

// An ELF32 image shaped like the ones elf_writer produces: one PT_LOAD segment
// per section.  The segment headers are written after the section data, so
// saving it exercises the seek-back path.
static void build_elf(ELFIO::elfio& elf)
{
  elf.create(ELFIO::ELFCLASS32, ELFIO::ELFDATA2LSB);
  elf.set_type(ELFIO::ET_EXEC);

  const ELFIO::section* text = add_loaded_section(elf, ".ctrltext", text_data(), TEXT_ADDRESS);
  add_load_segment(elf, TEXT_ADDRESS)->add_section_index(text->get_index(), text->get_addr_align());

  const ELFIO::section* data = add_loaded_section(elf, ".ctrldata", ctrl_data(), DATA_ADDRESS);
  add_load_segment(elf, DATA_ADDRESS)->add_section_index(data->get_index(), data->get_addr_align());
}

// An image ELFIO cannot lay out: two sections of one segment claim the same
// address, so ELFIO's save() returns false.
static void build_unsavable_elf(ELFIO::elfio& elf)
{
  elf.create(ELFIO::ELFCLASS32, ELFIO::ELFDATA2LSB);
  elf.set_type(ELFIO::ET_EXEC);

  const ELFIO::section* first = add_loaded_section(elf, ".first", text_data(), TEXT_ADDRESS);
  const ELFIO::section* second = add_loaded_section(elf, ".second", text_data(), TEXT_ADDRESS);
  ELFIO::segment* seg = add_load_segment(elf, TEXT_ADDRESS);
  seg->add_section_index(first->get_index(), first->get_addr_align());
  seg->add_section_index(second->get_index(), second->get_addr_align());
}

static bool section_matches(const ELFIO::elfio& elf, const std::string& name,
                            const std::string& expected)
{
  const ELFIO::section* sec = elf.sections[name];
  return sec && sec->get_size() == expected.size()
      && std::string(sec->get_data(), sec->get_size()) == expected;
}

// The image written through vector_ostreambuf is byte-identical to the one
// std::ostringstream produces.
static result test_elf_matches_ostringstream()
{
  ELFIO::elfio reference;
  build_elf(reference);
  std::ostringstream oss;
  if (!reference.save(oss))
    return fail("reference save through std::ostringstream failed");
  const std::string expected = oss.str();

  ELFIO::elfio elf;
  build_elf(elf);
  const std::vector<char> actual = aiebu::save_elf_to_vector(elf);

  if (actual.empty())
    return fail("save_elf_to_vector returned an empty image");
  if (to_string(actual) != expected)
    return fail("image differs from the std::ostringstream image (sizes "
                + std::to_string(actual.size()) + " vs " + std::to_string(expected.size()) + ")");
  return pass();
}

// The saved image loads back with the section data intact.
static result test_elf_round_trip()
{
  ELFIO::elfio elf;
  build_elf(elf);
  const std::vector<char> image = aiebu::save_elf_to_vector(elf);

  std::istringstream iss(to_string(image));
  ELFIO::elfio loaded;
  if (!loaded.load(iss))
    return fail("ELFIO could not load the saved image");
  if (loaded.get_class() != ELFIO::ELFCLASS32)
    return fail("loaded image is not ELF32");
  if (loaded.segments.size() != 2)
    return fail("expected 2 segments, found " + std::to_string(loaded.segments.size()));
  if (!section_matches(loaded, ".ctrltext", text_data()))
    return fail(".ctrltext missing or changed after reload");
  if (!section_matches(loaded, ".ctrldata", ctrl_data()))
    return fail(".ctrldata missing or changed after reload");
  return pass();
}

// A failed ELFIO save throws aiebu::error (internal_error) carrying the
// caller's message instead of returning a partial image.
static result test_elf_save_failure_throws()
{
  ELFIO::elfio elf;
  build_unsavable_elf(elf);

  try {
    aiebu::save_elf_to_vector(elf, "layout failed");
    return fail("no exception thrown for an ELF that cannot be saved");
  } catch (const aiebu::error& ex) {
    if (ex.get_code() != aiebu_invalid_internal_error)
      return fail("wrong error code " + std::to_string(ex.get_code()));
    if (std::string(ex.what()).find("layout failed") == std::string::npos)
      return fail(std::string("unexpected error message: ") + ex.what());
    return pass();
  } catch (const std::exception& ex) {
    return fail(std::string("unexpected exception type: ") + ex.what());
  }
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
    test_case{"sequential_write",          test_sequential_write},
    test_case{"overwrite_in_place",        test_overwrite_in_place},
    test_case{"relative_seek",             test_relative_seek},
    test_case{"seek_past_end_zero_fills",  test_seek_past_end_zero_fills},
    test_case{"invalid_seek",              test_invalid_seek},
    test_case{"append_to_existing_vector", test_append_to_existing_vector},
    test_case{"elf_matches_ostringstream", test_elf_matches_ostringstream},
    test_case{"elf_round_trip",            test_elf_round_trip},
    test_case{"elf_save_failure_throws",   test_elf_save_failure_throws},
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
