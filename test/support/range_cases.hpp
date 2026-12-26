// Test and benchmark drivers for arbitrary byte-range intervals and model choices.
#ifndef DACOEXEC_TEST_RANGE_CASES_HPP
#define DACOEXEC_TEST_RANGE_CASES_HPP
#include <dacoexec/detail/arithmetic/range/adaptive/model.hpp>
#include <dacoexec/detail/arithmetic/range/code.hpp>
#include <dacoexec/detail/arithmetic/range/writer.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/model/entropy_output.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <ranges>
#include <stdexcept>
#include <vector>

namespace dacoexec::test::intervals {
namespace impl = detail::arithmetic;
using static_model = detail::model::entropy_table;
using bytes = std::vector<std::byte>;

template<class T> auto valid(result<T> status) -> T
{
  if (!status.has_value()) { throw std::logic_error("Expected a valid range fixture"); }
  if constexpr (!std::is_void_v<T>) { return *status.value_if(); }
}

struct reader
{
  std::span<std::byte const> input_;
  impl::range_code code_{};
  bool done_ = false;

  auto normalize() -> result<void>
  {
    if (done_) { return result<void>::fail({ errc::invalid_state, field::session }); }
    while (code_.needs_byte()) {
      if (input_.empty()) { return result<void>::fail({ errc::invalid_payload, field::body }); }
      auto const status = code_.feed(input_.front(), 0);
      if (!status.has_value()) { return status; }
      input_ = input_.subspan(1);
    }
    return result<void>::success();
  }

  auto cumulative(std::uint32_t total) -> result<std::uint32_t>
  {
    auto const ready = normalize();
    if (auto const *error = ready.error_if()) { return result<std::uint32_t>::fail(*error); }
    return code_.cumulative(total, { 0 });
  }

  auto decode(std::uint32_t start, std::uint32_t count, std::uint32_t total) -> result<void>
  {
    auto const ready = normalize();
    if (!ready.has_value()) { return ready; }
    return code_.select(start, count, total, { 0 });
  }

  auto finish() -> result<void>
  {
    auto const ready = normalize();
    if (!ready.has_value()) { return ready; }
    done_ = true;
    return code_.finish(input_.size(), { 0 });
  }
};

inline auto collect(impl::range_writer &writer) -> bytes
{
  bytes output;
  valid(writer.finish(output));
  return output;
}

inline auto count(auto &&source) -> detail::model::frequency_table
{
  detail::model::frequency_table counts{};
  for (auto &&value : source) {
    auto const byte = detail::support::to_byte(static_cast<std::ranges::range_value_t<decltype(source)>>(value));
    ++counts.at(std::to_integer<unsigned>(byte));
  }
  return counts;
}

inline auto from_counts(detail::model::frequency_table const &counts,
  unsigned precision = detail::model::wire_precision) -> static_model
{
  static_model table;
  valid(detail::model::normalize_frequencies(counts, precision, table.frequencies_));
  table.precision_ = precision;
  table.accumulate();
  return table;
}

inline auto fixed(auto &&source, unsigned precision = detail::model::wire_precision) -> static_model
{ return from_counts(count(source), precision); }

inline auto metadata(static_model const &table) -> bytes
{
  detail::model::entropy_output storage;
  storage.sparse(table);
  return { storage.bytes().begin(), storage.bytes().end() };
}

inline auto restore(std::span<std::byte const> input) -> static_model
{
  static_model table;
  valid(table.parse(input, 0));
  return table;
}

inline auto lookup(static_model const &table) -> std::vector<std::uint8_t>
{
  std::vector<std::uint8_t> slots;
  slots.reserve(table.total());
  for (std::size_t i = 0; i < table.frequencies_.size(); ++i) {
    slots.insert(slots.end(), table.frequencies_.at(i), static_cast<std::uint8_t>(i));
  }
  return slots;
}

template<class Model> auto interval(Model const &table, std::uint8_t symbol) -> impl::adaptive_interval
{
  if constexpr (std::is_same_v<Model, static_model>) {
    return { table.cumulative_.at(symbol), table.frequencies_.at(symbol), table.total() };
  } else {
    return table.interval_for(symbol);
  }
}

template<class Model = impl::adaptive_model> auto pack(auto &&source, Model &&table = Model{}) -> bytes
{
  impl::range_writer writer;
  for (auto &&value : source) {
    auto const byte = detail::support::to_byte(static_cast<std::ranges::range_value_t<decltype(source)>>(value));
    auto const symbol = std::to_integer<std::uint8_t>(byte);
    auto const part = interval(table, symbol);
    valid(writer.encode(part.cumulative_, part.frequency_, part.total_));
    if constexpr (requires { table.update(symbol); }) { table.update(symbol); }
  }
  return collect(writer);
}

template<class Model = impl::adaptive_model>
auto unpack(std::span<std::byte const> payload, std::span<std::byte> output, Model &&table = Model{}) -> result<void>
{
  reader decoder{ payload };
  for (auto &value : output) {
    auto const slot = decoder.cumulative(table.total());
    if (auto const *error = slot.error_if()) { return result<void>::fail(*error); }
    auto const symbol = [&]() {
      if constexpr (requires { table.symbol_at(0); }) {
        return table.symbol_at(*slot.value_if());
      } else {
        return table.find_symbol(*slot.value_if());
      }
    }();
    auto const part = interval(table, symbol);
    auto const status = decoder.decode(part.cumulative_, part.frequency_, part.total_);
    if (!status.has_value()) { return status; }
    value = static_cast<std::byte>(symbol);
    if constexpr (requires { table.update(symbol); }) { table.update(symbol); }
  }
  return decoder.finish();
}

template<class Model = impl::adaptive_model>
auto decoded(std::span<std::byte const> payload, std::size_t size, Model &&table = Model{}) -> bytes
{
  bytes output(size);
  valid(unpack(payload, output, table));
  return output;
}
}// namespace dacoexec::test::intervals
#endif
