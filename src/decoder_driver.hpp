// Native client support only. The strict library never performs I/O.
#ifndef DACOEXEC_SRC_DECODER_DRIVER_HPP
#define DACOEXEC_SRC_DECODER_DRIVER_HPP
#include <array>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/result.hpp>
#include <ranges>
#include <span>

namespace dacoexec::client {
// read returns zero only for EOF. Host read/write errors propagate to the
// caller, who owns any accepted prefix. Never retry a failed write.
auto drive(auto &decoder, auto &source, auto &sink) -> result<step_status>
{
  constexpr std::size_t page_size = 4096;
  constexpr work_quota work = 4096;
  std::array<std::byte, page_size> input{};
  std::array<std::byte, page_size> output{};
  std::span<std::byte const> bytes;
  bool final = false;
  auto status = step_status::need_input;
  try {
    for (;;) {
      if (status == step_status::need_input) {
        auto const count = source.read(input);
        final = count == 0;
        bytes = std::span(input).first(count);
      }
      auto const step = decoder.step(bytes, final, output, work);
      auto const progress = decoder.progress();
      bytes = bytes.subspan(progress.consumed_);
      if (progress.written_ != 0) {
        auto const written = detail::io::write_bytes(sink, std::span(output).first(progress.written_));
        if (auto const *error = written.error_if()) {
          static_cast<void>(decoder.cancel());
          return result<step_status>::fail(*error);
        }
      }
      if (!step.has_value()) { return step; }
      status = *step.value_if();
      if (status == step_status::done || status == step_status::cancelled) { return step; }
    }
  } catch (...) {
    static_cast<void>(decoder.cancel());
    throw;
  }
}

template<class Range> class range_reader
{
  std::ranges::iterator_t<Range> cursor_;
  std::ranges::sentinel_t<Range> end_;

public:
  explicit range_reader(Range &source) : cursor_(std::ranges::begin(source)), end_(std::ranges::end(source)) {}

  auto read(std::span<std::byte> destination) -> std::size_t
  {
    std::size_t count = 0;
    while (count != destination.size() && cursor_ != end_) {
      destination.subspan(count++).front() = static_cast<std::byte>(*cursor_);
      ++cursor_;
    }
    return count;
  }
};
}// namespace dacoexec::client
#endif
