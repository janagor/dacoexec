#ifndef DACOEXEC_FIXTURE_ENCODE_HPP
#define DACOEXEC_FIXTURE_ENCODE_HPP
#include <algorithm>
#include <cstddef>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

// Installed and embedded consumers use only public headers.
template<class Options>
auto encode_fixture(std::span<std::byte const> input, std::vector<std::byte> &wire, Options options)
  -> dacoexec::result<dacoexec::encode_statistics>
{
  auto const size = input.size();
  auto read = [&](std::span<std::byte> page) -> dacoexec::read_result {
    auto part = input.first(std::min(page.size(), input.size()));
    std::ranges::copy(part, page.begin());
    input = input.subspan(part.size());
    return { .count_ = part.size(), .final_ = input.empty() };
  };
  auto write = [&](std::span<std::byte const> part) -> dacoexec::write_result {
    wire.insert(wire.end(), part.begin(), part.end());
    return { .accepted_ = part.size() };
  };
  auto const result = [&] {
    if constexpr (requires { encode_block(read, write, options); }) {
      return encode_block(read, write, options);
    } else {
      return encode(read, write, options);
    }
  }();
  if (auto const *stats = result.value_if()) {
    if (stats->status_ != dacoexec::encode_status::complete || stats->input_bytes_ != size
        || stats->output_bytes_ != wire.size()) {
      return dacoexec::result<dacoexec::encode_statistics>::fail(
        { dacoexec::errc::invalid_state, dacoexec::field::session });
    }
  }
  return result;
}
#endif
