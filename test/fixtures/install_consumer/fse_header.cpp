#include <cstddef>
#include <dacoexec/fse.hpp>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

[[nodiscard]] auto installed_fse_round_trip() -> bool
{
  std::string const input = "ABABABABABABABABABZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::fse::compress_stream(input, std::back_inserter(archive), { .block_size_ = 18 });
  std::ostringstream output;
  auto const decoded = dacoexec::fse::decompress_stream(archive, output);
  return output.str() == input && encoded.frames_ == 2 && decoded.output_bytes_ == input.size();
}
