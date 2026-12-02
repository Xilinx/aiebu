// SPDX-License-Identifier: MIT
// Copyright (C) 2024-2025, Advanced Micro Devices, Inc. All rights reserved.

#ifndef _AIEBU_PREPROCESSOR_AIE2PS_PREPROCESSOR_INPUT_H_
#define _AIEBU_PREPROCESSOR_AIE2PS_PREPROCESSOR_INPUT_H_

#include <map>
#include "symbol.h"
#include "utils.h"
#include "file_utils.h"
#include "preprocessor_input.h"
#include "logger.h"
#include <boost/format.hpp>
#include <boost/property_tree/json_parser.hpp>

namespace aiebu {

class asm_preprocessor_input : public preprocessor_input
{
protected:
  constexpr static uint32_t MAX_ARG_INDEX = 512; // approximated value 512 to limit the number of arguments in XRT kernel call

  constexpr static uint64_t RANGE_32BIT = 0xFFFFFFFF; // Max value supported in 32bit elf supported
  // For transaction buffer flow. In Xclbin kernel argument, actual argument start from 3,
  // 0th is opcode, 1st is instruct buffer, 2nd is instruct buffer size.
  constexpr static uint32_t ARG_OFFSET = 0;

  std::vector<std::string> m_libpaths;
  std::vector<std::string> m_flags;
  const file_artifact* m_artifacts = nullptr;
  uint32_t m_control_packet_index = 0xFFFFFFFF;
  uint32_t m_control_packet_offset_correction = 8;
  std::string m_source_filename = default_source_filename;
  enum class offset_type {
    CONTROL_PACKET,
    COALESED_BUFFER
  };

  symbol::patch_schema control_packet_patching = symbol::patch_schema::control_packet_57;
  std::map<uint32_t, std::string> m_ctrlpkt_id_map;
 
  void aiecompiler_json_parser(const boost::property_tree::ptree& pt);
  void dmacompiler_json_parser(const boost::property_tree::ptree& pt);
  void readmetajson(std::istream& patch_json);
  void extract_control_packet_patch(const std::string& name, const uint32_t arg_index, const boost::property_tree::ptree& _pt);
  void extract_coalesed_buffers(const std::string& name, const boost::property_tree::ptree& _pt);
  void validate_json(uint64_t offset, uint64_t size, uint32_t arg_index, offset_type type) const;
  void patch_ctrl57_addend(std::vector<char>& buf, uint32_t offset, uint64_t addend) const;
  virtual void patch_ctrlpkt_addend(std::vector<char>& buf, uint32_t offset, uint64_t addend) const;
  virtual const char* control_packet_patch_schema_name() const { return "control_packet_57"; }

public:
  asm_preprocessor_input() = default;
  asm_preprocessor_input(const asm_preprocessor_input& rhs) = default;
  asm_preprocessor_input& operator=(const asm_preprocessor_input& rhs) = default;
  asm_preprocessor_input(asm_preprocessor_input &&s) = default;
  asm_preprocessor_input& operator=(asm_preprocessor_input&& rhs) = default;
  const std::vector<std::string>& get_include_paths() const { return m_libpaths; }
  uint32_t get_control_packet_index() const { return m_control_packet_index; }
  const std::string& get_source_filename() const { return m_source_filename; }
  void set_source_filename(const std::string& name) { m_source_filename = name; }
  const std::vector<std::string>& get_flags() const { return m_flags; }
  const file_artifact* get_artifacts() const { return m_artifacts; }
  virtual void set_args(const std::vector<char>& control_code,
                        const std::vector<char>& patch_json,
                        const std::vector<char>& /*buffer2*/,
                        const std::vector<std::string>& flags,
                        const std::vector<std::string>& libpaths,
                        const std::map<uint32_t, std::vector<char> >& /*ctrlpkt*/,
                        const file_artifact* artifacts = nullptr) override
  {
    m_libpaths = libpaths;
    m_flags = flags;
    m_data["control_code"] = control_code;
    m_artifacts = artifacts;
    if (patch_json.size() !=0 )
    {
      vector_streambuf vsb(patch_json);
      std::istream elf_stream(&vsb);
      readmetajson(elf_stream);
    }
  }

