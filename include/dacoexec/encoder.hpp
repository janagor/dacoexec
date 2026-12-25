//! Native encode callbacks borrow their spans for a single call.
//! Host diagnostics stay with the callback. Allocation exceptions may propagate.
#ifndef DACOEXEC_ENCODER_HPP
#define DACOEXEC_ENCODER_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>

namespace dacoexec {
struct read_result
{
  std::size_t count_ = 0;
  bool final_ = false;
  bool failed_ = false;
};

struct write_result
{
  std::size_t accepted_ = 0;
  bool failed_ = false;
};

template<class Source>
concept encode_source = requires(Source &source, std::span<std::byte> page) {
  { source(page) } -> std::same_as<read_result>;
};

template<class Sink>
concept encode_sink = requires(Sink &sink, std::span<std::byte const> bytes) {
  { sink(bytes) } -> std::same_as<write_result>;
};

enum class encode_status : std::uint8_t { cancelled, complete };

struct encode_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t blocks_ = 0;
  std::uint64_t frames_ = 0;
  std::uint64_t members_ = 0;
  encode_status status_ = encode_status::cancelled;
};
}// namespace dacoexec
#endif
