//! Test bit sequences and changing models independently of DAC1 framing.
#ifndef DACOEXEC_TEST_BINARY_CASES_HPP
#define DACOEXEC_TEST_BINARY_CASES_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/binary/code.hpp>
#include <dacoexec/detail/arithmetic/binary/context/model.hpp>
#include <dacoexec/detail/arithmetic/binary/parameters.hpp>
#include <dacoexec/detail/arithmetic/binary/probabilities.hpp>
#include <dacoexec/detail/arithmetic/binary/writer.hpp>
#include <dacoexec/detail/arithmetic/payload.hpp>
#include <dacoexec/detail/model/entropy_output.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <stdexcept>
#include <vector>

namespace dacoexec::test::binary {
namespace impl = detail::arithmetic;
using model = impl::binary_model;
using bytes = std::vector<std::byte>;

struct reader
{
  std::span<std::byte const> input_;
  impl::binary_code code_{};
  unsigned left_ = 0;
  unsigned current_ = 0;
  bool done_ = false;

  auto normalize() -> result<void>
  {
    if (done_) { return result<void>::fail({ errc::invalid_state, field::session }); }
    while (code_.needs_bit()) {
      if (left_ == 0) {
        if (input_.empty()) { return result<void>::fail({ errc::invalid_payload, field::body }); }
        current_ = std::to_integer<unsigned>(input_.front());
        input_ = input_.subspan(1);
        left_ = detail::support::bits_per_byte;
      }
      code_.feed(((current_ >> --left_) & 1U) != 0);
    }
    return result<void>::success();
  }

  auto next(model probabilities) -> result<bool>
  {
    auto const ready = normalize();
    if (auto const *error = ready.error_if()) { return result<bool>::fail(*error); }
    return code_.select(probabilities, 0);
  }

  auto bit(model probabilities) -> bool
  {
    auto const selected = next(probabilities);
    if (!selected.has_value()) { throw std::logic_error("Expected a complete binary interval"); }
    return *selected.value_if();
  }

  auto finish() -> result<void>
  {
    auto const ready = normalize();
    if (!ready.has_value()) { return ready; }
    if (!code_.terminal() || !input_.empty() || (current_ & ((1U << left_) - 1U)) != 0) {
      return result<void>::fail({ errc::invalid_payload, field::body });
    }
    done_ = true;
    return result<void>::success();
  }
};

inline auto collect(impl::binary_writer &writer) -> bytes
{
  bytes output;
  if (!writer.finish(output).has_value()) { throw std::logic_error("Expected binary output"); }
  return output;
}

inline auto fixed(std::span<std::byte const> source, unsigned precision = detail::model::wire_precision) -> model
{
  auto const value = impl::binary_probabilities(source, precision);
  if (!value.has_value()) { throw std::logic_error("Expected binary model"); }
  return *value.value_if();
}

inline auto metadata(model probabilities) -> bytes
{
  detail::model::entropy_output storage;
  if (!impl::binary_metadata(probabilities, storage).has_value()) {
    throw std::logic_error("Expected binary metadata");
  }
  return { storage.bytes().begin(), storage.bytes().end() };
}

inline auto pack(auto &&source, model probabilities) -> bytes
{
  impl::binary_writer writer;
  for (auto value : source) {
    auto const byte = std::to_integer<unsigned>(static_cast<std::byte>(value));
    for (auto bits = detail::support::bits_per_byte; bits != 0; --bits) {
      if (!writer.encode(((byte >> (bits - 1U)) & 1U) != 0, probabilities).has_value()) {
        throw std::logic_error("Expected valid model");
      }
    }
  }
  return collect(writer);
}

inline auto unpack(std::span<std::byte const> input, std::span<std::byte> output, model probabilities) -> result<void>
{
  reader decoder{ input };
  for (auto &value : output) {
    unsigned byte = 0;
    for (unsigned bit = 0; bit < detail::support::bits_per_byte; ++bit) {
      auto const selected = decoder.next(probabilities);
      if (auto const *error = selected.error_if()) { return result<void>::fail(*error); }
      byte = (byte << 1U) | static_cast<unsigned>(*selected.value_if());
    }
    value = static_cast<std::byte>(byte);
  }
  return decoder.finish();
}

inline auto context_payload(std::span<std::byte const> plain) -> bytes
{
  impl::packed_candidate candidate;
  candidate.coder_ = impl::entropy_coder::context_binary;
  if (!candidate.pack(plain, 17 * plain.size() + 8).has_value()) { throw std::logic_error("Expected context payload"); }
  return candidate.payload_;
}
}// namespace dacoexec::test::binary
#endif
