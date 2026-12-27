#include "../decode.hpp"
#include "../encode.hpp"
#include <dacoexec/arithmetic/decoder.hpp>
#include <dacoexec/arithmetic/encoder.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_arithmetic_round_trip() -> bool
{
  using coder = dacoexec::arithmetic::entropy_coder;
  std::vector<std::byte> input(4096);
  for (auto profile : { coder::static_range, coder::adaptive_range, coder::binary, coder::context_binary }) {
    std::vector<std::byte> archive;
    if (!encode_fixture(input, archive, dacoexec::arithmetic::encode_options{ .block_size_ = 1024, .coder_ = profile })
          .has_value()) {
      return false;
    }
    if (!decode_fixture<dacoexec::arithmetic::decoder>(archive, input)) { return false; }
  }
  return true;
}
