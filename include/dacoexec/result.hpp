//! Non-allocating results for small codec values.
#ifndef DACOEXEC_RESULT_HPP
#define DACOEXEC_RESULT_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/errc.hpp>
#include <memory>
#include <optional>
#include <type_traits>

namespace dacoexec {
enum class field : std::uint8_t {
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
  end_of_stream,
  padding,
  block_type,
  stored_length,
  stored_complement,
  literal_tree,
  distance_tree,
  width_tree,
  width_repeat,
  literal_length,
  match_length,
  match_distance,
  method,
  flags,
  window,
  dictionary,
  extra,
  name,
  comment,
  header_checksum,
  member_size,
  member_count,
  block_count,
  trace_sequence,
  primary_row,
  normalized_counts,
  entropy_state,
  level,
  randomized,
  alphabet,
  table_count,
  selector_count,
  selector,
  code_length,
  combined_checksum,
  timestamp,
  value_window,
  integer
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

// Only trivial small values may cross the codec boundary. Trivial assignment
// cannot throw or leave an empty alternative for these types.
inline constexpr std::size_t max_result_size = 64;

template<class T>
concept result_value =
  std::same_as<T, void>
  || (std::is_object_v<T> && !std::is_array_v<T> && !std::same_as<T, failure> && std::same_as<T, std::remove_cv_t<T>>
      && std::is_trivially_copyable_v<T> && std::is_nothrow_copy_constructible_v<T>
      && std::is_nothrow_move_constructible_v<T> && std::is_nothrow_copy_assignable_v<T>
      && std::is_nothrow_move_assignable_v<T> && std::is_nothrow_destructible_v<T> && sizeof(T) <= max_result_size);

// GCC diagnoses a possible null dereference with variant::get_if even
// after testing the other alternative. Keep this small tagged union private.
// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)
template<result_value T> class [[nodiscard]] result
{
  // Only the private constructors select an alternative. Trivial copies
  // preserve the active member and tag together.
  // Both constructors explicitly initialize one member.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,hicpp-member-init)
  union {
    T value_;
    failure error_;
  };

  bool valid_;

  explicit constexpr result(T const &value) noexcept : value_(value), valid_(true) {}

  explicit constexpr result(failure error) noexcept : error_(error), valid_(false) {}

public:
  static constexpr auto success(T const &value) noexcept -> result { return result(value); }

  static constexpr auto fail(failure error) noexcept -> result { return result(error); }

  [[nodiscard]] constexpr auto has_value() const noexcept -> bool { return valid_; }

  [[nodiscard]] constexpr auto value_if() const noexcept -> T const *
  { return valid_ ? std::addressof(value_) : nullptr; }

  [[nodiscard]] constexpr auto error_if() const noexcept -> failure const * { return valid_ ? nullptr : &error_; }
};

// NOLINTEND(cppcoreguidelines-pro-type-union-access)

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
