#include <cstddef>
#include <dacoexec/lzss.hpp>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

[[nodiscard]] auto installed_lzss_round_trip() -> bool
{
  std::string const input = "ababababZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::lzss::compress_stream(input, std::back_inserter(archive), { .block_size_ = 8 });
  std::ostringstream output;
  auto const decoded = dacoexec::lzss::decompress_stream(archive, output);
  return output.str() == input && encoded.frames_ == 2 && decoded.output_bytes_ == input.size();
}
