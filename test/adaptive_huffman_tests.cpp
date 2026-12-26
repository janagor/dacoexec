#include "archive_contract.hpp"
#include "cmake/strict/native_probes.hpp"
#include "support/archive_cases.hpp"
#include "support/archive_schedules.hpp"
#include "support/encode_cases.hpp"
#include "support/host_io.hpp"
#include "support/native_body.hpp"
#include "support/native_contract.hpp"
#include "support/native_encode.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <dacoexec/detail/adaptive_huffman/input_frame.hpp>
#include <dacoexec/detail/adaptive_huffman/pack.hpp>
#include <dacoexec/detail/adaptive_huffman/symbol_reader.hpp>
#include <dacoexec/detail/adaptive_huffman/tree.hpp>
#include <dacoexec/detail/codec/packed_output.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {
using dacoexec::detail::adaptive_huffman::tree;

auto valid_tree(tree const &model, unsigned count) -> bool
{
  if (model.at(tree::root).weight_ != count || model.at(tree::root).parent_ != tree::none
      || model.at(model.nyt()).weight_ != 0) {
    return false;
  }
  for (auto number = model.nyt(); number <= tree::root; ++number) {
    auto const &entry = model.at(number);
    if (number != tree::root) {
      if (entry.parent_ <= number || entry.weight_ > model.at(number + 1).weight_) { return false; }
      auto const &parent = model.at(entry.parent_);
      if ((number % 2 == 0 ? parent.left_ : parent.right_) != number) { return false; }
    }
    if (entry.leaf()) {
      if (number != model.nyt()
          && (entry.symbol_ >= tree::alphabet || model.find(static_cast<std::byte>(entry.symbol_)) != number)) {
        return false;
      }
    } else if (entry.left_ + 1 != entry.right_
               || entry.weight_ != model.at(entry.left_).weight_ + model.at(entry.right_).weight_) {
      return false;
    }
  }
  return true;
}

auto extend(tree const &model, unsigned length) -> void
{
  constexpr unsigned max_length = 7;
  if (length == max_length) { return; }
  for (unsigned value = 0; value < 4; ++value) {
    auto next = model;
    next.observe(static_cast<std::byte>(value));
    REQUIRE(valid_tree(next, length + 1));
    extend(next, length + 1);
  }
}
}// namespace

TEST_CASE("FGK keeps ordered siblings, symbol indexes and subtree weights after each update", "[adaptive-huffman]")
{
  tree model;
  REQUIRE(valid_tree(model, 0));
  extend(model, 0);
  for (unsigned value = 0; value < tree::alphabet * 2; ++value) {
    model.observe(static_cast<std::byte>(value % tree::alphabet));
    REQUIRE(valid_tree(model, value + 1));
  }
  CHECK(model.nyt() == 0);
}

namespace {
using bytes = std::vector<std::byte>;
namespace fgk = dacoexec::detail::adaptive_huffman;
constexpr std::byte letter{ 'A' };
constexpr std::byte zero{};
}// namespace

