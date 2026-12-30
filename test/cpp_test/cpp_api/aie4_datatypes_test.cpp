// SPDX-License-Identifier: MIT
// Copyright (C) 2024-2026, Advanced Micro Devices, Inc. All rights reserved.
//
// Test: .note.xrt.datatypes ELF NOTE section
//
// Verifies that:
// 1. When a DataTypes customer_section is present in config.json, the assembled
//    ELF contains a .note.xrt.datatypes NOTE with the correct deduped AMD AIE enum values.
// 2. When no DataTypes section is present, get_datatypes() returns an empty vector.
// 3. An unknown datatype string in datatypes.json throws aiebu::error.
// 4. A model entry with no "datatypes"/"datatype" key (e.g. a typo) throws aiebu::error.
//
// Usage:
//   aie4_datatypes_cpp <testcase_path>
//   where <testcase_path> contains config.json, ctrlcode.asm, datatypes.json
//
// Run as: aie4_datatypes_cpp test/cpp_test/aie4/datatypes_note

#include "aiebu/aiebu_assembler.h"
#include "aiebu/aiebu_error.h"
#include "aiebu/aie_datatype.h"
#include "aiebu/elf.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

static std::vector<char> read_file(const std::string& path)
{
  if (!std::filesystem::exists(path))
    throw std::runtime_error("File not found: " + path);
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

static bool run_test(const std::string& testcase_path)
{
  bool all_ok = true;

  // --- Test 1: DataTypes section present, dedup + sort ---
  {
    std::cout << "[TEST 1] DataTypes NOTE written and read back correctly\n";
    std::vector<char> config_json = read_file(testcase_path + "/config.json");
    std::vector<char> ctrlcode    = read_file(testcase_path + "/ctrlcode.asm");
    std::vector<char> datatypes   = read_file(testcase_path + "/datatypes.json");

    aiebu::file_artifact resolver;
    resolver.add_vfile("ctrlcode.asm", ctrlcode);
    resolver.add_vfile("datatypes.json", datatypes);

    try {
      auto as = aiebu::aiebu_assembler(
          aiebu::aiebu_assembler::buffer_type::aie2ps_config,
          config_json, resolver, {"disabledump"});

      auto elf_bytes = as.get_elf();
      aiebu::elf e(elf_bytes.data(), elf_bytes.size());

      auto dts = e.get_datatypes();

      // datatypes.json:
      //   model 1: datatypes=["INT4"(3), "FP8"(7)]  -- array form, multi-datatype
      //   model 2: datatype="INT4"(3)                -- singular form, duplicate
      // After dedup+sort: [3(INT4), 7(FP8)]
      if (dts.size() != 2) {
        std::cerr << "  FAIL: expected 2 datatypes, got " << dts.size() << "\n";
        all_ok = false;
      } else if (dts[0] != aiebu::aie_datatype::int4 || dts[1] != aiebu::aie_datatype::fp8) {
        std::cerr << "  FAIL: expected [INT4, FP8]\n";
        all_ok = false;
      } else {
        std::cout << "  PASS: datatypes = [INT4, FP8]\n";
      }
    } catch (const aiebu::error& ex) {
      std::cerr << "  FAIL: unexpected aiebu::error: " << ex.what() << "\n";
      all_ok = false;
    } catch (const std::exception& ex) {
      std::cerr << "  FAIL: unexpected exception: " << ex.what() << "\n";
      all_ok = false;
    }
  }

  // --- Test 2: No DataTypes section → get_datatypes() returns empty ---
  {
    std::cout << "[TEST 2] No DataTypes section → get_datatypes() empty\n";
    // Build a minimal config.json without customer_section
    const std::string no_dt_config = R"({
  "xrt-kernels": [{
    "name": "DPU",
    "arguments": [{"name": "arg0", "type": "char *", "offset": "0x00"}],
    "instance": [{"id": "dpu", "ctrl_code_file": "ctrlcode.asm"}]
  }]
})";
    std::vector<char> config_json_no_dt(no_dt_config.begin(), no_dt_config.end());
    std::vector<char> ctrlcode = read_file(testcase_path + "/ctrlcode.asm");

    aiebu::file_artifact resolver;
    resolver.add_vfile("ctrlcode.asm", ctrlcode);

    try {
      auto as = aiebu::aiebu_assembler(
          aiebu::aiebu_assembler::buffer_type::aie2ps_config,
          config_json_no_dt, resolver, {"disabledump"});

      auto elf_bytes = as.get_elf();
      aiebu::elf e(elf_bytes.data(), elf_bytes.size());

      auto dts = e.get_datatypes();
      if (!dts.empty()) {
        std::cerr << "  FAIL: expected empty, got " << dts.size() << " entries\n";
        all_ok = false;
      } else {
        std::cout << "  PASS: no datatypes section → empty vector\n";
      }
    } catch (const aiebu::error& ex) {
      std::cerr << "  FAIL: unexpected aiebu::error: " << ex.what() << "\n";
      all_ok = false;
    } catch (const std::exception& ex) {
      std::cerr << "  FAIL: unexpected exception: " << ex.what() << "\n";
      all_ok = false;
    }
  }

  // --- Test 3: Unknown datatype string → throws aiebu::error at assemble time ---
  {
    std::cout << "[TEST 3] Unknown datatype string throws aiebu::error\n";
    const std::string bad_dt_json = R"({"version":1,"models":[{"id":1,"datatypes":["INT4","BOGUSTYPE"]}]})";
    std::vector<char> bad_dt(bad_dt_json.begin(), bad_dt_json.end());

    const std::string config_with_dt = R"({
  "custom_section": [{"section_name": "DataTypes", "path": "bad_dt.json"}],
  "xrt-kernels": [{
    "name": "DPU",
    "arguments": [{"name": "arg0", "type": "char *", "offset": "0x00"}],
    "instance": [{"id": "dpu", "ctrl_code_file": "ctrlcode.asm"}]
  }]
})";
    std::vector<char> config_json_bad(config_with_dt.begin(), config_with_dt.end());
    std::vector<char> ctrlcode = read_file(testcase_path + "/ctrlcode.asm");

    aiebu::file_artifact resolver;
    resolver.add_vfile("ctrlcode.asm", ctrlcode);
    resolver.add_vfile("bad_dt.json", bad_dt);

    try {
      auto as = aiebu::aiebu_assembler(
          aiebu::aiebu_assembler::buffer_type::aie2ps_config,
          config_json_bad, resolver, {"disabledump"});
      (void)as.get_elf();
      std::cerr << "  FAIL: expected aiebu::error for unknown datatype, got none\n";
      all_ok = false;
    } catch (const aiebu::error& ex) {
      std::cout << "  PASS: got expected error: " << ex.what() << "\n";
    } catch (const std::exception& ex) {
      std::cerr << "  FAIL: got unexpected exception type: " << ex.what() << "\n";
      all_ok = false;
    }
  }

  // --- Test 4: Model entry with typo'd key → throws aiebu::error ---
  {
    std::cout << "[TEST 4] Model entry with no datatype key (typo) throws aiebu::error\n";
    // "datatyp" is a typo — neither "datatypes" nor "datatype" is present
    const std::string typo_dt_json = R"({"version":1,"models":[{"id":1,"datatyp":"INT4"}]})";
    std::vector<char> typo_dt(typo_dt_json.begin(), typo_dt_json.end());

    const std::string config_with_dt = R"({
  "custom_section": [{"section_name": "DataTypes", "path": "typo_dt.json"}],
  "xrt-kernels": [{
    "name": "DPU",
    "arguments": [{"name": "arg0", "type": "char *", "offset": "0x00"}],
    "instance": [{"id": "dpu", "ctrl_code_file": "ctrlcode.asm"}]
  }]
})";
    std::vector<char> config_json_typo(config_with_dt.begin(), config_with_dt.end());
    std::vector<char> ctrlcode = read_file(testcase_path + "/ctrlcode.asm");

    aiebu::file_artifact resolver;
    resolver.add_vfile("ctrlcode.asm", ctrlcode);
    resolver.add_vfile("typo_dt.json", typo_dt);

    try {
      auto as = aiebu::aiebu_assembler(
          aiebu::aiebu_assembler::buffer_type::aie2ps_config,
          config_json_typo, resolver, {"disabledump"});
      (void)as.get_elf();
      std::cerr << "  FAIL: expected aiebu::error for missing datatype key, got none\n";
      all_ok = false;
    } catch (const aiebu::error& ex) {
      std::cout << "  PASS: got expected error: " << ex.what() << "\n";
    } catch (const std::exception& ex) {
      std::cerr << "  FAIL: got unexpected exception type: " << ex.what() << "\n";
      all_ok = false;
    }
  }

  // --- Test 5: to_aie_datatype() name lookup ---
  {
    std::cout << "[TEST 5] to_aie_datatype() is case-insensitive, knows aliases, rejects unknown\n";
    const bool ok = aiebu::to_aie_datatype("INT8") == aiebu::aie_datatype::int8
                 && aiebu::to_aie_datatype("bf16") == aiebu::aie_datatype::bf16
                 && aiebu::to_aie_datatype("Float") == aiebu::aie_datatype::fp32
                 && aiebu::to_aie_datatype("MX9") == aiebu::aie_datatype::mx9
                 && !aiebu::to_aie_datatype("INT")
                 && !aiebu::to_aie_datatype("");
    if (ok)
      std::cout << "  PASS\n";
    else {
      std::cerr << "  FAIL: to_aie_datatype returned an unexpected result\n";
      all_ok = false;
    }
  }

  return all_ok;
}

int main(int argc, char** argv)
try {
  if (argc != 2) {
    std::cerr << "Usage: " << argv[0] << " <testcase_path>\n";
    return 1;
  }

  bool ok = run_test(argv[1]);
  if (ok)
    std::cout << "\nAll datatypes tests PASSED\n";
  else
    std::cerr << "\nSome datatypes tests FAILED\n";
  return ok ? 0 : 1;
}
catch (const std::exception& ex) {
  std::cerr << "FATAL: unhandled exception: " << ex.what() << "\n";
  return 1;
}
