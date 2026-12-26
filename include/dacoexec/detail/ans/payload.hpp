//! DAN1 candidates include sparse metadata in the comparison with RAW.
#ifndef DACOEXEC_ANS_PAYLOAD_HPP
#define DACOEXEC_ANS_PAYLOAD_HPP
#include <cstddef>
#include <dacoexec/detail/ans/coder.hpp>
#include <dacoexec/detail/ans/input_frame.hpp>
#include <dacoexec/detail/ans/rans/writer.hpp>
#include <dacoexec/detail/ans/tans/inverse.hpp>
#include <dacoexec/detail/ans/tans/writer.hpp>
#include <dacoexec/detail/model/entropy_output.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::ans {
struct packed_candidate
{
  entropy_coder coder_ = entropy_coder::rans;
  unsigned table_log_ = tans::default_table_log;
  model::entropy_output model_{};
  std::vector<std::byte> payload_;

  [[nodiscard]] auto metadata() const noexcept -> std::span<std::byte const> { return model_.bytes(); }

  static auto validate(auto const &options) noexcept -> result<void>
  {
    if (options.coder_ > entropy_coder::rans4) {
      return result<void>::fail({ errc::unsupported_coder, field::method });
    }
    if (options.coder_ == entropy_coder::tans
        && (options.table_log_ < tans::min_table_log || options.table_log_ > tans::max_table_log)) {
      return result<void>::fail({ errc::invalid_argument, field::normalized_counts });
    }
    return result<void>::success();
  }

  void configure(auto const &options) noexcept
  {
    coder_ = options.coder_;
    table_log_ = options.table_log_;
  }

  auto pack(std::span<std::byte const> plain, model::entropy_table const &table, std::size_t capacity) -> result<bool>
  {
    if (coder_ == entropy_coder::rans) { return rans::write<1>(plain, table, payload_, capacity); }
    if (coder_ == entropy_coder::rans4) {
      return rans::write<rans::interleaved_lanes>(plain, table, payload_, capacity);
    }
    tans::inverse encoder;
    auto const built = encoder.build(table);
    if (auto const *error = built.error_if()) { return result<bool>::fail(*error); }
    return tans::write(plain, encoder, payload_, capacity);
  }

  auto build(std::span<std::byte const> plain) -> result<native_kind>
  {
    using outcome = result<native_kind>;
    payload_.clear();
    model_.used_ = 0;
    if (plain.empty() || plain.size() > codec::native_max_frame) {
      return outcome::fail({ errc::invalid_argument, field::plain_size });
    }
    auto const checked = validate(*this);
    if (auto const *error = checked.error_if()) { return outcome::fail(*error); }
    auto const index = static_cast<std::size_t>(coder_);
    auto const minimum = minima.at(index);
    if (plain.size() <= model::prefix_bytes + model::entry_bytes + minimum) {
      return outcome::success(native_kind::raw);
    }
    model::entropy_table table;
    auto const normalized =
      model::normalized_table(plain, table, coder_ == entropy_coder::tans ? table_log_ : model::wire_precision);
    if (auto const *error = normalized.error_if()) { return outcome::fail(*error); }
    model_.sparse(table);
    if (plain.size() <= metadata().size() + minimum) { return outcome::success(native_kind::raw); }
    auto const capacity = plain.size() - metadata().size();
    payload_.reserve(capacity);
    auto const packed = pack(plain, table, capacity);
    if (auto const *error = packed.error_if()) { return outcome::fail(*error); }
    return outcome::success(*packed.value_if() ? static_cast<native_kind>(index + 1) : native_kind::raw);
  }
};
}// namespace dacoexec::detail::ans
#endif