  std::vector<char> &get_ctrlcode_data()
  {
    return get_data("control_code");
  }

  std::map<std::string, std::vector<char>>& get_controlpkt()
  {
    return m_controlpkt;
  }

  std::map<uint32_t, std::string>& get_ctrlpkt_id_map()
  {
    return m_ctrlpkt_id_map;
  }

  // Returns the expected target architecture for verification against .target directive
  virtual std::string get_expected_target() const = 0;
};

class aie2ps_preprocessor_input : public asm_preprocessor_input
{
public:
  aie2ps_preprocessor_input() { control_packet_patching = symbol::patch_schema::control_packet_57;}

  std::string get_expected_target() const override { return "aie2ps"; }
};

class asm_config_preprocessor_input : public preprocessor_input
{
  const file_artifact* m_artifacts = nullptr;
protected: // NOLINT
  std::map<std::string, std::map<std::string, std::shared_ptr<asm_preprocessor_input>>> m_preprocessor_input;
  global_custom_section_storage m_global_custom_sections;
  std::vector<uint8_t> m_datatypes_json; // raw bytes of DataTypes JSON (extracted from customer_section)

public:
  const std::map<std::string, std::map<std::string, std::shared_ptr<asm_preprocessor_input>>>&
  get_kernel_map() const { return m_preprocessor_input; }

  const std::map<std::string, std::vector<uint8_t>>& get_global_custom_sections() const
  {
    return m_global_custom_sections.map();
  }

  const std::vector<uint8_t>& get_datatypes_json() const
  {
    return m_datatypes_json;
  }

  void add_instance(const std::string& kernel,
                    const boost::property_tree::ptree& pinstance,
                    const std::vector<std::string>& flags,
                    const std::vector<std::string>& paths)
  {

    for (const auto& [unused, pic] : pinstance)
    {
      auto tname = pic.get<std::string>("id");
      auto ccode_file_name = pic.get<std::string>("ctrl_code_file");
      auto patch_json_file = pic.get<std::string>("patch_info_file", "");

      std::vector<char> ccode;
      std::vector<char> jdata;      
      ccode = m_artifacts->get(ccode_file_name, paths);
      if (!patch_json_file.empty())
        jdata = m_artifacts->get(patch_json_file, paths);

      add_preprocessor_input(kernel, tname, ccode_file_name, ccode, jdata, flags, paths, m_artifacts);
    }
  }

  // Extract the DataTypes customer_section JSON bytes from the config ptree,
  // if present.  This entry is special: it is consumed at assemble time and
  // emitted as a NOTE, not as a raw PROGBITS section.
  std::vector<uint8_t> parse_datatypes_section(const boost::property_tree::ptree& pt,
                                                const std::vector<std::string>& paths)
  {
    const auto& pt_custom = pt.get_child_optional("custom_section");
    if (!pt_custom)
      return {};
    for (const auto& [unused, section] : pt_custom.get()) {
      auto section_name = section.get<std::string>("section_name");
      if (section_name == "DataTypes") {
        auto section_path = section.get<std::string>("path");
        try {
          if (!m_artifacts)
            throw error(error::error_code::invalid_input, "artifacts is null");
          std::vector<char> raw = m_artifacts->get(section_path, paths);
          return std::vector<uint8_t>(raw.begin(), raw.end());
        } catch (const std::exception& e) {
          throw error(error::error_code::invalid_input,
                      "DataTypes customer_section: error reading \"" + section_path +
                      "\": " + e.what());
        }
      }
    }
    return {};
  }

