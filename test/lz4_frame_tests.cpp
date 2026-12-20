#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/lz4/descriptor.hpp>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace {
namespace impl = dacoexec::detail::lz4;
using bytes = std::vector<std::byte>;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;

auto descriptor_of(std::vector<unsigned char> data) -> impl::descriptor
{
  impl::frame_reader reader(data);
  return impl::read_descriptor(reader);
}
}// namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Independent xxHash vectors and LZ4 wire
// bytes.
TEST_CASE("LZ4 XXH32 digests match upstream across arbitrary splits", "[lz4][frame]")
{
  CHECK(impl::checksum({}) == 0x02cc5d05U);
  bytes data(79);
  for (std::size_t i = 0; i < data.size(); ++i) { data.at(i) = static_cast<std::byte>(i); }
  for (std::size_t i = 0; i <= data.size(); ++i) {
    impl::xxh32 hash;
    hash.update(std::span(data).first(i));
    hash.update({});
    hash.update(std::span(data).subspan(i));
    CHECK(hash.digest() == 0xe4df6b69U);
  }
}

TEST_CASE("LZ4 descriptor checks all FLG and BD fields and optional size", "[lz4][frame]")
{
  CHECK(descriptor_of({ 0x64, 0x40, 0xa7 }).maximum_ == 65536);
  auto const sized = descriptor_of({ 0x48, 0x70, 1, 2, 3, 4, 5, 6, 7, 8, 0xfd });
  CHECK(sized.maximum_ == 4194304);
  CHECK(sized.size_ == 0x0807060504030201ULL);
  for (auto bad : { 0U, 0x30U, 0x41U, 0x80U, 0xc0U }) {
    CHECK_THROWS_MATCHES(
      descriptor_of({ 0x64, static_cast<unsigned char>(bad), 0xa7 }), exception, error_is(errc::invalid_archive));
  }
  CHECK_THROWS_MATCHES(descriptor_of({ 0x84, 0x40 }), exception, error_is(errc::invalid_archive));
  CHECK_THROWS_MATCHES(descriptor_of({ 0x66, 0x40 }), exception, error_is(errc::invalid_archive));
  CHECK_THROWS_MATCHES(descriptor_of({ 0x65, 0x40 }), exception, error_is(errc::unsupported_coder));
  CHECK_THROWS_MATCHES(descriptor_of({ 0x68, 0x40, 1 }), exception, error_is(errc::truncated_input));
  CHECK_THROWS_MATCHES(descriptor_of({ 0x64, 0x40, 0 }), exception, error_is(errc::checksum_mismatch));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
