// SPDX-License-Identifier: MIT
// Copyright (C) 2024-2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef AIEBU_ELF_AIE_ELF_CONSTANTS_H_
#define AIEBU_ELF_AIE_ELF_CONSTANTS_H_

#include "aiebu/aiebu_elf_constants.h"
#include "elfio/elfio.hpp"

namespace aiebu {

// ============================================================================
// ELF ABI Version values
// Encoding: upper nibble = major version, lower nibble = minor version
// ============================================================================
constexpr unsigned char elf_version_legacy        = 0x02;  // 0.2 - Non-config (all architectures)
constexpr unsigned char elf_version_legacy_config = 0x03;  // 0.3 - Legacy config (aie2ps/aie4 without .target)
constexpr unsigned char elf_version_aie2p_config  = 0x10;  // 1.0 - Legacy AIE2P config (read-only, no longer written)
constexpr unsigned char elf_version_config_v1     = 0x20;  // 2.0 - Config with .target (older format, backward-compat)
constexpr unsigned char elf_version_config        = 0x21;  // 2.1 - Config with .target or aie2/aie2p config

// ============================================================================
// ELF machine type and note types for AIE coredump
// ============================================================================
constexpr ELFIO::Elf_Half em_aiectrlcode = 269;
constexpr ELFIO::Elf_Word nt_aie_dump_hdr = 0x1000;
inline constexpr const char* nt_name_core        = "CORE";
inline constexpr const char* nt_name_amdaie_core = "AMDAIE_CORE";

// ============================================================================
// Coredump load sizes per AIE architecture family
// ============================================================================
constexpr uint32_t coredump_load_size_aie2p  = 0x03000000U;  // 48 MB
constexpr uint32_t coredump_load_size_aie2ps = 0x01B00000U;  // 27 MB (same as aie4 family)
constexpr uint32_t coredump_load_size_aie4   = 0x01B00000U;  // 27 MB

}
#endif // AIEBU_ELF_AIE_ELF_CONSTANTS_H_
