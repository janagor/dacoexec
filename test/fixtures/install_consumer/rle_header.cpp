#include "../encode.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/rle/decoder.hpp>
#include <dacoexec/rle/encoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_rle_round_trip() -> bool
{
  static_assert(dacoexec::rle::decoder_revision == 1);
  std::string const input = "AAAAB";
  std::vector<std::byte> archive;
  auto const encoded =
    encode_fixture(std::as_bytes(std::span(input)), archive, dacoexec::rle::encode_options{ .block_size_ = 4 });
  std::array<std::byte, 4> scratch{};
  std::array<std::byte, 5> output{};
  dacoexec::rle::decoder decoder;
  if (!decoder.reset({ scratch.size(), output.size() }, scratch).has_value()) { return false; }
  auto const decoded = decoder.step(archive, true, output, 64);
  return decoded.has_value() && *decoded.value_if() == dacoexec::step_status::done && encoded.has_value()
         && encoded.value_if()->frames_ == 2 && decoder.progress().delivered_bytes_ == input.size()
         && std::ranges::equal(output, std::as_bytes(std::span(input)));
}