// Wire bytes from the DAH1 bit layout.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("DAH1 packs pre-update paths MSB first and rejects invalid padding and NYT literals", "[adaptive-huffman]")
{
  bytes const run(6, letter);
  bytes packed(run.size());
  packed.resize(fgk::pack(run, packed));
  CHECK(packed == bytes{ letter, std::byte{ 0xf8 } });
  CHECK(dacoexec::test::valid_body<fgk::packed_body>(packed, run.size()) == run);
  auto const reject = [](bytes const &body, std::size_t count) -> void {
    CHECK(dacoexec::test::invalid_body<fgk::packed_body>(body, count));
  };
  reject({ letter, std::byte{ 0xf9 } }, 6);
  reject({ letter, std::byte{ 0xf8 }, zero }, 6);
  reject({ letter }, 2);
  reject({ letter, zero }, 2);
  reject({ letter, std::byte{ 0x20 }, std::byte{ 0x80 } }, 2);
  // A, NYT B, six more A bits, then just the first edge towards B.
  reject({ letter, std::byte{ 0x21 }, std::byte{ 0x7e } }, 9);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

TEST_CASE("FGK handles all byte values and closes NYT when the alphabet is exhausted", "[adaptive-huffman]")
{
  tree model;
  bytes plain;
  bytes packed(static_cast<std::size_t>(tree::alphabet) * tree::alphabet);
  dacoexec::detail::codec::packed_output writer{ .storage_ = packed };
  for (unsigned i = 0; i < tree::alphabet; ++i) {
    plain.push_back(static_cast<std::byte>(i));
    REQUIRE(fgk::pack_symbol(model, plain.back(), writer));
  }
  packed.resize(writer.written_);
  CHECK(dacoexec::test::valid_body<fgk::packed_body>(packed, plain.size()) == plain);
  // Feed the exhausted tree's actual NYT path without updating it.
  std::vector<bool> reversed;
  for (auto number = model.nyt(); number != tree::root; number = model.at(number).parent_) {
    reversed.push_back(model.at(model.at(number).parent_).right_ == number);
  }
  fgk::symbol_reader exhausted{ .model_ = model };
  for (std::size_t i = 0; i != reversed.size(); ++i) {
    auto const step = exhausted.next(reversed.at(reversed.size() - i - 1), i);
    if (i + 1 == reversed.size()) {
      REQUIRE(step.error_if());
      CHECK(step.error_if()->code_ == dacoexec::errc::invalid_payload);
    } else {
      REQUIRE(step.has_value());
    }
  }
}

namespace {
auto fixture(char const *name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "adaptive_huffman" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}
}// namespace

namespace {
namespace adaptive = dacoexec::adaptive_huffman;
namespace contract = dacoexec::test::archive;
constexpr std::size_t sample_size = 6;
}// namespace

TEST_CASE("DAH1 follows the archive contract", "[adaptive-huffman][archive]")
{
  contract::known_archives const known{ .empty_ = fixture("empty.dah"),
    .raw_ = fixture("raw.dah"),
    .compressed_ = fixture("repeat.dah"),
    .plain_ = bytes(sample_size, letter) };
  dacoexec::test::check_native_contract<adaptive::decoder>(known);
  dacoexec::test::check_native_writer<adaptive::decoder, adaptive::encode_options>(known);
}

TEST_CASE("DAH1 resets history at full block boundaries", "[adaptive-huffman][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, letter);
    contract::span_sink encoded;
    auto const stats = dacoexec::test::encode_checked(plain, encoded, adaptive::encode_options{ .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::test::valid_archive<adaptive::decoder>(encoded.data_) == plain);
  }
}

namespace {
struct consuming_sink
{
  bytes data_;

  template<std::size_t extent> void write(std::span<std::byte const, extent> &chunk)
  {
    data_.insert(data_.end(), chunk.begin(), chunk.end());
    chunk = {};
  }
};
}// namespace

TEST_CASE("DAH1 emits RAW ties and verifies each frame before publication", "[adaptive-huffman][archive]")
{
  consuming_sink sink;
  bytes const tie(2, letter);
  bytes raw(tie.size());
  CHECK(fgk::pack(tie, raw) == tie.size());
  CHECK(dacoexec::test::encode_bytes<adaptive::encode_options>(tie) == fixture("tie.dah"));
  bytes const plain(2 * sample_size, letter);
  CHECK(
    dacoexec::test::encode_checked(plain, sink, adaptive::encode_options{ .block_size_ = sample_size }).frames_ == 2);
  auto const archive = std::move(sink.data_);
  sink.data_.clear();
  auto const decoded =
    dacoexec::test::read_archive<adaptive::decoder>(archive, sink, { .max_frame_size_ = sample_size });
  REQUIRE(decoded.has_value());
  CHECK(decoded.value_if()->frames_ == 2);
  CHECK(sink.data_ == plain);
  sink.data_.clear();
  auto const duplicate = fixture("duplicate.dah");
  auto const damaged =
    dacoexec::test::read_archive<adaptive::decoder>(duplicate, sink, { .max_frame_size_ = sample_size });
  REQUIRE(damaged.error_if());
  CHECK(damaged.error_if()->code_ == dacoexec::errc::invalid_payload);
  CHECK(sink.data_ == bytes(sample_size, letter));
}

TEST_CASE("DAH1 matches independent paths, orders and weights after each symbol", "[adaptive-huffman][archive]")
{
  std::ifstream trace(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "adaptive_huffman" / "trace.txt");
  REQUIRE(trace.is_open());
  tree model;
  bytes plain;
  unsigned symbol = 0;
  unsigned count = 0;
  while (trace >> symbol >> count) {
    plain.push_back(static_cast<std::byte>(symbol));
    model.observe(plain.back());
    REQUIRE(std::cmp_equal(count, tree::none - model.nyt()));
    for (unsigned i = 0; i < count; ++i) {
      unsigned order = 0;
      unsigned weight = 0;
      int expected = -1;
      std::string path;
      REQUIRE(static_cast<bool>(trace >> order >> path >> weight >> expected));
      auto number = tree::root;
      if (path != "-") {
        for (auto edge : path) {
          auto const &branch = model.at(number);
          REQUIRE(!branch.leaf());
          number = edge == '0' ? branch.left_ : branch.right_;
        }
      }
      CHECK(number == order);
      CHECK(model.at(number).weight_ == weight);
      CHECK(model.at(number).symbol_ == (expected < 0 ? tree::none : expected));
    }
  }
  CHECK(trace.eof());
  CHECK(dacoexec::test::encode_bytes<adaptive::encode_options>(plain) == fixture("mixed.dah"));
  CHECK(dacoexec::test::valid_archive<adaptive::decoder>(fixture("mixed.dah")) == plain);
}

TEST_CASE("FGK bit transitions follow the independent trace and reject repeated introductions", "[adaptive-huffman]")
{
  fgk::symbol_reader reader;
  auto const archive = fixture("mixed.dah");
  constexpr std::size_t body = contract::archive_header + contract::frame_header;
  auto const payload = std::span(archive).subspan(body, archive.size() - body - contract::frame_header);
  bytes actual;
  std::uint64_t position = 0;
  for (auto value : payload) {
    for (unsigned left = dacoexec::detail::support::bits_per_byte; left != 0; --left) {
      auto const step = reader.next((std::to_integer<unsigned>(value) >> (left - 1)) & 1U, position++);
      REQUIRE(step.has_value());
      if (step.value_if()->complete_) {
        actual.push_back(step.value_if()->value_);
        REQUIRE(valid_tree(reader.model_, static_cast<unsigned>(actual.size())));
        if (actual.size() == std::to_integer<unsigned>(archive.at(contract::archive_header + 1))) { break; }
      }
    }
  }
  CHECK(actual == dacoexec::test::valid_archive<adaptive::decoder>(archive));
  fgk::symbol_reader duplicate;
  for (unsigned bit = 0; bit != 2 * dacoexec::detail::support::bits_per_byte; ++bit) {
    REQUIRE(duplicate.next(0, bit).has_value());
  }
  auto const rejected = duplicate.next(false, std::uint64_t{ 2 } * dacoexec::detail::support::bits_per_byte);
  REQUIRE(rejected.error_if());
  CHECK(rejected.error_if()->bit_offset_ == dacoexec::detail::support::bits_per_byte + 1);
}

TEST_CASE("DAH1 checked driver agrees with independent archives across fragmented input", "[adaptive-huffman]")
{
  using decoder = adaptive::decoder;
  CHECK(dacoexec::test::native_checks() == 0);
  for (auto const *name : { "empty.dah", "raw.dah", "repeat.dah", "mixed.dah", "tie.dah" }) {
    auto const wire = fixture(name);
    CHECK(dacoexec::test::encode_bytes<adaptive::encode_options>(
            dacoexec::test::valid_archive<decoder>(wire, { .max_frame_size_ = contract::default_block }))
          == wire);
    REQUIRE(dacoexec::test::check_archive_input<decoder>(wire));
  }
  for (auto const *name : { "padding.dah", "duplicate.dah" }) {
    auto const wire = fixture(name);
    CHECK(dacoexec::test::archive_error<decoder>(wire, { .max_frame_size_ = contract::default_block })
          == dacoexec::errc::invalid_payload);
    REQUIRE(dacoexec::test::check_archive_input<decoder>(wire));
  }
  CHECK(dacoexec::test::valid_body<fgk::packed_body>(bytes{ letter, std::byte{ 0xf8 } }, sample_size)
        == bytes(sample_size, letter));
}

TEST_CASE("Bounded MSB fields respect the final bit and leave no stale padding", "[adaptive-huffman]")
{
  using dacoexec::detail::codec::packed_output;
  constexpr std::size_t octets = 3;
  constexpr unsigned width = 12;
  constexpr unsigned words = 1U << width;
  for (unsigned value = 0; value != words; ++value) {
    std::array<std::byte, octets> output{ std::byte{ 1 }, std::byte{ 1 }, std::byte{ 1 } };
    packed_output writer{ .storage_ = output };
    REQUIRE(writer.field<width>(value));
    CHECK(writer.written_ == 2);
    CHECK(output.front() == static_cast<std::byte>(value >> 4U));
    CHECK(output.at(1) == static_cast<std::byte>(value << 4U));
    REQUIRE(writer.field<width>(value));
    CHECK(output.at(1) == static_cast<std::byte>((value << 4U) | (value >> 8U)));
    CHECK(output.back() == static_cast<std::byte>(value));
    CHECK_FALSE(writer.bit(false));
  }
}

TEST_CASE("DAH1 bounded candidate and serializer match the independent FGK archives", "[adaptive-huffman]")
{
  using dacoexec::test::valid_archive;
  using dacoexec::test::page_source;
  using dacoexec::test::bounded_sink;
  for (auto const *name : { "empty.dah", "raw.dah", "repeat.dah", "mixed.dah", "tie.dah" }) {
    auto const expected = fixture(name);
    auto const plain = valid_archive<adaptive::decoder>(expected, { .max_frame_size_ = contract::default_block });
    page_source source{ .remaining_ = plain };
    bytes output(expected.size());
    bounded_sink sink{ .storage_ = output };
    auto const status =
      adaptive::encode(source, sink, adaptive::encode_options{ .block_size_ = contract::default_block }, {});
    REQUIRE(status.has_value());
    CHECK(status.value_if()->output_bytes_ == output.size());
    CHECK(output == expected);
  }
}
