#include "../decode.hpp"
#include <dacoexec/ans.hpp>
#include <dacoexec/ans_decoder.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_ans_round_trip() -> bool
{
  using coder = dacoexec::ans::entropy_coder;
  std::vector<std::byte> input(4096);
  for (auto profile : { coder::rans, coder::rans4, coder::tans }) {
    auto const archive = dacoexec::ans::compress(input, { .block_size_ = 1024, .coder_ = profile });
    if (!decode_fixture<dacoexec::ans::decoder>(archive, input)) { return false; }
  }
  return true;
}
