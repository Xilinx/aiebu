// SPDX-License-Identifier: MIT
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

// Unit tests for aiebu::patch_context against hand-built relocation tables.
// Real-ELF coverage lives in elf_reader_test.cpp.

#include "aiebu/patch_context.h"
#include "elf/patch_table.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using aiebu::elf;
using aiebu::patch_context;
using aiebu::reloc_id;
using aiebu::detail::patch_site;
using aiebu::detail::patch_table;
using schema = elf::patch_schema;

// The tests use literal addresses, offsets and descriptor words throughout.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

static int failures = 0; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

static void
check(bool ok, const std::string& what)
{
  if (!ok) {
    ++failures;
    std::cerr << "FAIL: " << what << "\n";
  }
}

template <typename Ex, typename F>
static bool
throws(F&& f)
{
  try {
    std::forward<F>(f)();
  }
  catch (const Ex&) {
    return true;
  }
  catch (...) {
    return false;
  }
  return false;
}

////////////////////////////////////////////////////////////////
// Oracle: the encoders exactly as written in XRT's elf_patcher.cpp, operating
// on a uint32_t* directly.  Independent of the code under test.
////////////////////////////////////////////////////////////////
namespace oracle {

void p64(uint32_t* d, uint64_t a)
{
  d[0] = static_cast<uint32_t>(a & 0xffffffff);
  d[1] = static_cast<uint32_t>((a >> 32) & 0xffffffff);
}

void p32(uint32_t* d, uint64_t v, uint32_t m)
{
  auto n = *d;
  n = (n & ~m) | (v & m);
  *d = n;
}

void p57(uint32_t* b, uint64_t patch)
{
  uint64_t base = ((static_cast<uint64_t>(b[8]) & 0x1FF) << 48) |
                  ((static_cast<uint64_t>(b[2]) & 0xFFFF) << 32) | b[1];
  base += patch;
  b[1] = (uint32_t)(base & 0xFFFFFFFF);
  b[2] = (b[2] & 0xFFFF0000) | ((base >> 32) & 0xFFFF);
  b[8] = (b[8] & 0xFFFFFE00) | ((base >> 48) & 0x1FF);
}

void p57_aie4(uint32_t* b, uint64_t patch, uint64_t bias)
{
  uint64_t base = ((static_cast<uint64_t>(b[0]) & 0x1FFFFFF) << 32) | b[1];
  base += patch + bias;
  b[1] = (uint32_t)(base & 0xFFFFFFFF);
  b[0] = (b[0] & 0xFE000000) | ((base >> 32) & 0x1FFFFFF);
}

void ctrl57(uint32_t* b, uint64_t patch)
{
  uint64_t base = ((static_cast<uint64_t>(b[3]) & 0xFFF) << 32) | b[2];
  base = base + patch;
  b[2] = (uint32_t)(base & 0xFFFFFFFC);
  b[3] = (b[3] & 0xFFFF0000) | (base >> 32);
}

void ctrl48(uint32_t* b, uint64_t patch, uint64_t bias)
{
  uint64_t base = ((static_cast<uint64_t>(b[3]) & 0xFFF) << 32) | b[2];
  base = base + patch + bias;
  b[2] = (uint32_t)(base & 0xFFFFFFFC);
  b[3] = (b[3] & 0xFFFF0000) | (base >> 32);
}

void shim48(uint32_t* b, uint64_t patch, uint64_t bias)
{
  uint64_t base = ((static_cast<uint64_t>(b[2]) & 0xFFFF) << 32) | b[1];
  base = base + patch + bias;
  b[1] = (uint32_t)(base & 0xFFFFFFFC);
  b[2] = (b[2] & 0xFFFF0000) | (base >> 32);
}

void ctrl57_aie4(uint32_t* b, uint64_t patch, uint64_t bias)
{
  uint64_t base = (((uint64_t)b[1] & 0x1FFFFFF) << 32) | b[2];
  base += patch + bias;
  b[2] = (uint32_t)(base & 0xFFFFFFFF);
  b[1] = (b[1] & 0xFE000000) | ((base >> 32) & 0x1FFFFFF);
}

void pl_ddr64(uint32_t* b, uint64_t patch)
{
  uint64_t base = (static_cast<uint64_t>(b[9]) << 32) | b[8];
  base += patch;
  b[8] = static_cast<uint32_t>(base & 0xFFFFFFFF);
  b[9] = static_cast<uint32_t>((base >> 32) & 0xFFFFFFFF);
}

void apply(schema s, uint8_t* site, uint64_t value, uint32_t base_off,
           uint32_t mask, uint64_t bias)
{
  auto* d = reinterpret_cast<uint32_t*>(site);
  switch (s) {
  case schema::address_64: p64(d, value); break;
  case schema::scalar_32bit: if (mask) p32(d, value, mask); break;
  case schema::shim_dma_base_addr: p57(d, value + base_off); break;
  case schema::shim_dma_aie4_base_addr: p57_aie4(d, value + base_off, bias); break;
  case schema::control_packet_57: ctrl57(d, value + base_off); break;
  case schema::control_packet_48: ctrl48(d, value + base_off, bias); break;
  case schema::shim_dma_48: shim48(d, value + base_off, bias); break;
  case schema::control_packet_57_aie4: ctrl57_aie4(d, value + base_off, bias); break;
  case schema::pl_ddr_64: pl_ddr64(d, value + base_off); break;
  default: throw std::runtime_error("oracle: unsupported");
  }
}

} // namespace oracle

