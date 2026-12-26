//! Frame-local native range coding. Keep only a candidate up to the RAW tie.
#ifndef DACOEXEC_ARITHMETIC_RANGE_CANDIDATE_HPP
#define DACOEXEC_ARITHMETIC_RANGE_CANDIDATE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/writer.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/output_frame.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <stop_token>
#include <utility>
#include <vector>

namespace dacoexec::detail::arithmetic {
template<class Model, codec::native_kind profile = codec::native_kind::compressed> struct range_candidate
{
  std::vector<std::byte> payload_;

  [[nodiscard]] static auto metadata() noexcept -> std::span<std::byte const> { return {}; }

  auto pack(std::span<std::byte const> input, std::size_t capacity) -> result<void>
  {
    if (input.size() > codec::native_max_frame) {
      return result<void>::fail({ errc::invalid_argument, field::plain_size });
    }
    std::vector<std::byte> storage(Model::output_bytes(input.size(), profile));
    Model model;
    range_writer writer(std::move(payload_), capacity);
    for (auto byte : input) {
      auto const status = model.encode(std::to_integer<std::uint8_t>(byte), writer, storage, input.size(), profile);
      if (!status.has_value()) { return status; }
      if (writer.full()) { break; }
    }
    return writer.finish(payload_);
  }

  auto build(std::span<std::byte const> input) -> result<codec::native_kind>
  {
    using outcome = result<codec::native_kind>;
    if (input.empty()) { return outcome::fail({ errc::invalid_argument, field::plain_size }); }
    auto const status = pack(input, input.size());
    if (auto const *error = status.error_if()) { return outcome::fail(*error); }
    return outcome::success(payload_.size() < input.size() ? profile : codec::native_kind::raw);
  }
};

template<class Model, codec::native_signature signature>
auto encode_profile(encode_source auto &source, encode_sink auto &sink, auto options, std::stop_token const &stop)
  -> result<encode_statistics>
{
  using kind = codec::native_kind;
  switch (static_cast<kind>(options.coder_)) {
  case kind::compressed:
    return codec::encode_archive<range_candidate<Model>, signature>(source, sink, options, stop);
  case kind::alternate:
    return codec::encode_archive<range_candidate<Model, kind::alternate>, signature>(source, sink, options, stop);
  default:
    return result<encode_statistics>::fail({ errc::unsupported_coder, field::method });
  }
}
}// namespace dacoexec::detail::arithmetic
#endif
