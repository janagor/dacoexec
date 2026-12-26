#include <dacoexec/errc.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <system_error>
static_assert(
  noexcept(dacoexec::make_error_code(dacoexec::failure{ dacoexec::errc::io_error, dacoexec::field::output })));
static_assert(std::is_error_code_enum_v<dacoexec::errc>);

auto installed_error_code() -> std::error_code { return dacoexec::errc::invalid_archive; }
