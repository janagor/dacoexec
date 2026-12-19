//! DFE1 stores one standalone FSE body per compressed frame.
#ifndef DACOEXEC_FSE_ARCHIVE_FORMAT_HPP
#define DACOEXEC_FSE_ARCHIVE_FORMAT_HPP

#include <array>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/fse/payload.hpp>

namespace dacoexec::detail::fse {
using stream_format = codec::native_archive<std::array{ 'D', 'F', 'E', '1' }, encode_payload, decode_payload>;
}// namespace dacoexec::detail::fse

#endif// DACOEXEC_FSE_ARCHIVE_FORMAT_HPP
