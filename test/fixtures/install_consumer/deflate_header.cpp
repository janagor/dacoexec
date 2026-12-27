#include "../encode.hpp"
#include <array>
#include <cstddef>
#include <dacoexec/deflate/decoder.hpp>
#include <dacoexec/deflate/encoder.hpp>
#include <vector>

[[nodiscard]] auto installed_inflate() -> bool
{
  namespace codec = dacoexec::deflate;
  static_assert(codec::decoder_revision == 1);
  std::vector<std::byte> encoded;
  constexpr std::array input{ std::byte{ 'A' } };
  if (!encode_fixture(input, encoded, codec::encode_options{}).has_value()) { return false; }
  std::array<std::byte, 1> plain{};
  codec::decoder decoder;
  if (!decoder.reset({ .max_output_bytes_ = 1 }).has_value()) { return false; }
  auto const status = decoder.step(encoded, true, plain, 256);
  auto const stats = decoder.progress();
  return status.has_value() && *status.value_if() == dacoexec::step_status::done && plain.front() == std::byte{ 'A' }
         && stats.blocks_ == 1 && stats.input_bytes_ == encoded.size() && stats.delivered_bytes_ == 1
         && stats.verified_bytes_ == 0;
}
