#include "support/archive_schedules.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/arithmetic_decoder.hpp>
#include <dacoexec/detail/arithmetic/parallel_decoder.hpp>
#include <dacoexec/detail/arithmetic/payload.hpp>
#include <dacoexec/detail/codec/output_frame.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {
auto read(std::filesystem::path const &path) -> std::vector<char>
{
  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.is_open());
  return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
}
}// namespace

TEST_CASE("Committed DAC1 archives preserve decoding and exact encoding", "[arithmetic][compatibility]")
{
  auto const directory = std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "dac1";
  using coder = dacoexec::arithmetic::entropy_coder;

  struct fixture
  {
    char const *name;
    coder coder_;
    unsigned tag;
    bool exact;
  };

  for (auto const &[name, selected, tag, exact] : { fixture{ "static-golden", coder::static_range, 0x01, true },
         fixture{ "adaptive-repeated", coder::adaptive_range, 0x02, true },
         fixture{ "adaptive-rescale-unseen", coder::adaptive_range, 0x02, true },
         fixture{ "binary-zeros", coder::binary, 0x03, true },
         fixture{ "binary-ones", coder::binary, 0x03, true },
         fixture{ "binary-uniform", coder::binary, 0x03, false },
         fixture{ "context-zeros", coder::context_binary, 0x04, true },
         fixture{ "context-mixed", coder::context_binary, 0x04, true },
         fixture{ "empty", coder::static_range, 0xff, true },
         fixture{ "raw", coder::static_range, 0x00, true } }) {
    CAPTURE(name);
    auto const wire = read(directory / (std::string(name) + ".dac"));
    auto const plain = read(directory / (std::string(name) + ".bin"));
    auto const expected = std::as_bytes(std::span(plain));
    auto const archive = std::as_bytes(std::span(wire));
    using reader = dacoexec::arithmetic::decoder;
    static_assert(sizeof(reader) < 16384);
    CHECK(dacoexec::test::check_archive_input<reader>(archive));
    reader decoder;
    std::vector<std::byte> scratch(65536);
    std::vector<std::byte> actual(expected.size());
    REQUIRE(decoder.reset({ .max_frame_size_ = scratch.size() }, scratch).has_value());
    auto const status = decoder.step(archive, true, actual, 1000000);
    REQUIRE(status.value_if());
    REQUIRE(*status.value_if() == dacoexec::step_status::done);
    CHECK(std::ranges::equal(actual, expected));
    REQUIRE(archive.size() > 8);
    REQUIRE(std::to_integer<unsigned>(archive[8]) == tag);
    // The independent uniform binary seed deliberately bypasses RAW fallback.
    if (exact) { CHECK(std::ranges::equal(dacoexec::arithmetic::compress(plain, { .coder_ = selected }), archive)); }
  }
}

TEST_CASE("DAC1 mixed profiles dispatch and verify independently at every split", "[arithmetic][compatibility]")
{
  auto const directory = std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "dac1";
  std::vector<char> wire;
  std::vector<char> plain;
  for (auto const *name : { "static-golden",
         "binary-uniform",
         "raw",
         "adaptive-repeated",
         "context-zeros",
         "binary-ones",
         "static-golden" }) {
    auto const archive = read(directory / (std::string(name) + ".dac"));
    auto const source = read(directory / (std::string(name) + ".bin"));
    wire.insert(wire.end(), archive.begin() + (wire.empty() ? 0 : 8), archive.end() - 13);
    plain.insert(plain.end(), source.begin(), source.end());
  }
  auto const empty = read(directory / "empty.dac");
  wire.insert(wire.end(), empty.end() - 13, empty.end());
  using reader = dacoexec::arithmetic::decoder;
  auto const bytes = std::as_bytes(std::span(wire));
  for (std::size_t split = 0; split <= bytes.size(); ++split) {
    REQUIRE(dacoexec::test::compare_archive_schedules<reader>(bytes, 17, split, plain.size()));
  }
  reader decoder;
  std::vector<std::byte> scratch(plain.size(), std::byte{ 0xff });
  std::vector<std::byte> output(plain.size());
  REQUIRE(decoder.reset({ plain.size(), plain.size() }, scratch).has_value());
  auto const done = decoder.step(bytes, true, output, 1000000);
  REQUIRE(done.value_if());
  CHECK(*done.value_if() == dacoexec::step_status::done);
  CHECK(decoder.progress().frames_ == 7);
  CHECK(std::ranges::equal(output, std::as_bytes(std::span(plain))));
}

