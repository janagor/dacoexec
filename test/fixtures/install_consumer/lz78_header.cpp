#include <cstddef>
#include <dacoexec/lz78.hpp>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

[[nodiscard]] auto installed_lz78_round_trip() -> bool
{
  std::string const input = "AAAAAAAAAAAAAAAAAAZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::lz78::compress_stream(input, std::back_inserter(archive), { .block_size_ = 18 });
  std::ostringstream output;
  auto const decoded = dacoexec::lz78::decompress_stream(archive, output);
  return output.str() == input && encoded.frames_ == 2 && decoded.output_bytes_ == input.size();
}
