// SPDX-License-Identifier: MIT
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.
#ifndef AIEBU_COMMON_VECTOR_OSTREAMBUF_H_
#define AIEBU_COMMON_VECTOR_OSTREAMBUF_H_

#include "aiebu/aiebu_error.h"
#include "common/elf_size_check.h"
#include "elfio/elfio.hpp"

#include <cstddef>
#include <cstring>
#include <ios>
#include <limits>
#include <ostream>
#include <streambuf>
#include <string>
#include <vector>

namespace aiebu {

// Seekable output stream buffer that writes directly into a std::vector<char>.
//
// Used by save_elf_to_vector() below to serialise an ELFIO image straight into
// a vector.
//
// Compared with std::ostringstream this avoids holding a second copy of the
// image, and it is not subject to the INT_MAX (2GB) limit of MSVC's
// std::stringbuf. Seeking is required because ELFIO writes the segment headers
// after the section data.
//
// The put area of std::streambuf is deliberately left unset: its pbump() takes
// an int, so a buffered implementation could not address more than 2GB.
class vector_ostreambuf : public std::streambuf {
public:
  explicit vector_ostreambuf(std::vector<char>& vec) : m_buf(&vec), m_pos(vec.size()) {}

protected:
  std::streamsize xsputn(const char* s, std::streamsize n) override
  {
    if (n <= 0)
      return 0;

    const auto count = static_cast<std::size_t>(n);
    const std::size_t end = m_pos + count;
    if (end > m_buf->size())
      m_buf->resize(end); // zero-fills any gap left by a seek past the end
    std::memcpy(m_buf->data() + m_pos, s, count);
    m_pos = end;
    return n;
  }

  int_type overflow(int_type c) override
  {
    if (traits_type::eq_int_type(c, traits_type::eof()))
      return traits_type::not_eof(c);

    const char ch = traits_type::to_char_type(c);
    xsputn(&ch, 1);
    return c;
  }

  pos_type seekoff(off_type off, std::ios_base::seekdir dir,
                   std::ios_base::openmode which = std::ios_base::out) override
  {
    if ((which & std::ios_base::out) != std::ios_base::out)
      return {off_type(-1)};

    off_type base = 0;
    if (dir == std::ios_base::cur)
      base = static_cast<off_type>(m_pos);
    else if (dir == std::ios_base::end)
      base = static_cast<off_type>(m_buf->size());

    const off_type newpos = base + off;
    if (newpos < 0)
      return {off_type(-1)};

    m_pos = static_cast<std::size_t>(newpos);
    return {newpos};
  }

  pos_type seekpos(pos_type pos,
                   std::ios_base::openmode which = std::ios_base::out) override
  {
    return seekoff(off_type(pos), std::ios_base::beg, which);
  }

private:
  std::vector<char>* m_buf; // not owned; must outlive this stream buffer
  std::size_t m_pos;
};

// Serialise an ELFIO image into a std::vector<char>.
//
// Throws aiebu::error (invalid_asm) if the image does not fit in ELF32: ELFIO
// would write it with truncated offsets rather than fail (see
// check_elf32_size()).  Every aiebu path that serialises an ELF comes through
// here, so the writer, the compressor and the decompressor are all covered.
//
// Throws aiebu::error (internal_error) carrying `what` if ELFIO reports a
// failure or the stream ends up in a failed state.
inline std::vector<char>
save_elf_to_vector(ELFIO::elfio& elf, const std::string& what = "Failed to serialize ELF")
{
  check_elf32_size(elf);

  std::vector<char> out;
  vector_ostreambuf sbuf(out);
  std::ostream os(&sbuf);
  if (!elf.save(os) || !os)
    throw error(error::error_code::internal_error, what);

  if (elf.get_class() == ELFIO::ELFCLASS32
      && out.size() > std::numeric_limits<uint32_t>::max())
    throw error(error::error_code::internal_error,
                "ELF32 total file size (" + std::to_string(out.size()) +
                " bytes) exceeds the 4GB limit; e_shoff/e_phoff would be truncated");
  return out;
}

}
#endif // AIEBU_COMMON_VECTOR_OSTREAMBUF_H_
