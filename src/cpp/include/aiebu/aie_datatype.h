// SPDX-License-Identifier: MIT
// Copyright (C) 2024-2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef AIEBU_AIE_DATATYPE_H_
#define AIEBU_AIE_DATATYPE_H_

#include <cstdint>

namespace aiebu {

// AMD AIE datatype enum.
//
// Identifies the numeric format used by an AI model's tensors (IFM, weights,
// outputs).  These values are embedded in the .note.xrt.datatypes ELF NOTE section 
//
enum class aie_datatype : uint16_t {
  UNDEFINED = 0,
  INT1      = 1,
  INT2      = 2,
  INT4      = 3,
  INT8      = 4,
  INT16     = 5,
  INT32     = 6,
  FP8       = 7,
  BF16      = 8,
  FP16      = 9,
  FP32      = 10,
  MXINT8    = 11,
  BFP16     = 12,
  MXFP4     = 13,
  MXFP6     = 14,
  MXFP8     = 15,
  MX4       = 16,
  MX6       = 17,
  MX9       = 18,
};

} // namespace aiebu

#endif // AIEBU_AIE_DATATYPE_H_
