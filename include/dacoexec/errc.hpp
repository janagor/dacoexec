//! Numeric codec diagnostics usable without the host error category.
#ifndef DACOEXEC_ERRC_HPP
#define DACOEXEC_ERRC_HPP

namespace dacoexec {
// Public values are stable; append new codes rather than renumbering them.
// Preserve int for conversion of arbitrary std::error_code values.
// NOLINTNEXTLINE(performance-enum-size)
enum class errc {
  invalid_argument = 1,
  invalid_state = 2,
  invalid_archive = 3,
  truncated_archive = 4,
  invalid_frame = 5,
  invalid_payload = 6,
  checksum_mismatch = 7,
  output_limit_exceeded = 8,
  numeric_overflow = 9,
  io_error = 10,
  unsupported_coder = 11,
  capacity_exceeded = 12,
  truncated_input = 13,
  codeword_limit_exceeded = 14,
  input_limit_exceeded = 15,
};

}// namespace dacoexec
#endif
