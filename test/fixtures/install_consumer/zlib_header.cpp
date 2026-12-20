#include <array>
#include <dacoexec/zlib.hpp>
#include <sstream>

[[nodiscard]] auto installed_zlib_round_trip() -> bool
{
  auto const encoded = dacoexec::zlib::compress(std::array{ 'A' });
  std::ostringstream stream;
  auto const stats = dacoexec::zlib::decompress_stream(encoded, stream);
  return stream.str() == "A" && stats.blocks_ == 1 && stats.input_bytes_ == encoded.size() && stats.output_bytes_ == 1;
}
