// SPDX-License-Identifier: MIT
// Copyright (C) 2024-2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef AIEBU_ELF_DATATYPE_NOTE_H_
#define AIEBU_ELF_DATATYPE_NOTE_H_

// Header-only helper: parse a DataTypes JSON payload and build the binary
// descriptor for the .note.xrt.datatypes ELF NOTE section.
//
// Binary layout (little-endian, matches xrt_datatypes_desc_t):
//   uint16_t version  = 1
//   uint16_t count    = number of unique datatype values
//   uint32_t flags    = 0  (reserved)
//   uint16_t data[count]  -- AMD AIE datatype enum values, sorted ascending
//
// Total descriptor size: 8 + 2 * count bytes.

#include "aiebu/aiebu_error.h"

#include <boost/property_tree/ptree.hpp>
#include <boost/property_tree/json_parser.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace aiebu {

// AMD AIE datatype enum values.
inline const std::unordered_map<std::string, uint16_t>& datatype_name_to_enum()
{
  static const std::unordered_map<std::string, uint16_t> s_map = {
    {"UNDEFINED",  0},
    {"INT1",       1},
    {"INT2",       2},
    {"INT4",       3},
    {"INT8",       4},
    {"INT16",      5},
    {"INT32",      6},
    {"FP8",        7},
    {"BF16",       8},
    {"BFLOAT16",   8},  // common alias for BF16
    {"FP16",       9},
    {"FLOAT16",    9},  // common alias for FP16
    {"FP32",      10},
    {"FLOAT",     10},  // common alias for FP32
    {"MXINT8",    11},
    {"BFP16",     12},
    {"MXFP4",     13},
    {"MXFP6",     14},
    {"MXFP8",     15},
    {"MX4",       16},
    {"MX6",       17},
    {"MX9",       18},
  };
  return s_map;
}

// Parse a DataTypes JSON payload (as raw bytes) and return the packed binary
// descriptor for the .note.xrt.datatypes ELF NOTE section.
//
// The JSON format expected:
// {
//   "version": 1,
//   "models": [
//     {
//       "id": 1,
//       "datatypes": ["INT4", "FP8"],         <-- preferred: array for multi-datatype models
//       "kernel_name": "DPU",
//       "instance_name": "DPU_0"
//     },
//     {
//       "id": 2,
//       "datatype": "BFLOAT16"               <-- also accepted: singular string
//     }
//   ]
// }
//
// Each model entry may carry multiple datatypes (e.g. IFM in INT4, weights in FP8).
// All values across all entries are deduplicated and sorted into one flat array in the NOTE.
// Returns an empty vector if the models array is absent or empty.
// Throws aiebu::error on unknown datatype string or malformed JSON.
inline std::vector<char>
build_datatypes_note_descriptor(const std::vector<uint8_t>& json_bytes)
{
  if (json_bytes.empty())
    return {};

  boost::property_tree::ptree pt;
  std::string json_str(reinterpret_cast<const char*>(json_bytes.data()), json_bytes.size());
  std::istringstream iss(json_str);
  try {
    boost::property_tree::read_json(iss, pt);
  } catch (const std::exception& e) {
    throw error(error::error_code::invalid_input,
                std::string("DataTypes JSON parse error: ") + e.what());
  }

  const auto& dt_map = datatype_name_to_enum();
  std::set<uint16_t> unique_datatypes;

  const auto& models_opt = pt.get_child_optional("models");
  if (!models_opt || models_opt->empty())
    return {};

  for (const auto& [unused, model] : models_opt.get()) {
    // Prefer "datatypes" (array) for multi-datatype-per-model; fall back to "datatype" (string).
    const auto& dts_opt = model.get_child_optional("datatypes");
    if (dts_opt) {
      if (!dts_opt->get_value<std::string>().empty()) {
        throw error(error::error_code::invalid_input,
                    "DataTypes: \"datatypes\" must be a JSON array "
                    "(e.g. [\"FP8\"]); use \"datatype\" (singular) for a single string");
      }
      for (const auto& [unused2, dt_node] : dts_opt.get()) {
        if (!unused2.empty()) {
          throw error(error::error_code::invalid_input,
                      "DataTypes: \"datatypes\" must be a JSON array");
        }
        auto dt_str = dt_node.get_value<std::string>();
        auto it = dt_map.find(dt_str);
        if (it == dt_map.end())
          throw error(error::error_code::invalid_input,
                      "DataTypes: unknown datatype \"" + dt_str + "\"");
        unique_datatypes.insert(it->second);
      }
    } else {
      std::string dt_str;
      try {
        dt_str = model.get<std::string>("datatype");
      } catch (const std::exception& e) {
        throw error(error::error_code::invalid_input,
                    std::string("DataTypes: model entry missing 'datatype' or 'datatypes' field: ") + e.what());
      }
      auto it = dt_map.find(dt_str);
      if (it == dt_map.end())
        throw error(error::error_code::invalid_input,
                    "DataTypes: unknown datatype \"" + dt_str + "\"");
      unique_datatypes.insert(it->second);
    }
  }

  if (unique_datatypes.empty())
    return {};

  // Build descriptor: version(u16) + count(u16) + flags(u32) + datatypes[count](u16 each)
  const uint16_t version = 1;
  const auto count   = static_cast<uint16_t>(unique_datatypes.size());
  const uint32_t flags   = 0;

  const size_t desc_size = 8 + 2 * count;
  std::vector<char> desc(desc_size, 0);

  size_t off = 0;
  std::memcpy(desc.data() + off, &version, sizeof(version)); off += 2;
  std::memcpy(desc.data() + off, &count,   sizeof(count));   off += 2;
  std::memcpy(desc.data() + off, &flags,   sizeof(flags));   off += 4;

  // unique_datatypes is a std::set — already sorted
  for (uint16_t val : unique_datatypes) {
    std::memcpy(desc.data() + off, &val, sizeof(val));
    off += 2;
  }

  return desc;
}

} // namespace aiebu

#endif // AIEBU_ELF_DATATYPE_NOTE_H_