////////////////////////////////////////////////////////////////
// Helpers
////////////////////////////////////////////////////////////////

constexpr size_t buf_size = 256;

// A deterministic, pseudo-random 8-byte-aligned buffer, so a patch has
// nonzero descriptor bits to preserve and the base address alignment is known.
struct aligned_buf {
  alignas(8) std::array<uint8_t, buf_size> data{};

  explicit aligned_buf(uint32_t seed)
  {
    uint32_t x = seed * 2654435761U + 1;
    for (auto& b : data) {
      x = x * 1664525U + 1013904223U;
      b = static_cast<uint8_t>(x >> 24);
    }
  }
};

static const std::vector<schema> supported = { // NOLINT(cert-err58-cpp)
  schema::address_64, schema::scalar_32bit, schema::shim_dma_base_addr,
  schema::shim_dma_aie4_base_addr, schema::control_packet_57,
  schema::control_packet_48, schema::shim_dma_48,
  schema::control_packet_57_aie4, schema::pl_ddr_64
};

static const char*
name_of(schema s)
{
  switch (s) {
  case schema::address_64: return "address_64";
  case schema::scalar_32bit: return "scalar_32bit";
  case schema::shim_dma_base_addr: return "shim_dma_base_addr";
  case schema::shim_dma_aie4_base_addr: return "shim_dma_aie4_base_addr";
  case schema::control_packet_57: return "control_packet_57";
  case schema::control_packet_48: return "control_packet_48";
  case schema::shim_dma_48: return "shim_dma_48";
  case schema::control_packet_57_aie4: return "control_packet_57_aie4";
  case schema::pl_ddr_64: return "pl_ddr_64";
  default: return "other";
  }
}

constexpr uint32_t scalar_mask = 0x00FF0000;

// Table with one argument "arg" of the given schema at two sites.
static patch_table
two_site_table(schema s, uint64_t off0, uint64_t off1, uint32_t base_off = 0,
               uint32_t mask = scalar_mask)
{
  patch_table t;
  t.add(0, elf::buf_type::ctrltext, {}, "arg", s, patch_site{off0, base_off, mask});
  t.add(0, elf::buf_type::ctrltext, {}, "arg", s, patch_site{off1, base_off, mask});
  return t;
}

static reloc_id
find_arg(const patch_context& ctx)
{
  auto id = ctx.find("arg", std::nullopt, elf::buf_type::ctrltext);
  if (!id)
    throw std::runtime_error("test setup: arg not found");

  return *id;
}

////////////////////////////////////////////////////////////////
// Tests
////////////////////////////////////////////////////////////////

