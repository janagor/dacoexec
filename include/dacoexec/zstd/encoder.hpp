//! One Zstandard stream with bounded greedy parsing and optional content checksum.
#ifndef DACOEXEC_ZSTD_ENCODER_HPP
#define DACOEXEC_ZSTD_ENCODER_HPP
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/support/xxh64.hpp>
#include <dacoexec/detail/zstd/pack.hpp>

namespace dacoexec::detail::zstd {
template<class Output> struct frame_writer
{
  Output output_;
  bool checksum_{};
  support::xxh64 hash_;
  buffer prefix_;

  auto start() -> status
  {
    buffer header;
    append<4>(header, magic);
    append<1>(header, checksum_ ? checksum_flag : 0);
    constexpr unsigned window_descriptor = (17U - 10U) << 3U;
    append<1>(header, window_descriptor);
    return output_.write(header);
  }

  auto write(bytes input, bool final) -> status
  {
    constexpr unsigned minimum_candidate = 8;
    unsigned kind = 0;
    buffer packed;
    auto body = input;
    if (input.size() > 1
        && std::ranges::all_of(input, [&](std::byte value) -> bool { return value == input.front(); })) {
      kind = 1;
      body = input.first(1);
    } else if (input.size() >= minimum_candidate) {
      auto const ready = pack(input, prefix_, packed);
      if (!ready.has_value()) { return ready; }
      if (packed.size() < input.size()) {
        kind = 2;
        body = packed;
      }
    }
    auto const length = kind == 1 ? input.size() : body.size();
    auto const flags = static_cast<std::uint32_t>((length << 3U) | (kind << 1U) | static_cast<unsigned>(final));
    auto const header = support::write_u32_le(flags);
    auto const started = output_.write(bytes(header).first<3>());
    if (!started.has_value()) { return started; }
    if (checksum_) { hash_.update(input); }
    if (!final) { prefix_.assign(input.begin(), input.end()); }
    return output_.write(body);
  }

  auto finish(encode_statistics &stats) -> status
  {
    if (checksum_) {
      auto const ended = output_.write(support::write_u32_le(static_cast<std::uint32_t>(hash_.digest())));
      if (!ended.has_value()) { return ended; }
    }
    stats.frames_ = 1;
    return status::success();
  }
};
}// namespace dacoexec::detail::zstd

namespace dacoexec::zstd {
struct encode_options
{
  std::size_t block_size_ = detail::zstd::max_block;
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  bool checksum_ = true;
};

template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{
  // Snapshot before callbacks can rebind the caller’s token.
  return detail::codec::encode_stream(source,
    sink,
    options,
    std::stop_token{ stop },
    { .maximum_ = detail::zstd::max_block, .last_block_ = true },
    [options](auto output) -> auto { return detail::zstd::frame_writer{ output, options.checksum_, {}, {} }; });
}
}// namespace dacoexec::zstd
#endif
