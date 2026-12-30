// SPDX-License-Identifier: MIT
// Copyright (C) 2024-2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef AIEBU_AIE_DATATYPE_H_
#define AIEBU_AIE_DATATYPE_H_

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace aiebu {

// AMD AIE datatype enum.
//
// Identifies the numeric format used by an AI model's tensors (IFM, weights,
// outputs).  These values are embedded in the .note.xrt.datatypes ELF NOTE section 
//
enum class aie_datatype : uint16_t {
  undefined = 0,
  int1      = 1,
  int2      = 2,
  int4      = 3,
  int8      = 4,
  int16     = 5,
  int32     = 6,
  fp8       = 7,
  bf16      = 8,
  fp16      = 9,
  fp32      = 10,
  mxint8    = 11,
  bfp16     = 12,
  mxfp4     = 13,
  mxfp6     = 14,
  mxfp8     = 15,
  mx4       = 16,
  mx6       = 17,
  mx9       = 18,
};

// Returns the datatype named by name (case-insensitive), or std::nullopt
// if the name is not recognized.  Accepts the canonical upper case names
// (UNDEFINED, INT1 ... MX9) plus the common aliases BFLOAT16, FLOAT16, FLOAT.
inline std::optional<aie_datatype>
to_aie_datatype(std::string_view name)
{
  using entry = std::pair<std::string_view, aie_datatype>;
  static constexpr entry names[] = {
    {"UNDEFINED", aie_datatype::undefined},
    {"INT1",      aie_datatype::int1},
    {"INT2",      aie_datatype::int2},
    {"INT4",      aie_datatype::int4},
    {"INT8",      aie_datatype::int8},
    {"INT16",     aie_datatype::int16},
    {"INT32",     aie_datatype::int32},
    {"FP8",       aie_datatype::fp8},
    {"BF16",      aie_datatype::bf16},
    {"BFLOAT16",  aie_datatype::bf16},
    {"FP16",      aie_datatype::fp16},
    {"FLOAT16",   aie_datatype::fp16},
    {"FP32",      aie_datatype::fp32},
    {"FLOAT",     aie_datatype::fp32},
    {"MXINT8",    aie_datatype::mxint8},
    {"BFP16",     aie_datatype::bfp16},
    {"MXFP4",     aie_datatype::mxfp4},
    {"MXFP6",     aie_datatype::mxfp6},
    {"MXFP8",     aie_datatype::mxfp8},
    {"MX4",       aie_datatype::mx4},
    {"MX6",       aie_datatype::mx6},
    {"MX9",       aie_datatype::mx9},
  };

  const auto same_name = [name](const entry& e) {
    return std::equal(name.begin(), name.end(), e.first.begin(), e.first.end(),
                      [](unsigned char a, unsigned char b) { return std::toupper(a) == b; });
  };

  const auto it = std::find_if(std::begin(names), std::end(names), same_name);
  if (it == std::end(names))
    return std::nullopt;

  return it->second;
}

} // namespace aiebu

#endif // AIEBU_AIE_DATATYPE_H_
