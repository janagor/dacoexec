#include <array>
#include <dacoexec/deflate.hpp>
#include <sstream>

[[nodiscard]] auto installed_inflate() -> bool
{
  constexpr std::array<unsigned char, 3> encoded{ 0x73, 4, 0 };
  auto const stream = dacoexec::deflate::compress(std::array{ 'A' });
  if (dacoexec::deflate::decompress(stream) != dacoexec::deflate::decompress(encoded)) { return false; }
  std::ostringstream output;
  auto const stats = dacoexec::deflate::decompress_stream(encoded, output, { .max_output_bytes_ = 1 });
  return output.str() == "A" && stats.blocks_ == 1 && stats.input_bytes_ == 3 && stats.output_bytes_ == 1;
}
