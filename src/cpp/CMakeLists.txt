# SPDX-License-Identifier: MIT
# Copyright (C) 2024-2026, Advanced Micro Devices, Inc. All rights reserved.

# In arm compiler we dont have static libs so not building utility
if (AIEBU_NATIVE_BUILD OR ${CMAKE_SYSTEM_PROCESSOR} STREQUAL ARM64)
  add_subdirectory(utils)
endif()

add_library(aiebu_library_objects OBJECT
  analyzer/reporter.cpp
  analyzer/transaction.cpp
  analyzer/packets.cpp
  analyzer/passmanager.cpp
  analyzer/aie2p_passes.cpp
  assembler/aiebu_assembler.cpp
  assembler/assembler.cpp
  common/aiebu_error.cpp
  common/writer.cpp
  common/assembler_state.cpp
  common/utils.cpp
  common/build_info.cpp
  common/file_utils.cpp
  elf/elf_compression.cpp
  elf/elf_decompress.cpp
  elf/elfwriter.cpp
  elf/coredump_elfwriter.cpp
  elf/elf_reader.cpp
  elf/patch_table.cpp
  elf/patch_context.cpp
  preprocessor/aie2/aie2_blob_preprocessor_input.cpp
  preprocessor/aie2/aie2_asm_preprocessor_input.cpp
  preprocessor/asm/asm_parser.cpp
  preprocessor/asm/hintmap_bitset.cpp
  ops/ops.cpp
  disassembler/disassembler.cpp
  disassembler/disassembler_merged.cpp
  analyzer/transform_manager.cpp
  common/${AIEBU_OS_SOURCE_DIR}/metrics.cpp
  tools/debug_tools.cpp
  tools/trace_probe.cpp
  tools/opcode_information.cpp
  encoder/aie2ps/dwarf_writer.cpp
  tools/dwarf_reader.cpp
  )

# Remove globle includes in case of submodule XRT as there are conflicts
# in version.h and utils.h
set_target_properties(aiebu_library_objects PROPERTIES
  INCLUDE_DIRECTORIES ""  # Clear inherited dirs
  )

target_include_directories(aiebu_library_objects SYSTEM PRIVATE ${AIEBU_ELFIO_SRC_DIR})
target_include_directories(aiebu_library_objects
  PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${AIEBU_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/aie-rt/include
  ${AIEBU_BINARY_DIR}/${CMAKE_INSTALL_LIBDIR}
  ${Boost_INCLUDE_DIRS}

  # The following should be spelled out in code
  ${CMAKE_CURRENT_SOURCE_DIR}/preprocessor
  ${CMAKE_CURRENT_SOURCE_DIR}/preprocessor/aie2
  ${CMAKE_CURRENT_SOURCE_DIR}/encoder
  ${CMAKE_CURRENT_SOURCE_DIR}/encoder/aie2
  ${CMAKE_CURRENT_SOURCE_DIR}/common
  ${CMAKE_CURRENT_SOURCE_DIR}/ops
  ${CMAKE_CURRENT_SOURCE_DIR}/analyzer
  ${CMAKE_CURRENT_SOURCE_DIR}/assembler
  ${CMAKE_CURRENT_SOURCE_DIR}/elf
  ${CMAKE_CURRENT_SOURCE_DIR}/elf/aie2
  ${CMAKE_CURRENT_SOURCE_DIR}/disassembler
  ${AIEBU_BINARY_DIR}/${CMAKE_INSTALL_LIBDIR}/gen
  )

# zstd headers for elf_compression.cpp — provided by the aiebu_zstd target's
# PUBLIC include directories, which propagate to aiebu_library_objects via the
# PRIVATE link below on aiebu_static.  The SYSTEM flag suppresses warnings in
# zstd headers when they are transitively visible to aiebu_library_objects.
target_include_directories(aiebu_library_objects SYSTEM PRIVATE
  "${AIEBU_ZSTD_LIB_DIR}"
  )

target_compile_definitions(aiebu_library_objects
  PRIVATE
  -DAIEBU_EXPORTS
  )

# The relocation table behind aiebu::patch_context is only built when asked for.
if (AIEBU_PATCH_CONTEXT)
  target_compile_definitions(aiebu_library_objects PRIVATE AIEBU_PATCH_CONTEXT)
endif()

if (AIEBU_NATIVE_BUILD)
  target_compile_definitions(aiebu_library_objects
    PRIVATE
    AIEBU_NATIVE_BUILD=1
    )

  #add_dependencies(aiebu_library_objects ctrlcodelib)
endif()

set_target_properties(aiebu_library_objects PROPERTIES
  CXX_VISIBILITY_PRESET hidden
  POSITION_INDEPENDENT_CODE ON
  )

target_sources(aiebu_library_objects
  PRIVATE
  encoder/aie2ps/aie2ps_encoder.cpp
  encoder/aie2ps/report.cpp
  preprocessor/aie2ps/aie2ps_preprocessor_input.cpp
  preprocessor/aie4/aie4_preprocessor_input.cpp
  preprocessor/asm/pager.cpp
  disassembler/disassembler.cpp
  disassembler/disassembler_merged.cpp
  )
target_include_directories(aiebu_library_objects
  PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/preprocessor/aie2ps
  ${CMAKE_CURRENT_SOURCE_DIR}/preprocessor/aie4
  ${CMAKE_CURRENT_SOURCE_DIR}/encoder/aie2ps
  ${CMAKE_CURRENT_SOURCE_DIR}/elf/aie2ps
  ${CMAKE_CURRENT_SOURCE_DIR}/disassembler
  ${CMAKE_CURRENT_BINARY_DIR}
  )

add_library(aiebu_static STATIC
  $<TARGET_OBJECTS:aiebu_library_objects>
  $<TARGET_OBJECTS:aiebu_zstd>
  )

target_include_directories(aiebu_static
  PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
  )

if (MSVC)
  target_link_libraries(aiebu_static advapi32)
else()
  # On linux use aiebu_static.a
  set_target_properties(aiebu_static PROPERTIES OUTPUT_NAME "aiebu")
endif()

# Enable install of static library iff requested
if(AIEBU_INSTALL_STATIC_LIBRARY)
  install (TARGETS aiebu_static
    EXPORT aiebu-targets
    ARCHIVE DESTINATION ${AIEBU_INSTALL_LIB_DIR} COMPONENT ${AIEBU_DEV_COMPONENT}
  )

  install(FILES
    include/aiebu/aiebu.h
    include/aiebu/aiebu_assembler.h
    include/aiebu/aiebu_error.h
    include/aiebu/aie_datatype.h
    DESTINATION ${AIEBU_INSTALL_INCLUDE_DIR}/aiebu COMPONENT ${AIEBU_DEV_COMPONENT}
  )
endif()

# Build dynamic tracing library
add_subdirectory(dtrace)