// Byte-identical to the XRT encoders for every schema, with and without the
// DDR bias, across several addresses and a nonzero base offset.
static void
test_schemas_match_oracle()
{
  const std::array<uint64_t, 2> biases = {0x80000000ULL, 0};
  const std::array<uint64_t, 5> addrs = {0, 0x1000, 0x0000000123456780ULL, 0x01FFFFFFF0000000ULL,
                            0xFFFFFFFFFFFFFFF0ULL};
  const std::array<uint32_t, 2> base_offs = {0, 0x40};

  // NOLINTBEGIN(hicpp-braces-around-statements)
  for (auto s : supported)
    for (auto bias : biases)
      for (auto addr : addrs)
        for (auto bo : base_offs) {
          auto t = two_site_table(s, 8, 96, bo);
          patch_context ctx{t.group(0), bias};
          aligned_buf got{7};
          aligned_buf want{7};

          ctx.patch(find_arg(ctx), got.data.data(), buf_size, addr);
          for (uint64_t off : {8, 96})
            oracle::apply(s, want.data.data() + off, addr, bo, scalar_mask, bias);

          check(got.data == want.data,
                std::string("oracle match: ") + name_of(s) + " bias=" +
                std::to_string(bias) + " addr=" + std::to_string(addr) +
                " base_off=" + std::to_string(bo));
        }
  // NOLINTEND(hicpp-braces-around-statements)
}

static void
expect_ranges(schema s, const std::vector<aiebu::patch_range>& want, uint32_t mask = scalar_mask)
{
  auto t = two_site_table(s, 8, 96, 0, mask);
  patch_context ctx{t.group(0), 0};
  aligned_buf buf{1};
  auto res = ctx.patch(find_arg(ctx), buf.data.data(), buf_size, 0x1000);

  std::vector<aiebu::patch_range> got;
  for (auto r : res.ranges)
    got.push_back(r);

  bool same = got.size() == want.size();
  for (size_t i = 0; same && i < got.size(); ++i)
    same = got[i].offset == want[i].offset && got[i].size == want[i].size;

  check(same, std::string("sync ranges: ") + name_of(s));
  check(res.ranges.empty() == want.empty(), std::string("ranges.empty(): ") + name_of(s));
}

static void
test_sync_ranges()
{
  expect_ranges(schema::address_64, {{8, 8}, {96, 8}});
  expect_ranges(schema::scalar_32bit, {{8, 4}, {96, 4}});
  expect_ranges(schema::shim_dma_base_addr, {{8, 36}, {96, 36}});
  expect_ranges(schema::shim_dma_aie4_base_addr, {{8, 8}, {96, 8}});
  expect_ranges(schema::control_packet_57, {{8, 16}, {96, 16}});
  expect_ranges(schema::control_packet_48, {{8, 16}, {96, 16}});
  expect_ranges(schema::shim_dma_48, {{8, 12}, {96, 12}});
  expect_ranges(schema::control_packet_57_aie4, {{8, 12}, {96, 12}});
  // pl_ddr_64 syncs only words [8],[9] of its window.
  expect_ranges(schema::pl_ddr_64, {{8 + 32, 8}, {96 + 32, 8}});
  // A zero-mask scalar matches but writes and syncs nothing.
  expect_ranges(schema::scalar_32bit, {}, 0);
}

static void
test_mixed_mask_scalar_skips_zero_mask_site()
{
  patch_table t;
  t.add(0, elf::buf_type::ctrltext, {}, "arg", schema::scalar_32bit, patch_site{8, 0, 0});
  t.add(0, elf::buf_type::ctrltext, {}, "arg", schema::scalar_32bit, patch_site{16, 0, scalar_mask});
  patch_context ctx{t.group(0), 0};
  aligned_buf buf{2};
  auto res = ctx.patch(find_arg(ctx), buf.data.data(), buf_size, 0x1234);

  size_t n = 0;
  for (auto r : res.ranges) {
    check(r.offset == 16 && r.size == 4, "mixed mask: only the nonzero-mask site is reported");
    ++n;
  }
  check(n == 1, "mixed mask: exactly one range");
}

