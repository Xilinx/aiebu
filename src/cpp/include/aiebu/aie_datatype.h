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

} // namespace aiebu

#endif // AIEBU_AIE_DATATYPE_H_
