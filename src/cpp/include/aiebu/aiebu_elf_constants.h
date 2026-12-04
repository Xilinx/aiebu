// SPDX-License-Identifier: MIT
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.
#ifndef AIEBU_ELF_CONSTANTS_H_
#define AIEBU_ELF_CONSTANTS_H_

namespace aiebu {

// ============================================================================
// OS/ABI values for AIE architectures
// Values chosen with high Hamming distance for robustness against bit flips
// ============================================================================
constexpr unsigned char osabi_aie2ps_group = 0x46;  // 70 - Legacy group ELF (AIE2PS/AIE4 family)
constexpr unsigned char osabi_aie2p        = 0x45;  // 69 - AIE2P
constexpr unsigned char osabi_aie2ps       = 0x40;  // 64 - AIE2PS specific
constexpr unsigned char osabi_aie4         = 0x4B;  // 75 - AIE4
constexpr unsigned char osabi_aie4a        = 0x56;  // 86 - AIE4A
constexpr unsigned char osabi_aie4z        = 0x69;  // 105 - AIE4Z

}

#endif