static void
test_zero_mask_scalar_writes_nothing()
{
  auto t = two_site_table(schema::scalar_32bit, 8, 96, 0, 0);
  patch_context ctx{t.group(0), 0};
  aligned_buf got{3};
  aligned_buf orig{3};
  ctx.patch(find_arg(ctx), got.data.data(), buf_size, ~0ULL);
  check(got.data == orig.data, "zero-mask scalar leaves the buffer untouched");
  check(ctx.expected_patch_count() == 1, "zero-mask scalar still counts as a relocation");
}

// A failure on a later site must not leave earlier sites written.
static void
test_bounds_all_or_nothing()
{
  auto t = two_site_table(schema::address_64, 0, 100);  // second site ends at 108
  patch_context ctx{t.group(0), 0};
  auto id = find_arg(ctx);

  aligned_buf buf{4};
  aligned_buf orig{4};
  check(throws<std::out_of_range>([&] { ctx.patch(id, buf.data.data(), 107, 0x1000); }),
        "bounds: one byte short throws out_of_range");
  check(buf.data == orig.data, "bounds: failed patch writes nothing");

  check(!throws<std::exception>([&] { ctx.patch(id, buf.data.data(), 108, 0x1000); }),
        "bounds: exact fit succeeds");
}

static void
test_alignment_uses_effective_address()
{
  // Nonzero-mask site at offset 3: aligned only if the base is 1 mod 4.
  patch_table t;
  t.add(0, elf::buf_type::ctrltext, {}, "arg", schema::scalar_32bit, patch_site{3, 0, scalar_mask});
  patch_context ctx{t.group(0), 0};
  auto id = find_arg(ctx);

  aligned_buf buf{5};
  aligned_buf orig{5};
  check(throws<std::runtime_error>([&] { ctx.patch(id, buf.data.data(), buf_size, 0x10000); }),
        "alignment: aligned base + offset 3 is misaligned");
  check(buf.data == orig.data, "alignment: failed patch writes nothing");

  // Neither base nor offset is 4-aligned, but their sum is.
  check(!throws<std::exception>([&] { ctx.patch(id, buf.data.data() + 1, buf_size - 1, 0x10000); }),
        "alignment: base%4==1 with offset%4==3 is valid");
}

static void
test_alignment_ignored_for_zero_mask()
{
  patch_table t;
  t.add(0, elf::buf_type::ctrltext, {}, "arg", schema::scalar_32bit, patch_site{3, 0, 0});
  patch_context ctx{t.group(0), 0};
  aligned_buf buf{6};
  check(!throws<std::exception>([&] { ctx.patch(find_arg(ctx), buf.data.data(), buf_size, 1); }),
        "alignment: zero-mask site is never alignment checked");
}

static void
test_alignment_sites_disagree()
{
  // Offsets 0 and 1 need different base residues, so no base satisfies both.
  auto t = two_site_table(schema::scalar_32bit, 0, 1);
  patch_context ctx{t.group(0), 0};
  auto id = find_arg(ctx);

  aligned_buf buf{8};
  aligned_buf orig{8};
  for (size_t shift = 0; shift < 4; ++shift)
    check(throws<std::runtime_error>(
            [&] { ctx.patch(id, buf.data.data() + shift, buf_size - shift, 1); }),
          "alignment: disagreeing sites reject base shift " + std::to_string(shift));

  check(buf.data == orig.data, "alignment: disagreeing sites write nothing");
}

// An argument patched again must start from the original descriptor words.
static void
test_repatch_restores_original_words()
{
  auto t = two_site_table(schema::shim_dma_base_addr, 8, 96, 0x40);
  patch_context ctx{t.group(0), 0};
  auto id = find_arg(ctx);

  aligned_buf got{9};
  ctx.patch(id, got.data.data(), buf_size, 0x1000);
  ctx.patch(id, got.data.data(), buf_size, 0x5000);

  aligned_buf want{9};
  for (uint64_t off : {8, 96})
    oracle::apply(schema::shim_dma_base_addr, want.data.data() + off, 0x5000, 0x40, 0, 0);

  check(got.data == want.data, "re-patch of an argument equals a single patch of the new value");
}

