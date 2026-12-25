#include "rle_cases.hpp"
#include <dacoexec/decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>

#if defined(DACOEXEC_TEST_NO_EXCEPTIONS) && defined(__cpp_exceptions)
#error "Expected exception-disabled compilation"
#endif

int main()
{
  using namespace dacoexec;
  auto const ready = result<step_status>::success(step_status::need_input);
  if (!ready.has_value() || *ready.value_if() != step_status::need_input) { return 1; }
  auto const invalid = result<void>::fail({ errc::truncated_input, field::input, 0 });
  auto const *error = invalid.error_if();
  if (!error || error->code_ != errc::truncated_input || !error->has_offset_ || error->bit_offset_ != 0) { return 2; }
  if (auto const code = test::recovery_checks()) { return code; }
  return test::fragmentation_checks();
}
