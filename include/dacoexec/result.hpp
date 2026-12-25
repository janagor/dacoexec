//! Non-allocating results for small codec values.
#ifndef DACOEXEC_RESULT_HPP
#define DACOEXEC_RESULT_HPP

#include <concepts>
#include <cstdint>
#include <dacoexec/errc.hpp>
#include <optional>
#include <type_traits>
#include <variant>

namespace dacoexec {
enum class field : std::uint16_t {
  session,
  work,
  limits,
  workspace,
  input,
  output,
  frame_count,
  signature,
  reserved,
  frame_tag,
  plain_size,
  payload_size,
  checksum,
  packet,
  body,
  end_of_stream
};

struct failure
{
  errc code_;
  field field_;
  bool has_offset_;
  std::uint64_t bit_offset_;

  constexpr failure(errc code, field operation, std::optional<std::uint64_t> position = std::nullopt) noexcept
    : code_(code), field_(operation), has_offset_(position.has_value()), bit_offset_(position.value_or(0))
  {}

  constexpr auto operator==(failure const &) const noexcept -> bool = default;
};

// Only trivial small values may cross the codec boundary. Variant assignment
// cannot throw or leave an empty alternative for these types.
template<class T>
concept result_value =
  std::same_as<T, void>
  || (std::is_object_v<T> && !std::is_array_v<T> && !std::same_as<T, failure> && std::same_as<T, std::remove_cv_t<T>>
      && std::is_trivially_copyable_v<T> && std::is_nothrow_copy_constructible_v<T>
      && std::is_nothrow_move_constructible_v<T> && std::is_nothrow_copy_assignable_v<T>
      && std::is_nothrow_move_assignable_v<T> && std::is_nothrow_destructible_v<T> && sizeof(T) <= 64);

template<result_value T> class [[nodiscard]] result
{
  std::variant<T, failure> data_;

  explicit constexpr result(T value) noexcept : data_(std::in_place_index<0>, value) {}

  explicit constexpr result(failure error) noexcept : data_(std::in_place_index<1>, error) {}

public:
  static constexpr auto success(T value) noexcept -> result { return result(value); }

  static constexpr auto fail(failure error) noexcept -> result { return result(error); }

  [[nodiscard]] constexpr auto has_value() const noexcept -> bool { return data_.index() == 0; }

  [[nodiscard]] constexpr auto value_if() const noexcept -> T const * { return std::get_if<0>(&data_); }

  [[nodiscard]] constexpr auto error_if() const noexcept -> failure const * { return std::get_if<1>(&data_); }
};

template<> class [[nodiscard]] result<void>
{
  std::optional<failure> error_;

  explicit constexpr result(std::optional<failure> error) noexcept : error_(error) {}

public:
  static constexpr auto success() noexcept -> result { return result(std::nullopt); }

  static constexpr auto fail(failure error) noexcept -> result { return result(error); }

  [[nodiscard]] constexpr auto has_value() const noexcept -> bool { return !error_; }

  [[nodiscard]] constexpr auto error_if() const noexcept -> failure const * { return error_ ? &*error_ : nullptr; }
};
}// namespace dacoexec
#endif