// Reference for re-patching an argument, written the way the XRT patcher this
// replaces did it: each site's original words are saved or restored right
// before that site is written, one site after another.
class legacy_site_order
{
  schema m_schema;
  std::vector<uint64_t> m_offsets;
  size_t m_words;
  std::vector<std::vector<uint32_t>> m_saved;
  std::vector<bool> m_cached;

public:
  legacy_site_order(schema s, std::vector<uint64_t> offsets, size_t words)
    : m_schema(s)
    , m_offsets(std::move(offsets))
    , m_words(words)
    , m_saved(m_offsets.size())
    , m_cached(m_offsets.size(), false)
  {}

  void
  patch(uint8_t* buf, uint64_t value)
  {
    for (size_t i = 0; i < m_offsets.size(); ++i) {
      auto* site = buf + m_offsets[i];
      if (!m_cached[i]) {
        m_saved[i].resize(m_words);
        std::memcpy(m_saved[i].data(), site, m_words * sizeof(uint32_t));
        m_cached[i] = true;
      }
      else {
        std::memcpy(site, m_saved[i].data(), m_words * sizeof(uint32_t));
      }

      oracle::apply(m_schema, site, value, 0, 0, 0);
    }
  }
};

// Sites whose descriptor windows overlap must be saved and restored in site
// order, so a re-patch gives the same bytes the XRT patcher gave.
static void
expect_same_as_legacy_order(uint64_t off0, uint64_t off1, const std::string& what)
{
  constexpr size_t words = 9;  // shim_dma_base_addr descriptor window
  auto t = two_site_table(schema::shim_dma_base_addr, off0, off1);
  patch_context ctx{t.group(0), 0};
  auto id = find_arg(ctx);
  legacy_site_order legacy{schema::shim_dma_base_addr, {off0, off1}, words};

  aligned_buf got{20};
  aligned_buf want{20};
  got.data.fill(0);
  want.data.fill(0);
  for (uint64_t value : {0x1000ULL, 0x5000ULL, 0x9000ULL}) {
    ctx.patch(id, got.data.data(), buf_size, value);
    legacy.patch(want.data.data(), value);
    check(got.data == want.data,
          what + ": bytes after patching with 0x" + std::to_string(value));
  }
}

static void
test_overlapping_sites_follow_legacy_order()
{
  expect_same_as_legacy_order(8, 8, "identical offsets");
  expect_same_as_legacy_order(8, 16, "partially overlapping windows");
}

// Internal addresses are patched once; no original is kept, so nothing is undone.
static void
test_non_arg_keeps_no_cache()
{
  auto t = two_site_table(schema::shim_dma_base_addr, 8, 96);
  patch_context ctx{t.group(0), 0};
  auto id = find_arg(ctx);

  aligned_buf got{10};
  ctx.patch(id, got.data.data(), buf_size, 0x1000, false);
  ctx.patch(id, got.data.data(), buf_size, 0x5000, false);

  aligned_buf want{10};
  for (uint64_t off : {8, 96}) {
    oracle::apply(schema::shim_dma_base_addr, want.data.data() + off, 0x1000, 0, 0, 0);
    oracle::apply(schema::shim_dma_base_addr, want.data.data() + off, 0x5000, 0, 0, 0);
  }
  check(got.data == want.data, "non-arg patches accumulate: the original words are not restored");
}

static void
test_move_keeps_descriptor_cache()
{
  auto t = two_site_table(schema::address_64, 8, 96);
  patch_context a{t.group(0), 0};
  auto id = find_arg(a);

  aligned_buf got{11};
  a.patch(id, got.data.data(), buf_size, 0x1000);
  patch_context b{std::move(a)};
  b.patch(id, got.data.data(), buf_size, 0x2000);

  aligned_buf want{11};
  for (uint64_t off : {8, 96})
    oracle::apply(schema::address_64, want.data.data() + off, 0x2000, 0, 0, 0);

  check(got.data == want.data, "a moved context keeps its cached descriptor words");
}

