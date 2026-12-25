// Standalone release measurement. See docs/tracing.md.
#include "../test/support/encode_cases.hpp"
#include "../test/support/peak_allocations.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/trace.hpp>
#include <dacoexec/zlib.hpp>
#include <iostream>
#include <limits>
#include <span>
#include <variant>
#include <vector>

namespace {
namespace tr = dacoexec::trace;
using bytes = std::vector<std::byte>;
enum class mode : std::uint8_t { disabled, counting, bounded };

struct collector
{
  std::span<tr::event> slots_;
  std::span<unsigned> widths_;
  std::uint64_t calls_ = 0;

  auto operator()(tr::event const &record) noexcept -> tr::control
  {
    ++calls_;
    if (slots_.empty()) { return tr::control::proceed; }
    auto &saved = slots_.front();
    saved = record;
    if (auto *table = std::get_if<tr::table>(&saved.data_)) {
      auto const count = table->widths_.size();
      if (count > widths_.size()) { std::abort(); }
      std::ranges::copy(table->widths_, widths_.begin());
      table->widths_ = widths_.first(count);
      widths_ = widths_.subspan(count);
    }
    slots_ = slots_.subspan(1);
    return slots_.empty() ? tr::control::suppress : tr::control::proceed;
  }
};

template<class Decoder, mode kind> void measure(bytes const &plain, char const *name, bytes const &wire)
{
  Decoder decoder;
  bytes output(plain.size());
  constexpr std::size_t capacity = 128;
  constexpr std::size_t maximum_widths = 286;
  // Both vectors are mutable storage borrowed by the bounded observer.
  // NOLINTBEGIN(misc-const-correctness)
  std::vector<tr::event> events(capacity);
  std::vector<unsigned> storage(capacity * maximum_widths);
  // NOLINTEND(misc-const-correctness)
  constexpr unsigned iterations = 32;
  constexpr std::size_t batches = 5;
  std::array<double, batches> times{};
  std::uint64_t records = 0;
  for (auto &time : times) {
    dacoexec::test::peak_allocations const counter;
    auto const start = std::chrono::steady_clock::now();
    for (unsigned iteration = 0; iteration < iterations; ++iteration) {
      if (!decoder.reset({ .max_output_bytes_ = plain.size() }).has_value()) { std::abort(); }
      constexpr auto work = std::numeric_limits<dacoexec::work_quota>::max();
      if constexpr (kind == mode::disabled) {
        if (!decoder.step(wire, true, output, work).has_value()) { std::abort(); }
      } else {
        collector observer{ .slots_ = std::span(events).first(kind == mode::bounded ? capacity : 0),
          .widths_ = storage };
        if (!decoder.step(wire, true, output, work, observer).has_value()) { std::abort(); }
        auto const report = decoder.observation();
        records = report.records_;
        if (records != observer.calls_ + report.omitted_) { std::abort(); }
        if constexpr (kind == mode::bounded) {
          if (events.back().sequence_ != capacity || observer.calls_ != capacity) { std::abort(); }
        }
      }
      if (!decoder.progress().complete_ || decoder.progress().written_ != plain.size()) { std::abort(); }
    }
    time = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (counter.attempts() != 0 || plain != output) { std::abort(); }
  }
  std::ranges::sort(times);
  std::cout << name << " " << iterations / times.at(2) << " MiB/s, events " << records << '\n';
}

template<class Decoder, class Options> void compare(char const *codec, bytes const &plain)
{
  auto const wire = dacoexec::test::encode_bytes<Options>(plain);
  std::cout << codec << '\n';
  measure<Decoder, mode::disabled>(plain, "disabled", wire);
  measure<Decoder, mode::counting>(plain, "counting", wire);
  measure<Decoder, mode::bounded>(plain, "bounded", wire);
}
}// namespace

auto main() -> int
try {
  constexpr std::size_t mebibyte = 1U << 20U;
  constexpr unsigned run = 32;
  constexpr unsigned symbols = 251;
  bytes plain(mebibyte);
  for (std::size_t index = 0; index < plain.size(); ++index) {
    plain.at(index) = static_cast<std::byte>((index / run) % symbols);
  }
  compare<dacoexec::deflate::decoder, dacoexec::deflate::encode_options>("deflate", plain);
  compare<dacoexec::zlib::decoder, dacoexec::zlib::encode_options>("zlib", plain);
  compare<dacoexec::gzip::decoder, dacoexec::gzip::encode_options>("gzip", plain);
} catch (...) {
  return 1;
}
