#include <cstddef>
#include <dacoexec/rle.hpp>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

[[nodiscard]] auto installed_rle_round_trip() -> bool
{
  std::string const input = "AAAAB";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::rle::compress_stream(input, std::back_inserter(archive), { .block_size_ = 4 });
  std::ostringstream output;
  auto const decoded = dacoexec::rle::decompress_stream(archive, output);
  return output.str() == input && encoded.frames_ == 2 && decoded.output_bytes_ == input.size();
}
