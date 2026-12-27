#include "../decode.hpp"
#include "../encode.hpp"
#include <dacoexec/ans/decoder.hpp>
#include <dacoexec/ans/encoder.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_ans_round_trip() -> bool
{
  using coder = dacoexec::ans::entropy_coder;
  std::vector<std::byte> input(4096);
  for (auto profile : { coder::rans, coder::rans4, coder::tans }) {
    std::vector<std::byte> archive;
    if (!encode_fixture(input, archive, dacoexec::ans::encode_options{ .block_size_ = 1024, .coder_ = profile })
          .has_value()) {
      return false;
    }
    if (!decode_fixture<dacoexec::ans::decoder>(archive, input)) { return false; }
  }
  return true;
}
