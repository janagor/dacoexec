//! Dense rows for byte and byte-pair histories. No table clearing on a frame switch.
#ifndef DACOEXEC_MODEL_CONTEXTS_HPP
#define DACOEXEC_MODEL_CONTEXTS_HPP
#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <memory>
#include <new>
#include <span>
#include <type_traits>

namespace dacoexec::detail::model {
// Each constructed row occupies one aligned slot. The backing byte array
// owns the storage, so ending a frame need not run a destructor per row.
template<class Row> struct row_storage
{
  static_assert(std::is_trivially_destructible_v<Row> && std::is_nothrow_default_constructible_v<Row>);

  [[nodiscard]] static constexpr auto bytes(std::size_t count) noexcept -> std::size_t
  { return (count * sizeof(Row)) + alignof(Row) - 1; }

  // The caller supplies bytes(count) or more and an index below count.
  static auto get(std::span<std::byte> storage, std::size_t index, bool create) noexcept -> Row &
  {
    void *start = storage.subspan(index * sizeof(Row)).data();
    auto space = storage.size() - (index * sizeof(Row));
    auto *slot = static_cast<Row *>(std::align(alignof(Row), sizeof(Row), start, space));
    return *(create ? std::construct_at(slot) : std::launder(slot));
  }
};

template<class Row> class contexts
{
  static constexpr auto pairs = alphabet_size * alphabet_size;
  static constexpr auto width = sizeof(std::uint16_t);
  static constexpr auto directory = width * pairs;
  // A context can be visited at most once per source symbol. Its index
  // is assigned on first use and survives only until the next frame.
  std::array<std::uint16_t, alphabet_size> singles_{};
  std::size_t single_count_ = 0;
  std::bitset<pairs> present_;
  std::size_t pair_count_ = 0;

public:
  Row root_{};

  [[nodiscard]] static constexpr auto bytes(std::size_t size, bool order_two = true) noexcept -> std::size_t
  {
    auto const one = std::min<std::size_t>(size, alphabet_size);
    auto const two = order_two ? std::min<std::size_t>(size, pairs) : 0;
    return row_storage<Row>::bytes(one + two) + (order_two ? directory : 0);
  }

  auto single(std::span<std::byte> storage, std::uint8_t key) noexcept -> Row &
  {
    auto &slot = singles_.at(key);
    bool const create = slot == 0;
    if (create) { slot = static_cast<std::uint16_t>(++single_count_); }
    return row_storage<Row>::get(storage, slot - 1U, create);
  }

  auto pair(std::size_t size, std::span<std::byte> storage, std::uint8_t older, std::uint8_t recent) noexcept -> Row &
  {
    auto const key = (std::size_t{ older } * alphabet_size) + recent;
    auto const entry = storage.last(directory).subspan(key * width).first<width>();
    bool const create = !present_.test(key);
    if (create) {
      present_.set(key);
      std::ranges::copy(support::write_u16_le(static_cast<std::uint16_t>(pair_count_++)), entry.begin());
    }
    auto const index = std::min<std::size_t>(size, alphabet_size) + support::read_u16_le(entry);
    return row_storage<Row>::get(storage, index, create);
  }
};
}// namespace dacoexec::detail::model
#endif