static void
test_find()
{
  patch_table t;
  auto add = [&](elf::buf_type ty, const char* section, const char* name, uint64_t off) {
    t.add(0, ty, section, name, schema::address_64, patch_site{off, 0, 0});
  };
  add(elf::buf_type::ctrltext, "", "in", 0);
  add(elf::buf_type::ctrltext, "", "1", 16);  // reachable by positional index
  add(elf::buf_type::ctrldata, "", "in", 32);
  add(elf::buf_type::ctrlpkt, ".ctrlpkt-a", "in", 0);
  add(elf::buf_type::ctrlpkt, ".ctrlpkt-b", "in", 0);

  patch_context ctx{t.group(0), 0};
  check(ctx.expected_patch_count() == 5, "find: one id per (type, section, name)");

  auto text = ctx.find("in", std::nullopt, elf::buf_type::ctrltext);
  auto data = ctx.find("in", std::nullopt, elf::buf_type::ctrldata);
  auto pa = ctx.find("in", std::nullopt, elf::buf_type::ctrlpkt, ".ctrlpkt-a");
  auto pb = ctx.find("in", std::nullopt, elf::buf_type::ctrlpkt, ".ctrlpkt-b");
  check(text && data && pa && pb, "find: every key resolves");
  check(text && data && *text != *data, "find: same name in different buffers gets different ids");
  check(pa && pb && *pa != *pb, "find: same name in different ctrlpkt sections gets different ids");

  check(!ctx.find("in", std::nullopt, elf::buf_type::ctrlpkt), "find: ctrlpkt needs its section id");
  check(!ctx.find("in", std::nullopt, elf::buf_type::ctrltext, ".ctrlpkt-a"),
        "find: a section id on a non-ctrlpkt buffer does not match");
  check(!ctx.find("missing", std::nullopt, elf::buf_type::ctrltext), "find: miss returns nullopt");

  auto by_index = ctx.find("unknown-name", 1U, elf::buf_type::ctrltext);
  auto one = ctx.find("1", std::nullopt, elf::buf_type::ctrltext);
  check(by_index && one && *by_index == *one,
        "find: positional index fallback");
  check(!ctx.find("unknown-name", 7U, elf::buf_type::ctrltext), "find: index miss returns nullopt");
  check(ctx.find("in", 7U, elf::buf_type::ctrltext) == text, "find: name wins over index");
}

static void
test_empty_group()
{
  patch_table t;
  patch_context ctx{t.group(42), 0};
  check(ctx.expected_patch_count() == 0, "empty group: no relocations");
  check(!ctx.find("x", 0U, elf::buf_type::ctrltext), "empty group: find misses");

  aligned_buf buf{12};
  check(throws<std::out_of_range>([&] { ctx.patch(reloc_id{0}, buf.data.data(), buf_size, 1); }),
        "empty group: any reloc_id is rejected");
}

static void
test_foreign_reloc_id_rejected()
{
  auto t = two_site_table(schema::address_64, 0, 16);
  patch_context ctx{t.group(0), 0};
  aligned_buf buf{13};
  check(throws<std::out_of_range>([&] { ctx.patch(reloc_id{5}, buf.data.data(), buf_size, 1); }),
        "reloc_id outside the group is rejected");
}

// Relocations of an unpatchable schema load fine and fail when patched.
static void
test_unsupported_schema()
{
  for (auto s : {schema::uc_dma_remote_ptr, schema::unknown}) {
    auto t = two_site_table(s, 0, 16);
    patch_context ctx{t.group(0), 0};
    auto id = ctx.find("arg", std::nullopt, elf::buf_type::ctrltext);
    check(id.has_value(), "unsupported schema: still resolvable");

    aligned_buf buf{14};
    aligned_buf orig{14};
    check(throws<std::runtime_error>([&] { ctx.patch(*id, buf.data.data(), buf_size, 1); }),
          "unsupported schema: patch throws");
    check(buf.data == orig.data, "unsupported schema: nothing written");
  }
}

static void
test_first_schema_wins()
{
  // Later relocations of a key reuse the first one's schema, as XRT does.
  patch_table t;
  t.add(0, elf::buf_type::ctrltext, {}, "arg", schema::address_64, patch_site{0, 0, 0});
  t.add(0, elf::buf_type::ctrltext, {}, "arg", schema::pl_ddr_64, patch_site{32, 0, 0});
  patch_context ctx{t.group(0), 0};
  aligned_buf got{15};
  ctx.patch(find_arg(ctx), got.data.data(), buf_size, 0x1000);

  aligned_buf want{15};
  oracle::apply(schema::address_64, want.data.data(), 0x1000, 0, 0, 0);
  oracle::apply(schema::address_64, want.data.data() + 32, 0x1000, 0, 0, 0);
  check(got.data == want.data, "a key keeps the schema of its first relocation");
}

