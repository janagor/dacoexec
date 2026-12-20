#include <array>
#include <dacoexec/gzip.hpp>
#include <sstream>

[[nodiscard]] auto installed_gzip_round_trip() -> bool
{
  auto const encoded = dacoexec::gzip::compress(std::array{ 'A' });
  std::ostringstream stream;
  auto const stats = dacoexec::gzip::decompress_stream(encoded, stream);
  return stream.str() == "A" && stats.members_ == 1 && stats.input_bytes_ == encoded.size() && stats.output_bytes_ == 1;
}