  void parse_config_json(std::istream& patch_json,
                         const std::vector<std::string>& flags,
                         const std::vector<std::string>& paths)
  {
    boost::property_tree::ptree pt;
    boost::property_tree::read_json(patch_json, pt);

    // Extract DataTypes customer_section before the opaque custom_sections parse.
    m_datatypes_json = parse_datatypes_section(pt, paths);

    // Parse global-level custom_section (DataTypes excluded from the map below)
    auto raw_custom = parse_custom_sections(pt, paths, m_artifacts);
    raw_custom.erase("DataTypes");
    m_global_custom_sections.assign(std::move(raw_custom));

    const auto& pt_xrt_kernel_instance = pt.get_child_optional("xrt-kernels");
    if (!pt_xrt_kernel_instance) {
      log_warn() << "xrt-kernels instance not found, returning\n";
      return;
    }
    const auto& p_xrt_kernel_instance = pt_xrt_kernel_instance.get();
    for (const auto& [unused, ctrlcode] : p_xrt_kernel_instance)
    {
      //const auto& ctrlcode = pt_ctrlcode.second;
      //get mangled kernel name
      function func;
      func.name = ctrlcode.get<std::string>("name");
      for (const auto& item : ctrlcode.get_child("arguments")) {
        func.arguments.emplace_back(item.second.get<std::string>("name"),
                                    item.second.get<std::string>("type"),
                                    item.second.get<std::string>("offset"));
      }
      std::string mangled_name = mangle_function_name(func);
      //std::cout << "Mangled Function Name: " << mangled_name << std::endl;

      const auto& pt_pdis = ctrlcode.get_child_optional("PDIs");
      if (pt_pdis)
        throw error(error::error_code::invalid_asm, "PDIs section should not be present for json with controlcode in asm format\n");

      const auto& pt_instance = ctrlcode.get_child_optional("instance");
      if (pt_instance) {
        const auto& pinstance = pt_instance.get();
        add_instance(mangled_name, pinstance, flags, paths);
      } else {
        log_warn() << "instance not found\n";
      }
    }
  }

  void set_args(const std::vector<char>& /*control_code*/,
                const std::vector<char>& patch_json,
                const std::vector<char>& /*buffer2*/,
                const std::vector<std::string>& libs,
                const std::vector<std::string>& libpaths,
                const std::map<uint32_t, std::vector<char> >& /*ctrlpkt*/,
                const file_artifact* artifacts = nullptr) override
  {
    if (patch_json.size() !=0)
    {
      m_artifacts = artifacts;
      vector_streambuf vsb(patch_json);
      std::istream elf_stream(&vsb);
      parse_config_json(elf_stream, libs, libpaths);
    }
  }

  virtual void add_preprocessor_input(const std::string& /*kernel*/,
                                      const std::string& /*instance*/,
                                      const std::string& /*source_filename*/,
                                      const std::vector<char>& /*control_code*/,
                                      const std::vector<char>& /*patch_json*/,
                                      const std::vector<std::string>& /*flags*/,
                                      const std::vector<std::string>& /*paths*/,
                                      const file_artifact* artifacts) = 0;

  ~asm_config_preprocessor_input() override = default;
};

template <typename T>
class controlcode_config_preprocessor_input : public asm_config_preprocessor_input
{
public:
  void add_preprocessor_input(const std::string& kernel,
                              const std::string& instance,
                              const std::string& source_filename,
                              const std::vector<char>& control_code,
                              const std::vector<char>& patch_json,
                              const std::vector<std::string>& flags,
                              const std::vector<std::string>& paths,
                              const file_artifact* artifacts) override
  {
    auto input = std::make_shared<T>();
    input->set_source_filename(source_filename);
    input->set_args(control_code, patch_json, {}, flags, paths, {}, artifacts);
    m_preprocessor_input[kernel][instance] = input;
  }
};

}
#endif //_AIEBU_PREPROCESSOR_AIE2PS_PREPROCESSOR_INPUT_H_
