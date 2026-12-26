//! Native raw LZMA2 encoding with explicit restart policy.
#ifndef DACOEXEC_LZMA2_HPP
#define DACOEXEC_LZMA2_HPP
#include <dacoexec/detail/lzma/encode.hpp>
#include <dacoexec/lzma2_decoder.hpp>// IWYU pragma: export

namespace dacoexec::lzma2 {
enum class reset_policy : std::uint8_t { solid, reset_state, independent };

struct encode_options
{
  std::size_t block_size_ = detail::lzma::search_window;
  std::uint64_t max_input_bytes_ = detail::lzma::unknown;
  std::uint64_t max_output_bytes_ = detail::lzma::unknown;
  lzma::properties properties_{};
  reset_policy reset_ = reset_policy::solid;
};
}// namespace dacoexec::lzma2

namespace dacoexec::detail::lzma2 {
using dacoexec::lzma2::reset_policy;
using dacoexec::lzma2::encode_options;
inline constexpr std::array end{ std::byte{} };

class chunks
{
  struct buffer
  {
    std::reference_wrapper<std::vector<std::byte>> payload_;

    [[nodiscard]] auto write(bytes part) const -> status
    {
      // Once the compressed candidate exceeds 64 KiB, keep just a
      // sentinel. The parse must still update history for the next chunk.
      auto &target = payload_.get();
      auto const count = std::min(part.size(), lzma::search_window + 1 - target.size());
      auto const prefix = part.first(count);
      target.insert(target.end(), prefix.begin(), prefix.end());
      return status::success();
    }
  };

  std::vector<std::byte> packed_;
  lzma::greedy<buffer> encoder_{ buffer{ packed_ } };
  unsigned required_ = dictionary;

  static void put_size(std::vector<std::byte> &output, std::size_t count)
  {
    output.push_back(static_cast<std::byte>((count - 1) >> octet));
    output.push_back(static_cast<std::byte>(count - 1));
  }

public:
  chunks() = default;
  chunks(chunks const &) = delete;
  auto operator=(chunks const &) -> chunks & = delete;
  chunks(chunks &&) = delete;
  auto operator=(chunks &&) -> chunks & = delete;
  ~chunks() = default;

  // A bounded 1..65536 byte page always fits one stored chunk.
  auto append(std::vector<std::byte> &output, bytes input, lzma::properties props, reset_policy reset) -> status
  {
    if (reset == reset_policy::independent) { required_ = dictionary; }
    if (reset == reset_policy::reset_state) { required_ = std::max(required_, state); }
    packed_.clear();
    encoder_.restart(buffer{ packed_ });
    if (required_ == dictionary) { encoder_.reset_dictionary(props); }
    if (required_ >= state) { encoder_.reset_state(props); }
    auto const encoded = encoder_.write(input, false);
    if (!encoded.has_value()) { return encoded; }
    auto const finished = encoder_.finish(false);
    if (!finished.has_value()) { return finished; }

    auto const extra = required_ >= properties ? 3U : 2U;
    if (packed_.size() + extra >= input.size()) {
      output.push_back(static_cast<std::byte>(required_ == dictionary ? copy_reset : copy));
      put_size(output, input.size());
      output.insert(output.end(), input.begin(), input.end());
      required_ = required_ >= properties ? properties : state;
    } else {
      output.push_back(static_cast<std::byte>(required_));
      put_size(output, input.size());
      put_size(output, packed_.size());
      if (required_ >= properties) { output.push_back(lzma::pack(props)); }
      output.insert(output.end(), packed_.begin(), packed_.end());
      required_ = carry;
    }
    return status::success();
  }
};

template<class Output> struct writer
{
  Output output_;
  encode_options options_;
  chunks chunks_;
  std::vector<std::byte> page_;

  static auto start() -> status { return status::success(); }

  auto write(bytes input, bool /* final */) -> status
  {
    if (input.empty()) { return status::success(); }
    page_.clear();
    auto const added = chunks_.append(page_, input, options_.properties_, options_.reset_);
    if (!added.has_value()) { return added; }
    return output_.write(page_);
  }

  auto finish(encode_statistics &stats) -> status
  {
    auto const written = output_.write(end);
    if (written.has_value()) {
      stats.frames_ = 1;
      if (stats.input_bytes_ == 0) { stats.blocks_ = 0; }
    }
    return written;
  }
};
}// namespace dacoexec::detail::lzma2

namespace dacoexec::lzma2 {
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{
  if (!detail::lzma2::supported(options.properties_) || options.reset_ > reset_policy::independent) {
    return result<encode_statistics>::fail({ errc::invalid_argument, field::flags });
  }
  return detail::codec::encode_stream(source,
    sink,
    options,
    std::stop_token{ stop },
    { .maximum_ = detail::lzma::search_window, .last_block_ = true },
    [options](auto output) -> auto {
      return detail::lzma2::writer{ .output_ = output, .options_ = options, .chunks_ = {}, .page_ = {} };
    });
}
}// namespace dacoexec::lzma2
#endif