////////////////////////////////////////////////////////////////
// patch_raw: stateless find-and-write on a buffer the caller owns
////////////////////////////////////////////////////////////////

static std::optional<aiebu::patch_result>
raw(const patch_table& t, uint8_t* buf, size_t size, std::string_view name,
    std::optional<uint32_t> index, uint64_t addr, uint64_t bias = 0)
{
  return patch_context::patch_raw(buf, size, t.group(0), name, index, addr,
                                  elf::buf_type::ctrltext, bias);
}

// Same bytes as the XRT encoders for every schema, with and without the bias.
static void
test_patch_raw_matches_oracle()
{
  const std::array<uint64_t, 2> biases = {0x80000000ULL, 0};
  // NOLINTBEGIN(hicpp-braces-around-statements)
  for (auto s : supported)
    for (auto bias : biases) {
      auto t = two_site_table(s, 8, 96, 0x40);
      aligned_buf got{30};
      aligned_buf want{30};
      auto res = raw(t, got.data.data(), buf_size, "arg", std::nullopt, 0x0000000123456780ULL, bias);
      for (uint64_t off : {8, 96})
        oracle::apply(s, want.data.data() + off, 0x0000000123456780ULL, 0x40, scalar_mask, bias);

      check(res.has_value(), std::string("patch_raw resolves: ") + name_of(s));
      check(got.data == want.data,
            std::string("patch_raw oracle match: ") + name_of(s) + " bias=" + std::to_string(bias));
    }
  // NOLINTEND(hicpp-braces-around-statements)
}

static void
test_patch_raw_ranges_match_patch()
{
  for (auto s : supported) {
    auto t = two_site_table(s, 8, 96);
    patch_context ctx{t.group(0), 0};
    aligned_buf a{31};
    aligned_buf b{31};
    auto via_ctx = ctx.patch(find_arg(ctx), a.data.data(), buf_size, 0x1000, false);
    auto via_raw = raw(t, b.data.data(), buf_size, "arg", std::nullopt, 0x1000);

    std::vector<aiebu::patch_range> want;
    for (auto r : via_ctx.ranges)
      want.push_back(r);

    std::vector<aiebu::patch_range> got;
    if (via_raw)
      for (auto r : via_raw->ranges)
        got.push_back(r);

    bool same = got.size() == want.size();
    for (size_t i = 0; same && i < got.size(); ++i)
      same = got[i].offset == want[i].offset && got[i].size == want[i].size;

    check(same, std::string("patch_raw reports the ranges patch() does: ") + name_of(s));
  }
}

// A miss is not an error: nullopt, and the buffer is not touched.
static void
test_patch_raw_miss()
{
  auto t = two_site_table(schema::address_64, 0, 16);
  aligned_buf buf{32};
  aligned_buf orig{32};

  check(!raw(t, buf.data.data(), buf_size, "missing", std::nullopt, 1), "patch_raw: unknown name misses");
  check(!raw(t, buf.data.data(), buf_size, "missing", 7U, 1), "patch_raw: unknown name and index miss");
  check(buf.data == orig.data, "patch_raw: a miss writes nothing");

  patch_table empty;
  check(!patch_context::patch_raw(buf.data.data(), buf_size, empty.group(5), "arg", 0U, 1,
                                  elf::buf_type::ctrltext),
        "patch_raw: a group without relocations misses");
  check(!patch_context::patch_raw(buf.data.data(), buf_size,
                                  static_cast<const aiebu::detail::group_table*>(nullptr), "arg",
                                  0U, 1, elf::buf_type::ctrltext),
        "patch_raw: a null group misses");
}

