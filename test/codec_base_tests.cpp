#include "error_test_utils.hpp"
#include <dacoexec/detail/ans/encoded_block.hpp>
#include <dacoexec/detail/ans/encoder.hpp>
#include <dacoexec/detail/byte_block.hpp>
#include <dacoexec/detail/codec/concepts.hpp>
#include <dacoexec/detail/codec/encoder_base.hpp>
#include <dacoexec/error.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace {
static_assert(dacoexec::detail::codec::encoded_block<dacoexec::detail::ans::encoded_block>);
static_assert(!dacoexec::detail::codec::encoded_block<dacoexec::detail::byte_block>);
static_assert(!dacoexec::detail::codec::encoded_block<dacoexec::detail::ans::encoded_block const>);
static_assert(!dacoexec::detail::codec::encoded_block<dacoexec::detail::ans::encoded_block &>);

struct borrowed_payload_block
{
  std::uint64_t sequence_ = 0;
  std::uint64_t uncompressed_size_ = 0;
  std::span<std::byte> payload_;
};

static_assert(!dacoexec::detail::codec::encoded_block<borrowed_payload_block>);

constexpr std::uint64_t sequence = 42;
constexpr std::size_t input_size = 4096;
constexpr std::size_t candidate_size = 16;
constexpr std::size_t metadata_cost = 8;
constexpr auto symbol = std::byte{ 'A' };

// Controllable costs exercise ties and overflow without allocating huge blocks.
struct candidate_encoder
  : dacoexec::detail::codec::encoder_base<candidate_encoder, dacoexec::detail::ans::encoded_block>
{
  candidate_encoder() = default;

  std::size_t metadata_ = metadata_cost;

  [[nodiscard]] static auto try_encode(std::span<std::byte const> /*input*/)
    -> std::optional<dacoexec::detail::ans::encoded_block>
  {
    dacoexec::detail::ans::encoded_block block;
    block.encoding_ = dacoexec::detail::ans::block_encoding::rans;
    block.payload_.resize(candidate_size);
    return block;
  }

  [[nodiscard]] auto metadata_size(dacoexec::detail::ans::encoded_block const & /*block*/) const -> std::size_t
  { return metadata_; }
};

}// namespace

TEST_CASE("Shared encoder rejects equal and overflowing total costs", "[codec]")
{
  candidate_encoder encoder;
  constexpr auto tie_size = candidate_size + metadata_cost;
  auto tie = encoder.encode({ sequence, std::vector<std::byte>(tie_size, symbol) });
  CHECK(tie.encoding_ == dacoexec::detail::ans::block_encoding::raw);
  auto smaller = encoder.encode({ sequence, std::vector<std::byte>(tie_size + 1U, symbol) });
  CHECK(smaller.encoding_ == dacoexec::detail::ans::block_encoding::rans);
  CHECK(smaller.sequence_ == sequence);
  CHECK(smaller.uncompressed_size_ == tie_size + 1U);
  encoder.metadata_ = std::numeric_limits<std::size_t>::max();
  auto overflow = encoder.encode({ sequence, std::vector<std::byte>(input_size, symbol) });
  CHECK(overflow.encoding_ == dacoexec::detail::ans::block_encoding::raw);
}
