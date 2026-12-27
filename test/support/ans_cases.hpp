// Payload-only fixtures, including empty messages and prebuilt tANS tables.
#ifndef DACOEXEC_TEST_ANS_CASES_HPP
#define DACOEXEC_TEST_ANS_CASES_HPP
#include "entropy_cases.hpp"
#include <dacoexec/detail/ans/rans/reader.hpp>
#include <dacoexec/detail/ans/rans/writer.hpp>
#include <dacoexec/detail/ans/tans/reader.hpp>
#include <dacoexec/detail/ans/tans/writer.hpp>
#include <span>
#include <stdexcept>

namespace dacoexec::test::ans_payload {
using entropy::bytes;
using entropy::valid;
using entropy::static_model;
namespace rans = detail::ans::rans;
namespace tans = detail::ans::tans;
using view = std::span<std::byte const>;

inline auto distribution(decltype(static_model::frequencies_) counts,
  unsigned precision = detail::model::wire_precision) -> static_model
{
  static_model table{ .frequencies_ = counts, .precision_ = precision };
  table.accumulate();
  return table;
}

// No supported payload emits more than two bytes per symbol. Include
// the longest prefix and a byte of headroom to avoid the RAW shortcut.
inline auto capacity(view input) -> std::size_t
{ return input.size() * 2 + rans::interleaved_lanes * rans::state_bytes + 1; }

template<std::size_t lanes> auto pack(view plain, static_model const &model) -> bytes
{
  bytes output;
  if (!valid(rans::write<lanes>(plain, model, output, capacity(plain)))) { throw std::logic_error("Unexpected RAW"); }
  return output;
}

inline auto pack_table(view plain, tans::inverse const &table) -> bytes
{
  bytes output;
  if (!valid(tans::write(plain, table, output, capacity(plain)))) { throw std::logic_error("Unexpected RAW"); }
  return output;
}

inline auto pack_table(view plain, static_model const &model) -> bytes
{
  tans::inverse table;
  valid(table.build(model));
  return pack_table(plain, table);
}

inline auto malformed() -> result<void> { return result<void>::fail({ errc::invalid_payload, field::body }); }

template<std::size_t lanes>
auto unpack(view data, static_model const &model, std::span<std::byte> output) -> result<void>
{
  constexpr auto prefix = lanes * rans::state_bytes;
  if (data.size() < prefix) { return malformed(); }
  rans::reader decoder;
  auto const ready = decoder.start(data.first(prefix), output.size(), 0);
  if (!ready.has_value()) { return ready; }
  data = data.subspan(prefix);
  std::size_t index = 0;
  for (auto &value : output) {
    value = decoder.select(index++, model);
    while (decoder.needs_byte()) {
      if (data.empty()) { return malformed(); }
      decoder.feed(data.front());
      data = data.subspan(1);
    }
  }
  return data.empty() ? decoder.finish(0) : malformed();
}

inline auto unpack_table(view data, tans::transitions const &table, std::uint32_t total, std::span<std::byte> output)
  -> result<void>
{
  constexpr auto prefix = tans::payload_prefix_size;
  if (data.size() < prefix) { return malformed(); }
  tans::reader decoder;
  auto const ready = decoder.start(data.first<prefix>(), data.size() - prefix, total, 0);
  if (!ready.has_value()) { return ready; }
  auto const bits = data.size() * detail::support::bits_per_byte;
  data = data.subspan(prefix);
  std::uint64_t offset = prefix * detail::support::bits_per_byte;
  for (auto &value : output) {
    while (decoder.needs_byte(table)) {
      if (data.empty()) { return malformed(); }
      decoder.feed(data.front());
      data = data.subspan(1);
    }
    auto const selected = decoder.select(table, offset);
    if (auto const *error = selected.error_if()) { return result<void>::fail(*error); }
    value = *selected.value_if();
  }
  auto const status = decoder.finish(0, offset);
  if (status.has_value() && (!data.empty() || offset != bits)) { throw std::logic_error("Incomplete tANS payload"); }
  return status;
}

template<std::size_t lanes> auto decoded(view data, static_model const &model, std::size_t size) -> bytes
{
  bytes output(size);
  valid(unpack<lanes>(data, model, output));
  return output;
}

inline auto decode_table(view data, tans::transitions const &table, std::uint32_t total, std::size_t size) -> bytes
{
  bytes output(size);
  valid(unpack_table(data, table, total, output));
  return output;
}

inline auto decode_table(view data, static_model const &model, std::size_t size) -> bytes
{
  tans::transitions table;
  valid(table.build(model, 0));
  return decode_table(data, table, model.total(), size);
}

inline auto rejected(result<void> status) -> bool
{ return status.error_if() && status.error_if()->code_ == errc::invalid_payload; }

template<std::size_t lanes> auto invalid(view data, static_model const &model, std::size_t size) -> bool
{
  bytes output(size);
  return rejected(unpack<lanes>(data, model, output));
}

inline auto invalid_table(view data, static_model const &model, std::size_t size) -> bool
{
  bytes output(size);
  tans::transitions table;
  valid(table.build(model, 0));
  return rejected(unpack_table(data, table, model.total(), output));
}
}// namespace dacoexec::test::ans_payload
#endif
