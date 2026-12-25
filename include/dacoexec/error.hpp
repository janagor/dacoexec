//! \file
//! Structured errors detected by dacoexec. Client and allocation exceptions propagate unchanged.
#ifndef DACOEXEC_ERROR_HPP
#define DACOEXEC_ERROR_HPP

#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <string>
#include <system_error>
#include <type_traits>

namespace dacoexec {

[[nodiscard]] inline auto category() noexcept -> std::error_category const &
{
  class error_category final : public std::error_category
  {
  public:
    [[nodiscard]] auto name() const noexcept -> char const * override { return "dacoexec"; }

    [[nodiscard]] auto message(int value) const -> std::string override
    {
      switch (static_cast<errc>(value)) {
      case errc::invalid_argument:
        return "Invalid argument";
      case errc::invalid_state:
        return "Invalid state";
      case errc::invalid_archive:
        return "Invalid archive";
      case errc::truncated_archive:
        return "Truncated archive";
      case errc::invalid_frame:
        return "Invalid frame";
      case errc::invalid_payload:
        return "Invalid payload";
      case errc::checksum_mismatch:
        return "Checksum mismatch";
      case errc::output_limit_exceeded:
        return "Output limit exceeded";
      case errc::numeric_overflow:
        return "Numeric overflow";
      case errc::io_error:
        return "I/O error";
      case errc::unsupported_coder:
        return "Unsupported coder";
      case errc::capacity_exceeded:
        return "Capacity exceeded";
      case errc::truncated_input:
        return "Truncated input";
      case errc::codeword_limit_exceeded:
        return "Codeword limit exceeded";
      case errc::input_limit_exceeded:
        return "Input limit exceeded";
      }
      return "Unknown dacoexec error";
    }
  };

  static error_category const instance;
  return instance;
}

[[nodiscard]] inline auto make_error_code(errc code) noexcept -> std::error_code
{ return { static_cast<int>(code), category() }; }

[[nodiscard]] inline auto make_error_code(failure const &diagnostic) noexcept -> std::error_code
{ return make_error_code(diagnostic.code_); }

class exception : public std::system_error
{
public:
  explicit exception(errc code) : std::system_error(make_error_code(code)) {}

  exception(errc code, std::string const &context) : std::system_error(make_error_code(code), context) {}
};

}// namespace dacoexec

namespace std {
template<> struct is_error_code_enum<dacoexec::errc> : true_type
{
};
}// namespace std
#endif// DACOEXEC_ERROR_HPP
