//! One checked FGK transition, including literals spanning packed bytes.
#ifndef DACOEXEC_ADAPTIVE_HUFFMAN_SYMBOL_READER_HPP
#define DACOEXEC_ADAPTIVE_HUFFMAN_SYMBOL_READER_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/adaptive_huffman/tree.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::adaptive_huffman {
struct symbol
{
  std::byte value_{};
  bool complete_ = false;
};

struct symbol_reader
{
  tree model_;
  tree::index number_ = tree::root;
  unsigned literal_ = 0;
  unsigned count_ = 0;

  // Position identifies the supplied bit, before advancing to the next.
  auto next(bool bit, std::uint64_t position) noexcept -> result<symbol>
  {
    using outcome = result<symbol>;
    std::byte value{};
    if (number_ == model_.nyt()) {
      literal_ = (literal_ << 1U) | static_cast<unsigned>(bit);
      if (++count_ != support::bits_per_byte) { return outcome::success({}); }
      value = static_cast<std::byte>(literal_);
      if (model_.find(value) != tree::none) {
        return outcome::fail({ errc::invalid_payload, field::body, position - (support::bits_per_byte - 1) });
      }
      literal_ = count_ = 0;
    } else {
      auto const &branch = model_.at(number_);
      number_ = bit ? branch.right_ : branch.left_;
      if (!model_.at(number_).leaf()) { return outcome::success({}); }
      if (number_ == model_.nyt()) {
        if (number_ == 0) { return outcome::fail({ errc::invalid_payload, field::body, position }); }
        return outcome::success({});
      }
      value = static_cast<std::byte>(model_.at(number_).symbol_);
    }
    model_.observe(value);
    number_ = tree::root;
    return outcome::success({ .value_ = value, .complete_ = true });
  }
};
}// namespace dacoexec::detail::adaptive_huffman
#endif
