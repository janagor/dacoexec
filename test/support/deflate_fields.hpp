//! Exercise the checked low-bit fields independently of a block header.
#ifndef DACOEXEC_TEST_DEFLATE_FIELDS_HPP
#define DACOEXEC_TEST_DEFLATE_FIELDS_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::test {
class deflate_fields
{
  using outcome = result<unsigned>;
  detail::codec::session state_{};
  detail::deflate::input_bits bits_{};
  std::span<std::byte const> wire_;

public:
  explicit deflate_fields(std::span<std::byte const> wire) noexcept : wire_(wire)
  {
    state_.reset();
    state_.final_ = true;
    state_.final_bytes_ = wire.size();
  }

  [[nodiscard]] auto position() const noexcept -> std::uint64_t { return state_.progress_.bit_offset_; }

  [[nodiscard]] auto empty() const noexcept -> bool { return position() == wire_.size() * detail::deflate::octet; }

  auto read(unsigned width) noexcept -> outcome
  {
    detail::codec::step_io pages{
      .state_ = state_, .input_ = wire_.subspan(state_.progress_.consumed_), .output_ = {}
    };
    auto const value = bits_.read(pages, width, field::input);
    if (auto const *error = value.error_if()) { return outcome::fail(*error); }
    if (!value.value_if()->has_value()) { return outcome::fail({ errc::invalid_state, field::input }); }
    return outcome::success(**value.value_if());
  }

  auto align() noexcept -> result<void>
  {
    detail::codec::step_io pages{ .state_ = state_, .input_ = {}, .output_ = {} };
    return bits_.align(pages);
  }

  auto symbol(detail::deflate::decode_table const &table) noexcept -> outcome
  {
    if (table.empty()) { return outcome::fail({ errc::invalid_payload, field::input, position() }); }
    detail::deflate::codeword prefix;
    for (unsigned index = 0; index < detail::deflate::max_code_bits; ++index) {
      auto const bit = read(1);
      if (auto const *error = bit.error_if()) { return outcome::fail(*error); }
      auto const next = table.extend(prefix, *bit.value_if());
      if (auto const *error = next.error_if()) { return outcome::fail(*error); }
      if (next.value_if()->has_value()) { return outcome::success(**next.value_if()); }
    }
    return outcome::fail({ errc::invalid_state, field::input });
  }

  auto match(auto const &ranges, unsigned code) noexcept -> outcome
  {
    auto const start = position();
    auto const entry = ranges.lookup(code, field::input, start);
    if (auto const *error = entry.error_if()) { return outcome::fail(*error); }
    auto const extra = read(entry.value_if()->width_);
    if (auto const *error = extra.error_if()) { return outcome::fail(*error); }
    return ranges.expand({ code, *extra.value_if() }, field::input, start);
  }
};
}// namespace dacoexec::test
#endif
