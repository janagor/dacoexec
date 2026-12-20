#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/snappy/stream.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <string_view>
#include <vector>

namespace {
namespace impl = dacoexec::detail::snappy;
using bytes = std::vector<std::byte>;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;

struct consuming_sink
{
  bytes output_;

  void write(std::span<std::byte const> &data)
  {
    output_.insert(output_.end(), data.begin(), data.end());
    data = {};
  }
};
}// namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Exact format vectors.
TEST_CASE("Snappy checksum, identifier and member boundaries", "[snappy]")
{
  constexpr std::string_view reference = "123456789";
  CHECK(impl::masked_crc32c(std::as_bytes(std::span(reference))) == 0xc78ab0e5U);
  CHECK(impl::masked_crc32c({}) == 0xa282ead8U);
  bytes const plain(65537, std::byte{ 1 });
  consuming_sink encoded;
  auto const stats = impl::encode_stream(plain, encoded, 65536);
  CHECK(stats.frames_ == 2);
  CHECK(stats.output_bytes_ == encoded.output_.size());
  CHECK(encoded.output_.at(10) == std::byte{ 0 });
  CHECK(encoded.output_.at(encoded.output_.size() - 9) == std::byte{ 1 });
  consuming_sink decoded;
  CHECK(impl::decode_stream(encoded.output_, decoded, plain.size()).frames_ == 2);
  CHECK(decoded.output_ == plain);
  decoded.output_.clear();
  CHECK_THROWS_MATCHES(
    impl::decode_stream(encoded.output_, decoded, 65536), exception, error_is(errc::output_limit_exceeded));
  CHECK(decoded.output_ == bytes(65536, std::byte{ 1 }));
  decoded.output_.clear();
  encoded.output_.back() ^= std::byte{ 1 };
  CHECK_THROWS_MATCHES(
    impl::decode_stream(encoded.output_, decoded, plain.size()), exception, error_is(errc::checksum_mismatch));
  CHECK(decoded.output_ == bytes(65536, std::byte{ 1 }));
}

TEST_CASE("Snappy validates identifiers, mandatory chunks, padding and size bounds", "[snappy]")
{
  consuming_sink empty;
  bytes const plain;
  static_cast<void>(impl::encode_stream(plain, empty, 1));
  CHECK(empty.output_.size() == 10);
  auto const reject = [&](std::initializer_list<unsigned> suffix, errc code) -> void {
    auto data = empty.output_;
    for (auto byte : suffix) { data.push_back(static_cast<std::byte>(byte)); }
    consuming_sink sink;
    CHECK_THROWS_MATCHES(impl::decode_stream(data, sink, 100000), exception, error_is(code));
    CHECK(sink.output_.empty());
  };
  reject({ 2, 0, 0, 0 }, errc::unsupported_coder);
  reject({ 127, 0, 0, 0 }, errc::unsupported_coder);
  reject({ 255, 0, 0, 0 }, errc::invalid_archive);
  reject({ 255, 6, 0, 0, 0 }, errc::invalid_archive);
  reject({ 254, 1, 0, 0 }, errc::truncated_input);
  reject({ 1, 3, 0, 0 }, errc::invalid_payload);
  reject({ 1, 5, 0, 1 }, errc::invalid_payload);
  reject({ 0, 255, 255, 255 }, errc::invalid_payload);
  reject({ 0, 7, 0, 0, 0, 0, 0, 0, 129, 128, 4 }, errc::invalid_payload);
  auto stream = empty.output_;
  for (auto value : { 254, 2, 0, 0, 0, 0, 128, 1, 0, 0, 42 }) { stream.push_back(static_cast<std::byte>(value)); }
  stream.insert(stream.end(), empty.output_.begin(), empty.output_.end());
  consuming_sink decoded;
  auto const stats = impl::decode_stream(stream, decoded, 0);
  CHECK(stats.input_bytes_ == stream.size());
  CHECK(stats.frames_ == 0);
  CHECK(decoded.output_.empty());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
