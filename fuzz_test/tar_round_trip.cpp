#include "../test/support/tar_schedules.hpp"
#include <cstdlib>
#include <dacoexec/tar.hpp>
#include <vector>

namespace {
struct single_file
{
  std::span<std::byte const> bytes_;
  std::string name_;
  bool sent_{};

  auto next() -> dacoexec::tar::next_file
  {
    if (sent_) { return dacoexec::tar::next_file::success({}); }
    sent_ = true;
    return dacoexec::tar::next_file::success(dacoexec::tar::file{ name_, bytes_.size() });
  }

  auto operator()(std::span<std::byte> page) -> dacoexec::read_result
  {
    auto const count = std::min(page.size(), bytes_.size());
    std::ranges::copy(bytes_.first(count), page.begin());
    bytes_ = bytes_.subspan(count);
    return { .count_ = count, .final_ = bytes_.empty() };
  }
};
}// namespace

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  if (size > 4096) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  single_file source{ input, std::string(size + 1, 'a') };
  if (size == 4096) { source.name_.pop_back(); }
  if (size > 1) { source.name_[data[0] % size] = '/'; }
  std::vector<std::byte> wire;
  auto sink = [&](std::span<std::byte const> bytes) -> write_result {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  auto const encoded = tar::encode(source, sink, { .pax_ = true });
  if (!encoded.has_value() || encoded.value_if()->output_bytes_ != wire.size()) { std::abort(); }
  auto const seen = test::observe_tar(wire, { .split_ = wire.size() / 2, .quota_ = 8, .page_ = 42 });
  if (seen.error_ || seen.verified_ != size || seen.hash_ != detail::support::crc32(input)
      || seen.names_ != detail::support::crc32(std::as_bytes(std::span(source.name_)))) {
    std::abort();
  }
  return 0;
}
