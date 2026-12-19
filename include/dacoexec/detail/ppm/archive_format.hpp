//! DPP1 stores one complete range stream per compressed frame.
#ifndef DACOEXEC_PPM_ARCHIVE_FORMAT_HPP
#define DACOEXEC_PPM_ARCHIVE_FORMAT_HPP

#include <array>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/ppm/payload.hpp>

namespace dacoexec::detail::ppm {
using stream_format = codec::native_archive<std::array{ 'D', 'P', 'P', '1' }, encode_payload, decode_payload>;
}// namespace dacoexec::detail::ppm

#endif// DACOEXEC_PPM_ARCHIVE_FORMAT_HPP
