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

#include "aiebu/aie_datatype.h"
#include "aiebu/aiebu_error.h"

#include <boost/property_tree/ptree.hpp>
#include <boost/property_tree/json_parser.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace aiebu {

// Return a copy of s with every character uppercased (for case-insensitive lookup).
inline std::string datatype_str_to_upper(std::string s)
{
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return s;
}

// Map from (uppercased) datatype name string to aie_datatype enum value.
inline const std::unordered_map<std::string, aie_datatype>& datatype_name_to_enum()
{
  // NOLINTNEXTLINE(cert-err58-cpp,bugprone-dynamic-static-initializers)
  static const std::unordered_map<std::string, aie_datatype> s_map = {
    {"UNDEFINED", aie_datatype::UNDEFINED},
    {"INT1",      aie_datatype::INT1},
    {"INT2",      aie_datatype::INT2},
    {"INT4",      aie_datatype::INT4},
    {"INT8",      aie_datatype::INT8},
    {"INT16",     aie_datatype::INT16},
    {"INT32",     aie_datatype::INT32},
    {"FP8",       aie_datatype::FP8},
    {"BF16",      aie_datatype::BF16},
    {"BFLOAT16",  aie_datatype::BF16},   // common alias
    {"FP16",      aie_datatype::FP16},
    {"FLOAT16",   aie_datatype::FP16},   // common alias
    {"FP32",      aie_datatype::FP32},
    {"FLOAT",     aie_datatype::FP32},   // common alias
    {"MXINT8",    aie_datatype::MXINT8},
    {"BFP16",     aie_datatype::BFP16},
    {"MXFP4",     aie_datatype::MXFP4},
    {"MXFP6",     aie_datatype::MXFP6},
    {"MXFP8",     aie_datatype::MXFP8},
    {"MX4",       aie_datatype::MX4},
    {"MX6",       aie_datatype::MX6},
    {"MX9",       aie_datatype::MX9},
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
// Throws aiebu::error on unknown datatype string, malformed JSON, or a model entry
// that carries neither "datatypes" nor "datatype".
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

  constexpr int k_supported_version = 1;
  const auto json_version = pt.get<int>("version", 0);
  if (json_version != k_supported_version) {
    throw error(error::error_code::invalid_input,
                "DataTypes JSON: unsupported version " + std::to_string(json_version) +
                " (expected 1)");
  }

  const auto& dt_map = datatype_name_to_enum();
  std::set<aie_datatype> unique_datatypes;

  // Helper: look up one uppercased datatype string and insert into the dedup set.
  const auto insert_datatype = [&](const std::string& raw_str) {
    auto dt_str = datatype_str_to_upper(raw_str);
    auto it = dt_map.find(dt_str);
    if (it == dt_map.end())
      throw error(error::error_code::invalid_input,
                  "DataTypes: unknown datatype \"" + raw_str + "\"");
    unique_datatypes.insert(it->second);
  };

  const auto& models_opt = pt.get_child_optional("models");
  if (!models_opt || models_opt->empty())
    return {};

  for (const auto& [/*key*/unused, model] : models_opt.get()) {
    (void)unused;
    const auto& dts_opt  = model.get_child_optional("datatypes");
    const auto& dt_s_opt = model.get_child_optional("datatype");

    // Every model entry in the datatype json must carry either one
    // of these two "datatypes" or "datatype" entries, else reject it.
    if (!dts_opt && !dt_s_opt) {
      throw error(error::error_code::invalid_input,
                  "DataTypes: model entry has neither \"datatypes\" (array) nor "
                  "\"datatype\" (string) key");
    }

    // Reject a model entry that carries both keys.
    if (dts_opt && dt_s_opt) {
      throw error(error::error_code::invalid_input,
                  "DataTypes: model entry has both \"datatypes\" (array) and "
                  "\"datatype\" (singular) — use only one per model entry");
    }

    if (dts_opt) {
      if (!dts_opt->get_value<std::string>().empty()) {
        throw error(error::error_code::invalid_input,
                    "DataTypes: \"datatypes\" must be a JSON array "
                    "(e.g. [\"FP8\"]); use \"datatype\" (singular) for a single string");
      }
      for (const auto& [/*key*/unused2, dt_node] : dts_opt.get()) {
        if (!unused2.empty()) {
          throw error(error::error_code::invalid_input,
                      "DataTypes: \"datatypes\" must be a JSON array");
        }
        insert_datatype(dt_node.get_value<std::string>());
      }
    } else {
      insert_datatype(dt_s_opt->get_value<std::string>());
    }
  }

  if (unique_datatypes.empty())
    return {};

  // Build descriptor: version(u16) + count(u16) + flags(u32) + datatypes[count](u16 each)
  const auto version = uint16_t{1};
  const auto count   = static_cast<uint16_t>(unique_datatypes.size());
  const auto flags   = uint32_t{0}; // NOLINT(cppcoreguidelines-avoid-magic-numbers)

  const size_t desc_size = sizeof(version) + sizeof(count) + sizeof(flags) +
                           static_cast<size_t>(count) * sizeof(uint16_t);
  std::vector<char> desc(desc_size, 0);

  size_t off = 0;
  std::memcpy(desc.data() + off, &version, sizeof(version)); off += sizeof(version);
  std::memcpy(desc.data() + off, &count,   sizeof(count));   off += sizeof(count);
  std::memcpy(desc.data() + off, &flags,   sizeof(flags));   off += sizeof(flags);

  // unique_datatypes is a std::set<aie_datatype> — already sorted by enum value
  for (aie_datatype dt : unique_datatypes) {
    const auto val = static_cast<uint16_t>(dt);
    std::memcpy(desc.data() + off, &val, sizeof(val));
    off += sizeof(val);
  }

  return desc;
}

} // namespace aiebu

#endif // AIEBU_ELF_DATATYPE_NOTE_H_