static void
test_patch_raw_index_fallback()
{
  patch_table t;
  t.add(0, elf::buf_type::ctrltext, {}, "1", schema::address_64, patch_site{16, 0, 0});
  aligned_buf got{33};
  auto res = raw(t, got.data.data(), buf_size, "not-the-name", 1U, 0x2000);
  check(res.has_value(), "patch_raw: positional index fallback resolves");

  aligned_buf want{33};
  oracle::apply(schema::address_64, want.data.data() + 16, 0x2000, 0, 0, 0);
  check(got.data == want.data, "patch_raw: positional index fallback writes the site");
}

// Failures are exceptions of the same kinds as patch(), and write nothing.
static void
test_patch_raw_failures()
{
  auto bounds = two_site_table(schema::address_64, 0, 100);
  aligned_buf buf{34};
  aligned_buf orig{34};
  check(throws<std::out_of_range>(
          [&] { raw(bounds, buf.data.data(), 107, "arg", std::nullopt, 0x1000); }),
        "patch_raw: too small a buffer throws out_of_range");
  check(buf.data == orig.data, "patch_raw: bounds failure writes nothing");

  patch_table misaligned;
  misaligned.add(0, elf::buf_type::ctrltext, {}, "arg", schema::scalar_32bit,
                 patch_site{3, 0, scalar_mask});
  check(throws<std::runtime_error>(
          [&] { raw(misaligned, buf.data.data(), buf_size, "arg", std::nullopt, 1); }),
        "patch_raw: misaligned scalar throws runtime_error");
  check(buf.data == orig.data, "patch_raw: alignment failure writes nothing");
  check(!throws<std::exception>(
          [&] { raw(misaligned, buf.data.data() + 1, buf_size - 1, "arg", std::nullopt, 1); }),
        "patch_raw: alignment is judged on the effective address");

  for (auto s : {schema::uc_dma_remote_ptr, schema::unknown}) {
    auto t = two_site_table(s, 0, 16);
    aligned_buf fresh{36};
    aligned_buf untouched{36};
    check(throws<std::runtime_error>(
            [&] { raw(t, fresh.data.data(), buf_size, "arg", std::nullopt, 1); }),
          "patch_raw: unpatchable schema throws runtime_error");
    check(fresh.data == untouched.data, "patch_raw: unpatchable schema writes nothing");
  }
}

// No state is kept between calls: a second patch is not undone first.
static void
test_patch_raw_is_stateless()
{
  auto t = two_site_table(schema::shim_dma_base_addr, 8, 96);
  aligned_buf got{35};
  aligned_buf want{35};
  raw(t, got.data.data(), buf_size, "arg", std::nullopt, 0x1000);
  raw(t, got.data.data(), buf_size, "arg", std::nullopt, 0x5000);
  for (uint64_t off : {8, 96}) {
    oracle::apply(schema::shim_dma_base_addr, want.data.data() + off, 0x1000, 0, 0, 0);
    oracle::apply(schema::shim_dma_base_addr, want.data.data() + off, 0x5000, 0, 0, 0);
  }
  check(got.data == want.data, "patch_raw patches accumulate: nothing is cached or restored");
}

int
main()
{
  try {
    test_schemas_match_oracle();
    test_sync_ranges();
    test_mixed_mask_scalar_skips_zero_mask_site();
    test_zero_mask_scalar_writes_nothing();
    test_bounds_all_or_nothing();
    test_alignment_uses_effective_address();
    test_alignment_ignored_for_zero_mask();
    test_alignment_sites_disagree();
    test_repatch_restores_original_words();
    test_overlapping_sites_follow_legacy_order();
    test_non_arg_keeps_no_cache();
    test_move_keeps_descriptor_cache();
    test_find();
    test_empty_group();
    test_foreign_reloc_id_rejected();
    test_unsupported_schema();
    test_first_schema_wins();
    test_patch_raw_matches_oracle();
    test_patch_raw_ranges_match_patch();
    test_patch_raw_miss();
    test_patch_raw_index_fallback();
    test_patch_raw_failures();
    test_patch_raw_is_stateless();
  }
  catch (const std::exception& ex) {
    std::cerr << "Error: " << ex.what() << "\n";
    return 1;
  }

  std::cout << (failures ? "FAILED" : "PASSED") << " (" << failures << " failures)\n";
  return failures ? 1 : 0;
}
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
