#include <cstddef>
#include <dacoexec/bwt_rle.hpp>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

[[nodiscard]] auto installed_bwt_rle_round_trip() -> bool
{
  std::string const input = "AAAAAAAAAAAAAAAAAAZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::bwt_rle::compress_stream(input, std::back_inserter(archive), { .block_size_ = 18 });
  std::ostringstream output;
  auto const decoded = dacoexec::bwt_rle::decompress_stream(archive, output);
  return output.str() == input && encoded.frames_ == 2 && decoded.output_bytes_ == input.size();
}