TEST_CASE("DAC1 acquired batches finish pending symbols and diagnose malformed models", "[arithmetic][compatibility]")
{
  namespace impl = dacoexec::detail::arithmetic;
  auto const directory = std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "dac1";

  struct sink
  {
    std::vector<std::byte> bytes_;

    void write(std::span<std::byte const> &page) { bytes_.insert(bytes_.end(), page.begin(), page.end()); }
  };

  for (auto const *name : { "static-golden", "raw", "adaptive-repeated", "context-zeros", "binary-uniform", "empty" }) {
    auto const archive = read(directory / (std::string(name) + ".dac"));
    auto const expected = read(directory / (std::string(name) + ".bin"));
    auto bytes = std::as_bytes(std::span(archive));
    sink output;
    impl::batch_source<decltype(bytes), sink> source{ bytes, &output, {} };
    source.initialize();
    while (auto frame = source.next()) {
      auto verified = impl::batch_worker{}(std::move(*frame));
      REQUIRE_FALSE(verified.diagnostic_);
      source.commit(std::move(verified));
    }
    REQUIRE_FALSE(source.diagnostic_);
    CHECK(std::ranges::equal(output.bytes_, std::as_bytes(std::span(expected))));
    CHECK(source.finish().input_bytes_ == bytes.size());
  }
  auto archive = read(directory / "static-golden.dac");
  archive.at(22) = 0;
  auto bytes = std::as_bytes(std::span(archive));
  sink output;
  impl::batch_source<decltype(bytes), sink> source{ bytes, &output, {} };
  source.initialize();
  CHECK_FALSE(source.next());
  REQUIRE(source.diagnostic_);
  CHECK(
    *source.diagnostic_ == dacoexec::failure{ dacoexec::errc::invalid_frame, dacoexec::field::normalized_counts, 176 });
}

TEST_CASE("DAC1 capped candidates reproduce complete legacy frame bytes", "[arithmetic][compatibility]")
{
  namespace impl = dacoexec::detail::arithmetic;
  using coder = dacoexec::arithmetic::entropy_coder;

  struct destination
  {
    std::vector<std::byte> bytes_;

    auto write(std::span<std::byte const> part) -> dacoexec::result<void>
    {
      bytes_.insert(bytes_.end(), part.begin(), part.end());
      return dacoexec::result<void>::success();
    }
  };

  dacoexec::detail::codec::output_frame<impl::packed_candidate> frame;
  std::mt19937 random{ 69 };
  for (auto selected : { coder::static_range, coder::adaptive_range, coder::binary, coder::context_binary }) {
    frame.candidate_.coder_ = selected;
    for (auto alphabet : { 1U, 3U, 17U, 256U }) {
      for (auto size : { 1U, 4U, 5U, 7U, 8U, 9U, 10U, 11U, 12U, 15U, 16U, 256U, 4096U, 33000U }) {
        CAPTURE(selected, alphabet, size);
        std::vector<std::byte> source(size);
        for (auto &value : source) { value = static_cast<std::byte>(random() % alphabet); }
        auto const expected = dacoexec::arithmetic::compress(source, { .coder_ = selected });
        REQUIRE(frame.prepare(source).has_value());
        CHECK(frame.candidate_.payload_.size() <= size);
        destination output;
        REQUIRE(frame.emit(output, source).has_value());
        CHECK(std::ranges::equal(output.bytes_, std::span(expected).subspan(8, expected.size() - 21)));
      }
    }
  }
}
