// Exercise encoder policies outside the CLI defaults with independent readers.
#include <array>
#include <cstddef>
#include <dacoexec/encoder.hpp>
#include <dacoexec/lzma.hpp>
#include <dacoexec/lzma2.hpp>
#include <dacoexec/xz.hpp>
#include <fstream>
#include <ios>
#include <span>
#include <string>

namespace {
auto generate(std::string const &path, auto options) -> bool
{
  std::ifstream plain("branches", std::ios::binary);
  std::ofstream file(path, std::ios::binary);
  auto read = [&plain](std::span<std::byte> page) -> dacoexec::read_result {
    std::size_t count = 0;
    char value{};
    for (auto &item : page) {
      if (!plain.get(value)) { break; }
      item = static_cast<std::byte>(static_cast<unsigned char>(value));
      ++count;
    }
    return { .count_ = count, .final_ = plain.eof(), .failed_ = plain.bad() };
  };
  auto write = [&file](std::span<std::byte const> data) -> dacoexec::write_result {
    for (auto value : data) { file.put(std::to_integer<char>(value)); }
    return { .accepted_ = file ? data.size() : 0U, .failed_ = !file };
  };
  auto const result = encode(read, write, options);
  file.close();
  return file && result.has_value() && result.value_if()->status_ == dacoexec::encode_status::complete;
}
}// namespace

auto main() -> int
{
  namespace lzma2 = dacoexec::lzma2;
  namespace xz = dacoexec::xz;
  constexpr std::array policies{
    lzma2::reset_policy::solid, lzma2::reset_policy::reset_state, lzma2::reset_policy::independent
  };
  constexpr std::array branches{ xz::bcj::none, xz::bcj::arm, xz::bcj::powerpc };
  constexpr std::array checks{ xz::check::none, xz::check::crc32, xz::check::crc64 };
  constexpr unsigned chunk = 257;
  constexpr unsigned block = 8195;
  constexpr unsigned offset = 0xfffffff4;
  constexpr unsigned delta = 256;
  constexpr unsigned dictionary = 4096;
  constexpr dacoexec::lzma::properties props{ .dictionary_size_ = dictionary, .lc_ = 2, .lp_ = 2, .pb_ = 3 };
  for (std::size_t i = 0; i < policies.size(); ++i) {
    auto const stem = std::to_string(i);
    if (!generate(stem + ".raw",
          lzma2::encode_options{ .block_size_ = chunk, .properties_ = props, .reset_ = policies.at(i) })) {
      return 1;
    }
    if (!generate(stem + ".xz",
          xz::encode_options{ .block_size_ = block,
            .chunk_size_ = chunk,
            .properties_ = props,
            .reset_ = policies.at(i),
            .check_ = checks.at(i),
            .filters_ = {
              .branch_ = branches.at(i), .start_offset_ = i == 0 ? 0U : offset, .delta_distance_ = delta } })) {
      return 2;
    }
  }
  return 0;
}
