#include <array>
#include <dacoexec/bzip2.hpp>
#include <sstream>

[[nodiscard]] auto installed_bzip2_round_trip() -> bool
{
  auto const encoded = dacoexec::bzip2::compress(std::array{ 'A' });
  std::ostringstream stream;
  auto const stats = dacoexec::bzip2::decompress_stream(encoded, stream);
  return stream.str() == "A" && stats.blocks_ == 1 && stats.input_bytes_ == encoded.size() && stats.output_bytes_ == 1;
}
