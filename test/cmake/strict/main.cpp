#include "../../support/rle_schedules.hpp"
#include "rle_cases.hpp"
#include <array>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <fstream>
#include <ios>
#include <span>

#if defined(DACOEXEC_TEST_NO_EXCEPTIONS) && defined(__cpp_exceptions)
#error "Expected exception-disabled compilation"
#endif

auto main(int argc, char **argv) -> int
{
  namespace test = dacoexec::test;
  using dacoexec::step_status;
  using dacoexec::result;
  using dacoexec::errc;
  using dacoexec::field;
  constexpr int open_failed = 21;
  constexpr int invalid_file = 22;
  constexpr int schedule_failed = 23;
  auto const arguments = std::span(argv, static_cast<std::size_t>(argc));
  for (auto const *path : arguments.subspan(1)) {
    std::ifstream file(path, std::ios::binary);
    if (!file) { return open_failed; }
    std::array<char, test::schedule_limit + 1> wire{};
    file.read(wire.data(), static_cast<std::streamsize>(wire.size()));
    if (!file.eof() || file.bad()) { return invalid_file; }
    if (!test::check_rle_input(std::as_bytes(std::span(wire).first(static_cast<std::size_t>(file.gcount()))))) {
      return schedule_failed;
    }
  }
  auto const ready = result<step_status>::success(step_status::need_input);
  if (!ready.has_value() || *ready.value_if() != step_status::need_input) { return 1; }
  auto const invalid = result<void>::fail({ errc::truncated_input, field::input, 0 });
  auto const *error = invalid.error_if();
  if (error == nullptr || error->code_ != errc::truncated_input || !error->has_offset_ || error->bit_offset_ != 0) {
    return 2;
  }
  if (auto const code = test::recovery_checks()) { return code; }
  return test::fragmentation_checks();
}
