#include "../decode.hpp"
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/arithmetic_decoder.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_arithmetic_round_trip() -> bool
{
  using coder = dacoexec::arithmetic::entropy_coder;
  std::vector<std::byte> input(4096);
  for (auto profile : { coder::static_range, coder::adaptive_range, coder::binary, coder::context_binary }) {
    auto const archive = dacoexec::arithmetic::compress(input, { .block_size_ = 1024, .coder_ = profile });
    if (!decode_fixture<dacoexec::arithmetic::decoder>(archive, input)) { return false; }
  }
  return true;
}
