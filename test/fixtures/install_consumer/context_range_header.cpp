#include <cstddef>
#include <dacoexec/context_range.hpp>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

[[nodiscard]] auto installed_context_range_round_trip() -> bool
{
  std::string const input = "ababababZ";
  std::vector<std::byte> archive;
  auto const encoded =
    dacoexec::context_range::compress_stream(input, std::back_inserter(archive), { .block_size_ = 8 });
  std::ostringstream output;
  auto const decoded = dacoexec::context_range::decompress_stream(archive, output);
  return output.str() == input && encoded.frames_ == 2 && decoded.output_bytes_ == input.size();
}
