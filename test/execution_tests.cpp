#include "cmake/strict/huffman_cases.hpp"
#include "support/ans_frames.hpp"
#include "support/archive_cases.hpp"
#include "support/encode_cases.hpp"
#include "support/stream_cases.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/ans_decoder.hpp>
#include <dacoexec/detail/ans/parallel_execution.hpp>
#include <dacoexec/detail/byte_block.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/execution/ordered_parallel.hpp>
#include <dacoexec/detail/huffman/input_frame.hpp>
#include <dacoexec/detail/huffman/parallel_decoder.hpp>
#include <dacoexec/detail/huffman/parallel_encoder.hpp>
#include <dacoexec/detail/huffman/parallel_execution.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/execution.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/result.hpp>
#include <exec/static_thread_pool.hpp>
#include <stdexec/execution.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <future>
#include <ios>
#include <iterator>
#include <latch>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <random>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
namespace huffman = dacoexec::detail::huffman;
using bytes = std::vector<std::byte>;
constexpr std::size_t block_size = 256;
constexpr std::size_t batch_size = dacoexec::detail::execution::default_max_in_flight;
constexpr std::array worker_counts{ 1U, 2U, 4U, 8U };
constexpr std::array block_counts{ std::size_t{ 0 },
  std::size_t{ 1 },
  batch_size,
  batch_size + 1,
  (batch_size * 2) + 1 };
constexpr std::uint32_t random_seed = 1729;
enum class input_kind : std::uint8_t { random, single_symbol, repeated_pattern };
constexpr std::array input_kinds{ input_kind::random, input_kind::single_symbol, input_kind::repeated_pattern };
constexpr std::array input_pattern{ std::byte{ 'a' }, std::byte{ 'b' }, std::byte{ 'c' } };

constexpr int value_completion = 0;
constexpr int stopped_completion = 1;
constexpr int error_completion = 2;
constexpr std::size_t completion_stress_items = 4096;
constexpr std::size_t completion_stress_iterations = 8;
constexpr std::size_t destructive_iterations = 64;
constexpr auto synchronization_timeout = std::chrono::seconds{ 10 };

class timed_gate
{
public:
  explicit timed_gate(std::size_t count) : remaining_(count) {}

  auto arrive() -> void
  {
    std::scoped_lock const lock(mutex_);
    if (remaining_ != 0) { --remaining_; }
    condition_.notify_all();
  }

  [[nodiscard]] auto wait() -> bool
  {
    std::unique_lock lock(mutex_);
    return condition_.wait_for(lock, synchronization_timeout, [this]() -> bool { return remaining_ == 0; });
  }

private:
  std::mutex mutex_;
  std::condition_variable condition_;
  std::size_t remaining_;
};

using erased_operation = std::unique_ptr<void, void (*)(void *)>;

struct destructive_receiver
{
  using receiver_concept = stdexec::receiver_tag;
  erased_operation *operation_;
  std::shared_ptr<std::promise<int>> promise_;
  std::atomic<std::size_t> *completions_;
  stdexec::inplace_stop_token token_;

  [[nodiscard]] auto get_env() const noexcept -> stdexec::prop<stdexec::get_stop_token_t, stdexec::inplace_stop_token>
  { return { stdexec::get_stop_token, token_ }; }

  auto complete(int outcome) const noexcept -> void
  {
    auto *operation = operation_;
    auto promise = promise_;
    auto *completions = completions_;
    completions->fetch_add(1);
    operation->reset();// destroys this receiver, its parent and child states
    promise->set_value(outcome);
  }

  template<class T> auto set_value([[maybe_unused]] T &&value) noexcept -> void { complete(value_completion); }

  auto set_error([[maybe_unused]] std::exception_ptr const &error) const noexcept -> void
  { complete(error_completion); }

  auto set_error(dacoexec::failure) const noexcept -> void { complete(error_completion); }

  auto set_stopped() const noexcept -> void { complete(stopped_completion); }
};

template<class Sender>
auto start_destructive(Sender sender, destructive_receiver receiver, erased_operation &storage) -> void
{
  using operation_type = stdexec::connect_result_t<Sender, destructive_receiver>;
  // Immovable operation state is constructed directly in type-erased owning storage.
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
  auto *operation = new operation_type(stdexec::connect(std::move(sender), std::move(receiver)));
  // Immovable operation state is constructed directly in type-erased owning storage.
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
  storage = erased_operation(operation, [](void *pointer) -> void { delete static_cast<operation_type *>(pointer); });
  stdexec::start(*operation);
}

struct vector_sink
{
  bytes bytes_;

  auto write(std::span<std::byte const> data) -> void { bytes_.insert(bytes_.end(), data.begin(), data.end()); }
};

struct completion_receiver
{
  using receiver_concept = stdexec::receiver_tag;
  std::promise<int> *promise_;
  stdexec::inplace_stop_token token_;

  [[nodiscard]] auto get_env() const noexcept -> stdexec::prop<stdexec::get_stop_token_t, stdexec::inplace_stop_token>
  { return { stdexec::get_stop_token, token_ }; }

  template<class T> auto set_value([[maybe_unused]] T &&value) noexcept -> void { promise_->set_value(0); }

  auto set_error(std::exception_ptr error) const noexcept -> void { promise_->set_exception(std::move(error)); }

  auto set_error(dacoexec::failure) const noexcept -> void { promise_->set_value(error_completion); }

  auto set_stopped() const noexcept -> void { promise_->set_value(1); }
};

constexpr std::size_t environment_marker = 73;

struct marker_query
{
  template<class Environment>
  [[nodiscard]] auto operator()(Environment const &environment) const noexcept -> decltype(environment.query(*this))
  { return environment.query(*this); }

  [[nodiscard]] static constexpr auto query([[maybe_unused]] stdexec::forwarding_query_t query) noexcept -> bool
  { return true; }
};

struct marker_receiver
{
  using receiver_concept = stdexec::receiver_tag;
  completion_receiver completion_;

  struct environment
  {
    stdexec::inplace_stop_token token_;

    [[nodiscard]] auto query([[maybe_unused]] stdexec::get_stop_token_t query) const noexcept
      -> stdexec::inplace_stop_token
    { return token_; }

    [[nodiscard]] static auto query([[maybe_unused]] marker_query query) noexcept -> std::size_t
    { return environment_marker; }
  };

  [[nodiscard]] auto get_env() const noexcept -> environment { return { completion_.token_ }; }

  template<class T> auto set_value(T &&value) noexcept -> void { completion_.set_value(std::forward<T>(value)); }

  auto set_error(std::exception_ptr error) const noexcept -> void { completion_.set_error(std::move(error)); }

  auto set_error(dacoexec::failure error) const noexcept -> void { completion_.set_error(error); }

  auto set_stopped() const noexcept -> void { completion_.set_stopped(); }
};

struct marker_observer
{
  std::atomic<std::size_t> *observed_;

  auto operator()(std::size_t marker) const -> void { observed_->store(marker); }
};

struct environment_scheduler
{
  using scheduler_concept = stdexec::scheduler_tag;
  std::atomic<std::size_t> *observed_;

  [[nodiscard]] auto schedule() const
    -> decltype(stdexec::then(stdexec::read_env(marker_query{}), marker_observer{ observed_ }))
  { return stdexec::then(stdexec::read_env(marker_query{}), marker_observer{ observed_ }); }

  auto operator==(environment_scheduler const &) const noexcept -> bool = default;
};

struct integer_source
{
  using input_type = std::size_t;

  struct result_type
  {
    std::size_t value_ = 0;
    std::optional<dacoexec::failure> diagnostic_{};
  };

  std::optional<dacoexec::failure> diagnostic_{};
  std::size_t count_;
  std::vector<std::size_t> *committed_;
  std::atomic<std::size_t> *acquired_;
  std::size_t cursor_ = 0;

  auto initialize() -> void {}

  auto next() -> std::optional<std::size_t>
  {
    if (cursor_ == count_) { return std::nullopt; }
    acquired_->fetch_add(1);
    return cursor_++;
  }

  auto commit(result_type const &item) const -> void { committed_->push_back(item.value_); }

  [[nodiscard]] auto finish() const -> std::size_t { return committed_->size(); }
};

template<class Scheduler> struct throwing_scheduler
{
  using scheduler_concept = stdexec::scheduler_tag;
  Scheduler scheduler_;
  std::size_t *submissions_;
  std::size_t fail_at_;

  [[nodiscard]] auto schedule() const -> stdexec::schedule_result_t<Scheduler>
  {
    if ((*submissions_)++ == fail_at_) { throw std::runtime_error("submission failed"); }
    return stdexec::schedule(scheduler_);
  }

  auto operator==(throwing_scheduler const &) const noexcept -> bool = default;
};

struct schedule_failure
{
  auto operator()() const -> void { throw std::runtime_error("scheduler failed"); }
};

template<class Scheduler> struct error_scheduler
{
  using scheduler_concept = stdexec::scheduler_tag;
  Scheduler scheduler_;

  [[nodiscard]] auto schedule() const -> decltype(stdexec::then(stdexec::schedule(scheduler_), schedule_failure{}))
  { return stdexec::then(stdexec::schedule(scheduler_), schedule_failure{}); }

  auto operator==(error_scheduler const &) const noexcept -> bool = default;
};
}// namespace

TEST_CASE("Parallel DHF1 matches sequential output and round trips", "[execution]")
{
  constexpr std::array tail_sizes{ std::size_t{ 0 }, std::size_t{ 1 } };
  // Fixed seed makes failures reproducible.
  std::mt19937 random(random_seed);
  for (auto const workers : worker_counts) {
    exec::static_thread_pool pool{ workers };
    for (auto const count : block_counts) {
      for (auto const tail : tail_sizes) {
        for (auto const kind : input_kinds) {
          bytes input((count * block_size) + tail, std::byte{ 'x' });
          if (kind == input_kind::random) {
            for (auto &byte : input) { byte = static_cast<std::byte>(random()); }
          } else if (kind == input_kind::repeated_pattern) {
            for (std::size_t index = 0; index < input.size(); ++index) {
              input.at(index) = input_pattern.at(index % input_pattern.size());
            }
          }
          vector_sink sequential;
          auto const expected = dacoexec::test::encode_checked(
            input, sequential, dacoexec::huffman::encode_options{ .block_size_ = block_size });
          vector_sink parallel;
          auto sender = huffman::encode_parallel_on(
            pool.get_scheduler(), input, parallel, { .block_size_ = block_size, .max_in_flight_ = batch_size });
          REQUIRE(parallel.bytes_.empty());
          auto result = stdexec::sync_wait(std::move(sender));
          REQUIRE(result.has_value());
          REQUIRE(parallel.bytes_ == sequential.bytes_);
          if (!result) {
            FAIL("Parallel encoding completed stopped");
            return;
          }
          auto const &[actual] = *result;
          REQUIRE(actual.input_bytes_ == expected.input_bytes_);
          REQUIRE(actual.output_bytes_ == expected.output_bytes_);
          REQUIRE(actual.frames_ == expected.frames_);
          vector_sink decoded;
          auto const statistics = dacoexec::test::checked_stats(
            dacoexec::test::read_archive<dacoexec::huffman::decoder>(parallel.bytes_, decoded, {}));
          REQUIRE(statistics.output_bytes_ == input.size());
          REQUIRE(decoded.bytes_ == input);
        }
      }
    }
  }
}

TEST_CASE("Parallel sender owns move-only input and supports single-pass input", "[execution]")
{
  exec::static_thread_pool pool{ 1 };
  vector_sink output;
  auto sender = huffman::encode_parallel_on(
    pool.get_scheduler(), std::ranges::owning_view{ bytes(block_size, std::byte{ 'a' }) }, output);
  auto const completed = stdexec::sync_wait(std::move(sender));
  REQUIRE(completed.has_value());

  std::size_t reads = 0;
  auto source =
    std::views::iota(std::size_t{ 0 }, block_size) | std::views::transform([&reads](std::size_t value) -> std::byte {
      ++reads;
      return static_cast<std::byte>(value);
    });
  vector_sink second;
  auto lazy = huffman::encode_parallel_on(pool.get_scheduler(), source, second);
  REQUIRE(reads == 0);
  auto const second_completed = stdexec::sync_wait(std::move(lazy));
  REQUIRE(second_completed.has_value());
  REQUIRE(reads == block_size);
}

TEST_CASE("Ordered batches bound acquisition and tolerate reversed completion", "[execution]")
{
  exec::static_thread_pool pool{ batch_size };
  std::atomic<std::size_t> acquired{ 0 };
  std::vector<std::size_t> committed;
  std::latch entered(batch_size);
  std::latch release(1);
  std::latch later_finished(batch_size - 1);
  auto process = [&](std::size_t index) -> std::size_t {
    if (index < batch_size) {
      entered.count_down();
      release.wait();
      if (index == 0) {
        later_finished.wait();
      } else {
        later_finished.count_down();
      }
    }
    return index;
  };
  constexpr auto count = (batch_size * 2) + 1;
  auto future = std::async(std::launch::async, [&]() -> void {
    static_cast<void>(stdexec::sync_wait(dacoexec::detail::execution::ordered_parallel_on(pool.get_scheduler(),
      integer_source{ .count_ = count, .committed_ = &committed, .acquired_ = &acquired },
      process,
      batch_size)));
  });
  entered.wait();
  auto const first_batch_reads = acquired.load();
  release.count_down();
  future.get();
  REQUIRE(first_batch_reads == batch_size);
  std::vector<std::size_t> expected(count);
  std::ranges::copy(std::views::iota(std::size_t{ 0 }, count), expected.begin());
  REQUIRE(committed == expected);
}

TEST_CASE("Every ordered batch distributes work across pool workers", "[execution][hardening]")
{
  exec::static_thread_pool pool{ batch_size };
  constexpr std::size_t full_batches = 3;
  constexpr std::size_t count = (full_batches * batch_size) + 1;
  std::array<timed_gate, full_batches> entered{
    timed_gate{ batch_size }, timed_gate{ batch_size }, timed_gate{ batch_size }
  };
  std::atomic<bool> timed_out{ false };
  std::atomic<std::size_t> acquired{ 0 };
  std::vector<std::size_t> committed;
  auto const completed = stdexec::sync_wait(dacoexec::detail::execution::ordered_parallel_on(
    pool.get_scheduler(),
    integer_source{ .count_ = count, .committed_ = &committed, .acquired_ = &acquired },
    [&](std::size_t index) -> std::size_t {
      auto const batch = index / batch_size;
      if (batch < full_batches) {
        // Each full batch must run all four jobs together. In particular,
        // batches launched from a pool worker must not stay on its local queue.
        entered.at(batch).arrive();
        if (!entered.at(batch).wait()) { timed_out.store(true); }
      }
      return index;
    },
    batch_size));
  REQUIRE(completed.has_value());
  REQUIRE_FALSE(timed_out.load());
  REQUIRE(acquired.load() == count);
  std::vector<std::size_t> expected(count);
  std::ranges::copy(std::views::iota(std::size_t{ 0 }, count), expected.begin());
  REQUIRE(committed == expected);
}

TEST_CASE("Worker failures drain the batch and select its lowest failing index", "[execution]")
{
  exec::static_thread_pool pool{ batch_size };
  std::atomic<std::size_t> acquired{ 0 };
  std::atomic<std::size_t> finished{ 0 };
  std::vector<std::size_t> committed;
  std::latch entered(batch_size);
  auto process = [&](std::size_t index) -> std::size_t {
    entered.count_down();
    entered.wait();
    finished.fetch_add(1);
    if (index == 0) { throw std::runtime_error("first block"); }
    throw std::runtime_error("later block");
  };
  REQUIRE_THROWS_WITH(stdexec::sync_wait(dacoexec::detail::execution::ordered_parallel_on(pool.get_scheduler(),
                        integer_source{ .count_ = batch_size + 1, .committed_ = &committed, .acquired_ = &acquired },
                        process,
                        batch_size)),
    "first block");
  REQUIRE(finished.load() == batch_size);
  REQUIRE(acquired.load() == batch_size);
  REQUIRE(committed.empty());
}

TEST_CASE("Cancellation before start has no observable input or output", "[execution]")
{
  exec::static_thread_pool pool{ 1 };
  stdexec::inplace_stop_source stop;
  stop.request_stop();
  vector_sink sink;
  std::size_t reads = 0;
  auto input =
    std::views::iota(std::size_t{ 0 }, block_size) | std::views::transform([&reads](std::size_t value) -> std::byte {
      ++reads;
      return static_cast<std::byte>(value);
    });
  std::promise<int> promise;
  auto future = promise.get_future();
  auto operation = stdexec::connect(huffman::encode_parallel_on(pool.get_scheduler(), input, sink),
    completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
  stdexec::start(operation);
  REQUIRE(future.get() == 1);
  REQUIRE(reads == 0);
  REQUIRE(sink.bytes_.empty());
}

TEST_CASE("Cancellation drains active workers without committing their batch", "[execution]")
{
  exec::static_thread_pool pool{ batch_size };
  stdexec::inplace_stop_source stop;
  std::atomic<std::size_t> acquired{ 0 };
  std::atomic<std::size_t> finished{ 0 };
  std::vector<std::size_t> committed;
  std::latch entered(batch_size);
  std::latch release(1);
  auto process = [&](std::size_t index) -> std::size_t {
    entered.count_down();
    release.wait();
    finished.fetch_add(1);
    return index;
  };
  std::promise<int> promise;
  auto future = promise.get_future();
  auto operation =
    stdexec::connect(dacoexec::detail::execution::ordered_parallel_on(pool.get_scheduler(),
                       integer_source{ .count_ = batch_size + 1, .committed_ = &committed, .acquired_ = &acquired },
                       process,
                       batch_size),
      completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
  stdexec::start(operation);
  entered.wait();
  stop.request_stop();
  release.count_down();
  REQUIRE(future.get() == 1);
  REQUIRE(finished.load() == batch_size);
  REQUIRE(acquired.load() == batch_size);
  REQUIRE(committed.empty());
}

TEST_CASE("Invalid parallel options fail lazily", "[execution]")
{
  exec::static_thread_pool pool{ 1 };
  bytes input(block_size);
  for (auto options : { huffman::parallel_options{ .block_size_ = 0 },
         huffman::parallel_options{ .block_size_ = dacoexec::detail::codec::native_max_frame + 1 },
         huffman::parallel_options{ .max_in_flight_ = 0 } }) {
    vector_sink sink;
    auto sender = huffman::encode_parallel_on(pool.get_scheduler(), input, sink, options);
    REQUIRE(sink.bytes_.empty());
    std::optional<dacoexec::failure> seen;
    auto handle = [&seen](auto const &reason) -> dacoexec::detail::codec::stream_statistics {
      if constexpr (std::is_same_v<std::remove_cvref_t<decltype(reason)>, dacoexec::failure>) {
        seen = reason;
      } else {
        std::rethrow_exception(reason);
      }
      return {};
    };
    auto const done = stdexec::sync_wait(stdexec::upon_error(std::move(sender), handle));
    REQUIRE(done.has_value());
    CHECK(seen == dacoexec::failure{ dacoexec::errc::invalid_argument, dacoexec::field::limits });
    REQUIRE(sink.bytes_.empty());
  }
}

TEST_CASE("Source and sink exceptions end parallel encoding", "[execution]")
{
  exec::static_thread_pool pool{ 1 };
  auto source = std::views::iota(std::size_t{ 0 }, block_size * batch_size)
                | std::views::transform([](std::size_t index) -> std::byte {
                    if (index == block_size) { throw std::runtime_error("source failed"); }
                    return std::byte{ 'a' };
                  });
  vector_sink sink;
  auto sender = huffman::encode_parallel_on(
    pool.get_scheduler(), source, sink, { .block_size_ = block_size, .max_in_flight_ = batch_size });
  REQUIRE_THROWS_WITH(stdexec::sync_wait(std::move(sender)), "source failed");
  REQUIRE(sink.bytes_.size() == dacoexec::detail::codec::native_archive_size);

  struct failing_sink
  {
    std::size_t writes_ = 0;

    auto write([[maybe_unused]] std::span<std::byte const> data) -> void
    {
      ++writes_;
      if (writes_ > 1) { throw std::runtime_error("sink failed"); }
    }
  } failing;

  auto output_failure = huffman::encode_parallel_on(pool.get_scheduler(), bytes(block_size), failing);
  REQUIRE_THROWS_WITH(stdexec::sync_wait(std::move(output_failure)), "sink failed");
  constexpr std::size_t header_and_failed_frame = 2;
  REQUIRE(failing.writes_ == header_and_failed_frame);
}

TEST_CASE("Batch submission failures preserve earlier committed batches", "[execution]")
{
  exec::static_thread_pool pool{ 1 };
  std::size_t submissions = 0;
  constexpr std::size_t failing_submission = 1;
  throwing_scheduler const scheduler{
    .scheduler_ = pool.get_scheduler(), .submissions_ = &submissions, .fail_at_ = failing_submission
  };
  std::atomic<std::size_t> acquired{ 0 };
  std::atomic<std::size_t> finished{ 0 };
  std::vector<std::size_t> committed;
  std::latch entered(1);
  std::latch release(1);
  auto process = [&](std::size_t index) -> std::size_t {
    if (index == 0) { entered.count_down(); }
    release.wait();
    finished.fetch_add(1);
    return index;
  };
  stdexec::inplace_stop_source const stop;
  std::promise<int> promise;
  auto future = promise.get_future();
  auto operation =
    stdexec::connect(dacoexec::detail::execution::ordered_parallel_on(scheduler,
                       integer_source{ .count_ = batch_size * 2, .committed_ = &committed, .acquired_ = &acquired },
                       process,
                       batch_size),
      completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
  stdexec::start(operation);
  entered.wait();
  auto const before_release = future.wait_for(std::chrono::seconds::zero());
  release.count_down();
  REQUIRE_THROWS_WITH(future.get(), "submission failed");
  REQUIRE(before_release == std::future_status::timeout);
  REQUIRE(finished.load() == batch_size);
  REQUIRE(acquired.load() == batch_size * 2);
  REQUIRE(submissions == failing_submission + 1);
  std::vector<std::size_t> expected(batch_size);
  std::ranges::copy(std::views::iota(std::size_t{ 0 }, batch_size), expected.begin());
  REQUIRE(committed == expected);
}

TEST_CASE("Huffman block staging does not read into an active batch's successor", "[execution]")
{
  exec::static_thread_pool pool{ batch_size };
  std::atomic<std::size_t> reads{ 0 };
  constexpr auto input_size = block_size * (batch_size + 1);
  auto input =
    std::views::iota(std::size_t{ 0 }, input_size) | std::views::transform([&reads](std::size_t index) -> std::byte {
      reads.fetch_add(1);
      return static_cast<std::byte>(index);
    });
  vector_sink output;
  std::latch entered(batch_size);
  std::latch release(1);
  auto process = [&](dacoexec::detail::byte_block block) -> auto {
    if (block.sequence_ < batch_size) {
      entered.count_down();
      release.wait();
    }
    return huffman::prepare_worker{}(std::move(block));
  };
  using source_type = huffman::parallel_source<decltype(input), vector_sink>;
  auto sender = dacoexec::detail::execution::ordered_parallel_on(pool.get_scheduler(),
    source_type{ std::move(input), &output, { .block_size_ = block_size, .max_in_flight_ = batch_size } },
    process,
    batch_size);
  auto future = std::async(std::launch::async,
    [sender = std::move(sender)]() mutable -> void { static_cast<void>(stdexec::sync_wait(std::move(sender))); });
  entered.wait();
  auto const active_batch_reads = reads.load();
  release.count_down();
  future.get();
  REQUIRE(active_batch_reads == block_size * batch_size);
  REQUIRE(reads.load() == input_size);
}

TEST_CASE("Synchronous scheduling advances batches without recursive stack growth", "[execution]")
{
  constexpr std::size_t many_batches = 10000;
  std::atomic<std::size_t> acquired{ 0 };
  std::vector<std::size_t> committed;
  auto const completed = stdexec::sync_wait(dacoexec::detail::execution::ordered_parallel_on(
    stdexec::inline_scheduler{},
    integer_source{ .count_ = many_batches, .committed_ = &committed, .acquired_ = &acquired },
    [](std::size_t value) -> std::size_t { return value; },
    1));
  REQUIRE(completed.has_value());
  REQUIRE(committed.size() == many_batches);
}

TEST_CASE("Parallel compression consumes an actual single-pass stream range", "[execution]")
{
  std::string const text(block_size * (batch_size + 1), 'z');
  std::istringstream stream(text);
  stream >> std::noskipws;
  exec::static_thread_pool pool{ 1 };
  vector_sink output;
  auto sender = huffman::encode_parallel_on(pool.get_scheduler(),
    std::ranges::istream_view<char>(stream),
    output,
    { .block_size_ = block_size, .max_in_flight_ = batch_size });
  auto const completed = stdexec::sync_wait(std::move(sender));
  REQUIRE(completed.has_value());
  vector_sink decoded;
  auto const statistics =
    dacoexec::test::checked_stats(dacoexec::test::read_archive<dacoexec::huffman::decoder>(output.bytes_, decoded, {}));
  REQUIRE(statistics.output_bytes_ == text.size());
  REQUIRE(std::ranges::all_of(decoded.bytes_, [](std::byte byte) -> bool { return byte == std::byte{ 'z' }; }));
}

TEST_CASE("Cancellation between batches prevents further acquisition", "[execution]")
{
  stdexec::inplace_stop_source stop;

  struct stopping_source
  {
    using input_type = integer_source::input_type;
    using result_type = integer_source::result_type;
    integer_source source_;
    std::optional<dacoexec::failure> diagnostic_{};
    stdexec::inplace_stop_source *stop_;

    auto initialize() -> void { source_.initialize(); }

    [[nodiscard]] auto next() -> std::optional<input_type> { return source_.next(); }

    auto commit(result_type const &value) const -> void
    {
      source_.commit(value);
      if (source_.committed_->size() == batch_size) { stop_->request_stop(); }
    }

    [[nodiscard]] auto finish() const -> std::size_t { return source_.finish(); }
  };

  std::atomic<std::size_t> acquired{ 0 };
  std::vector<std::size_t> committed;
  std::promise<int> promise;
  auto future = promise.get_future();
  auto operation = stdexec::connect(
    dacoexec::detail::execution::ordered_parallel_on(
      stdexec::inline_scheduler{},
      stopping_source{
        .source_ = integer_source{ .count_ = batch_size + 1, .committed_ = &committed, .acquired_ = &acquired },
        .stop_ = &stop },
      [](std::size_t value) -> std::size_t { return value; },
      batch_size),
    completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
  stdexec::start(operation);
  REQUIRE(future.get() == 1);
  REQUIRE(acquired.load() == batch_size);
  REQUIRE(committed.size() == batch_size);
}

TEST_CASE("Failed batches leave only previously committed batches", "[execution]")
{
  constexpr std::array failing_indices{ std::size_t{ 0 }, batch_size - 1, batch_size + 1 };
  for (auto const failing_index : failing_indices) {
    std::atomic<std::size_t> acquired{ 0 };
    std::vector<std::size_t> committed;
    REQUIRE_THROWS_WITH(stdexec::sync_wait(dacoexec::detail::execution::ordered_parallel_on(
                          stdexec::inline_scheduler{},
                          integer_source{ .count_ = batch_size * 3, .committed_ = &committed, .acquired_ = &acquired },
                          [failing_index](std::size_t index) -> std::size_t {
                            if (index == failing_index) { throw std::runtime_error("encoding failed"); }
                            return index;
                          },
                          batch_size)),
      "encoding failed");
    auto const successful_batches = failing_index / batch_size;
    REQUIRE(committed.size() == successful_batches * batch_size);
    REQUIRE(acquired.load() == (successful_batches + 1) * batch_size);
  }
}

TEST_CASE("Encoded results are released before acquiring the next batch", "[execution]")
{
  using result = std::shared_ptr<std::size_t>;
  std::vector<std::weak_ptr<std::size_t>> previous_results;
  bool released_before_next_batch = true;

  struct source
  {
    using input_type = std::size_t;

    struct result_type
    {
      result value_;
      std::optional<dacoexec::failure> diagnostic_{};
    };

    std::optional<dacoexec::failure> diagnostic_{};
    std::vector<std::weak_ptr<std::size_t>> *previous_;
    bool *released_;
    std::size_t cursor_ = 0;

    auto initialize() -> void {}

    auto next() -> std::optional<std::size_t>
    {
      if (cursor_ == batch_size) {
        *released_ = std::ranges::all_of(*previous_, [](auto const &weak) -> bool { return weak.expired(); });
      }
      if (cursor_ == batch_size + 1) { return std::nullopt; }
      return cursor_++;
    }

    auto commit([[maybe_unused]] result_type const &value) const -> void {}

    [[nodiscard]] auto finish() const -> bool { return *released_; }
  };

  auto completed = stdexec::sync_wait(dacoexec::detail::execution::ordered_parallel_on(
    stdexec::inline_scheduler{},
    source{ .previous_ = &previous_results, .released_ = &released_before_next_batch },
    [&previous_results](std::size_t value) -> result {
      auto encoded = std::make_shared<std::size_t>(value);
      if (value < batch_size) { previous_results.push_back(encoded); }
      return encoded;
    },
    batch_size));
  REQUIRE(completed.has_value());
  if (!completed) {
    FAIL("Result lifetime test completed stopped");
    return;
  }
  auto const &[released] = *completed;
  REQUIRE(released);
}

TEST_CASE("Scheduler error completions are recorded before joining the batch", "[execution]")
{
  exec::static_thread_pool pool{ 1 };
  std::atomic<std::size_t> acquired{ 0 };
  std::atomic<std::size_t> processed{ 0 };
  std::vector<std::size_t> committed;
  REQUIRE_THROWS_WITH(stdexec::sync_wait(dacoexec::detail::execution::ordered_parallel_on(
                        error_scheduler{ pool.get_scheduler() },
                        integer_source{ .count_ = batch_size + 1, .committed_ = &committed, .acquired_ = &acquired },
                        [&processed](std::size_t value) -> std::size_t {
                          processed.fetch_add(1);
                          return value;
                        },
                        batch_size)),
    "scheduler failed");
  REQUIRE(acquired.load() == batch_size);
  REQUIRE(processed.load() == 0);
  REQUIRE(committed.empty());
}

TEST_CASE("Concurrent short completions survive destructive terminal receivers", "[execution]")
{
  for (auto const workers : worker_counts) {
    exec::static_thread_pool pool{ workers };
    for (std::size_t iteration = 0; iteration < completion_stress_iterations; ++iteration) {
      std::atomic<std::size_t> acquired{ 0 };
      std::atomic<std::size_t> completions{ 0 };
      std::vector<std::size_t> committed;
      stdexec::inplace_stop_source const stop;
      auto promise = std::make_shared<std::promise<int>>();
      auto future = promise->get_future();
      erased_operation storage(nullptr, []([[maybe_unused]] void *pointer) -> void {});
      start_destructive(
        dacoexec::detail::execution::ordered_parallel_on(
          pool.get_scheduler(),
          integer_source{ .count_ = completion_stress_items, .committed_ = &committed, .acquired_ = &acquired },
          [](std::size_t value) -> std::size_t { return value; },
          batch_size),
        { .operation_ = &storage, .promise_ = promise, .completions_ = &completions, .token_ = stop.get_token() },
        storage);
      REQUIRE(future.get() == value_completion);
      REQUIRE(completions.load() == 1);
      REQUIRE(storage == nullptr);
      REQUIRE(committed.size() == completion_stress_items);
    }
  }
}

TEST_CASE("Inline terminal completions can destroy their owning operation", "[execution]")
{
  for (auto const outcome : { value_completion, stopped_completion, error_completion }) {
    std::atomic<std::size_t> acquired{ 0 };
    std::atomic<std::size_t> completions{ 0 };
    std::vector<std::size_t> committed;
    stdexec::inplace_stop_source stop;
    auto promise = std::make_shared<std::promise<int>>();
    auto future = promise->get_future();
    erased_operation storage(nullptr, []([[maybe_unused]] void *pointer) -> void {});
    if (outcome == stopped_completion) { stop.request_stop(); }
    start_destructive(dacoexec::detail::execution::ordered_parallel_on(
                        stdexec::inline_scheduler{},
                        integer_source{ .count_ = batch_size, .committed_ = &committed, .acquired_ = &acquired },
                        [outcome](std::size_t value) -> std::size_t {
                          if (outcome == error_completion) { throw std::runtime_error("destructive error"); }
                          return value;
                        },
                        batch_size),
      { .operation_ = &storage, .promise_ = promise, .completions_ = &completions, .token_ = stop.get_token() },
      storage);
    REQUIRE(future.get() == outcome);
    REQUIRE(completions.load() == 1);
    REQUIRE(storage == nullptr);
  }
}

TEST_CASE("Recorded failures win when external cancellation races active workers", "[execution]")
{
  exec::static_thread_pool pool{ batch_size };
  for (std::size_t iteration = 0; iteration < destructive_iterations; ++iteration) {
    std::atomic<std::size_t> acquired{ 0 };
    std::atomic<std::size_t> completions{ 0 };
    std::atomic<bool> timed_out{ false };
    std::vector<std::size_t> committed;
    stdexec::inplace_stop_source stop;
    timed_gate entered(batch_size);
    timed_gate release(1);
    auto process = [&](std::size_t value) -> std::size_t {
      entered.arrive();
      if (!release.wait()) { timed_out.store(true); }
      if (value == 0) { throw std::runtime_error("mixed failure"); }
      return value;
    };
    auto promise = std::make_shared<std::promise<int>>();
    auto future = promise->get_future();
    erased_operation storage(nullptr, []([[maybe_unused]] void *pointer) -> void {});
    start_destructive(dacoexec::detail::execution::ordered_parallel_on(pool.get_scheduler(),
                        integer_source{ .count_ = batch_size + 1, .committed_ = &committed, .acquired_ = &acquired },
                        process,
                        batch_size),
      { .operation_ = &storage, .promise_ = promise, .completions_ = &completions, .token_ = stop.get_token() },
      storage);
    bool const all_started = entered.wait();
    // Release and request stop concurrently to exercise both arrival orders.
    auto cancellation = std::async(std::launch::async, [&stop]() -> void { stop.request_stop(); });
    release.arrive();
    cancellation.get();
    REQUIRE(future.get() == error_completion);
    REQUIRE(all_started);
    REQUIRE_FALSE(timed_out.load());
    REQUIRE(completions.load() == 1);
    REQUIRE(storage == nullptr);
    REQUIRE(committed.empty());
  }
}

TEST_CASE("Queued stopped children can destroy their owning operation", "[execution]")
{
  exec::static_thread_pool pool{ 1 };
  timed_gate entered(1);
  timed_gate release(1);
  std::atomic<bool> timed_out{ false };
  auto blocker = std::async(std::launch::async, [&]() -> void {
    static_cast<void>(stdexec::sync_wait(stdexec::schedule(pool.get_scheduler()) | stdexec::then([&]() -> void {
      entered.arrive();
      if (!release.wait()) { timed_out.store(true); }
    })));
  });
  bool const blocked = entered.wait();
  std::atomic<std::size_t> acquired{ 0 };
  std::atomic<std::size_t> completions{ 0 };
  std::vector<std::size_t> committed;
  stdexec::inplace_stop_source stop;
  auto promise = std::make_shared<std::promise<int>>();
  auto future = promise->get_future();
  erased_operation storage(nullptr, []([[maybe_unused]] void *pointer) -> void {});
  start_destructive(dacoexec::detail::execution::ordered_parallel_on(
                      pool.get_scheduler(),
                      integer_source{ .count_ = batch_size, .committed_ = &committed, .acquired_ = &acquired },
                      [](std::size_t value) -> std::size_t { return value; },
                      batch_size),
    { .operation_ = &storage, .promise_ = promise, .completions_ = &completions, .token_ = stop.get_token() },
    storage);
  stop.request_stop();
  release.arrive();
  blocker.get();
  REQUIRE(future.get() == stopped_completion);
  REQUIRE(blocked);
  REQUIRE_FALSE(timed_out.load());
  REQUIRE(completions.load() == 1);
  REQUIRE(storage == nullptr);
  REQUIRE(committed.empty());
}

TEST_CASE("Child operations preserve forwarding receiver environment queries", "[execution]")
{
  std::atomic<std::size_t> acquired{ 0 };
  std::atomic<std::size_t> observed{ 0 };
  std::vector<std::size_t> committed;
  stdexec::inplace_stop_source const stop;
  std::promise<int> promise;
  auto future = promise.get_future();
  auto operation =
    stdexec::connect(dacoexec::detail::execution::ordered_parallel_on(
                       environment_scheduler{ &observed },
                       integer_source{ .count_ = batch_size, .committed_ = &committed, .acquired_ = &acquired },
                       [](std::size_t value) -> std::size_t { return value; },
                       batch_size),
      marker_receiver{ .completion_ = completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() } });
  stdexec::start(operation);
  REQUIRE(future.get() == 0);
  REQUIRE(observed.load() == environment_marker);
}

TEST_CASE("Independent pipelines share a scheduler without shared codec state", "[execution][hardening]")
{
  constexpr std::size_t pipeline_count = 4;
  constexpr std::size_t source_blocks = 257;
  exec::static_thread_pool pool{ worker_counts.back() };
  std::array<std::future<bytes>, pipeline_count> results;
  for (std::size_t index = 0; index < pipeline_count; ++index) {
    results.at(index) = std::async(std::launch::async, [&, index]() -> bytes {
      bytes input((block_size * source_blocks) + index, static_cast<std::byte>(index));
      bytes reference;
      dacoexec::detail::io::iterator_sink sequential{ std::back_inserter(reference) };
      static_cast<void>(dacoexec::test::encode_checked(
        input, sequential, dacoexec::huffman::encode_options{ .block_size_ = block_size }));
      bytes output;
      dacoexec::detail::io::iterator_sink sink{ std::back_inserter(output) };
      auto const result = stdexec::sync_wait(huffman::encode_parallel_on(
        pool.get_scheduler(), input, sink, { .block_size_ = block_size, .max_in_flight_ = batch_size }));
      if (!result || output != reference) { throw std::runtime_error("Concurrent pipeline differs"); }
      return output;
    });
  }
  for (auto &result : results) {
    REQUIRE(result.wait_for(synchronization_timeout) == std::future_status::ready);
    REQUIRE_FALSE(result.get().empty());
  }
}

TEST_CASE("Finish failure delivers one error to a destructive receiver", "[execution][hardening]")
{
  struct failing_finish_source
  {
    using input_type = integer_source::input_type;
    using result_type = integer_source::result_type;
    integer_source source_;
    std::optional<dacoexec::failure> diagnostic_{};

    auto initialize() -> void { source_.initialize(); }

    [[nodiscard]] auto next() -> std::optional<input_type> { return source_.next(); }

    auto commit(result_type const &value) const -> void { source_.commit(value); }

    [[nodiscard]] static auto finish() -> std::size_t { throw std::runtime_error("finish failed"); }
  };

  std::atomic<std::size_t> acquired{ 0 };
  std::atomic<std::size_t> completions{ 0 };
  std::vector<std::size_t> committed;
  stdexec::inplace_stop_source const stop;
  auto promise = std::make_shared<std::promise<int>>();
  auto future = promise->get_future();
  erased_operation storage(nullptr, []([[maybe_unused]] void *pointer) -> void {});
  start_destructive(
    dacoexec::detail::execution::ordered_parallel_on(
      stdexec::inline_scheduler{},
      failing_finish_source{
        .source_ = integer_source{ .count_ = batch_size, .committed_ = &committed, .acquired_ = &acquired } },
      [](std::size_t value) -> std::size_t { return value; },
      batch_size),
    { .operation_ = &storage, .promise_ = promise, .completions_ = &completions, .token_ = stop.get_token() },
    storage);
  REQUIRE(future.wait_for(synchronization_timeout) == std::future_status::ready);
  REQUIRE(future.get() == error_completion);
  REQUIRE(completions.load() == 1);
  REQUIRE(storage == nullptr);
  REQUIRE(committed.size() == batch_size);
}

TEST_CASE("Parallel ANS archives match sequential encoding", "[ans][execution]")
{
  namespace ans = dacoexec::detail::ans;
  constexpr std::size_t ans_block_size = 4096;
  constexpr std::size_t ans_capacity = 2;
  bytes input((ans_block_size * ans_capacity) + 1, std::byte{ 'A' });
  bytes sequential;
  dacoexec::detail::io::iterator_sink sequential_sink{ std::back_inserter(sequential) };
  static_cast<void>(
    dacoexec::test::encode_checked(input, sequential_sink, dacoexec::ans::encode_options{ ans_block_size }));
  exec::static_thread_pool pool{ ans_capacity };
  bytes parallel;
  dacoexec::detail::io::iterator_sink parallel_sink{ std::back_inserter(parallel) };
  auto result = stdexec::sync_wait(ans::encode_parallel_on(
    pool.get_scheduler(), input, parallel_sink, { .block_size_ = ans_block_size, .max_in_flight_ = ans_capacity }));
  REQUIRE(result.has_value());
  REQUIRE(parallel == sequential);
  bytes decoded;
  dacoexec::detail::io::iterator_sink decoded_sink{ std::back_inserter(decoded) };
  REQUIRE(dacoexec::test::read_archive<dacoexec::ans::decoder>(parallel, decoded_sink, {}).has_value());
  REQUIRE(decoded == input);
}

TEST_CASE("Parallel ANS preserves mixed frame kinds and short final blocks", "[ans][execution]")
{
  namespace ans = dacoexec::detail::ans;
  constexpr std::size_t ans_block_size = 4096;
  constexpr std::size_t final_size = 7;
  constexpr std::array capacities{ std::size_t{ 1 }, std::size_t{ 2 }, std::size_t{ 4 } };
  constexpr std::array workers{ 1U, 2U, 4U };
  bytes input(ans_block_size, std::byte{ 'A' });
  for (std::size_t index = 0; index < ans_block_size; ++index) {
    input.push_back(static_cast<std::byte>(index % dacoexec::detail::model::alphabet_size));
  }
  input.insert(input.end(), final_size, std::byte{ 'Z' });
  vector_sink sequential;
  static_cast<void>(dacoexec::test::encode_checked(input, sequential, dacoexec::ans::encode_options{ ans_block_size }));
  std::vector<dacoexec::detail::codec::native_kind> kinds;
  for (auto const &frame : dacoexec::test::dan_headers(sequential.bytes_)) { kinds.push_back(frame.kind_); }
  REQUIRE(kinds
          == std::vector<dacoexec::detail::codec::native_kind>{ dacoexec::detail::codec::native_kind::compressed,
            dacoexec::detail::codec::native_kind::raw,
            dacoexec::detail::codec::native_kind::raw });
  for (auto count : workers) {
    exec::static_thread_pool pool{ count };
    for (auto capacity : capacities) {
      vector_sink parallel;
      auto result = stdexec::sync_wait(ans::encode_parallel_on(
        pool.get_scheduler(), input, parallel, { .block_size_ = ans_block_size, .max_in_flight_ = capacity }));
      REQUIRE(result.has_value());
      REQUIRE(parallel.bytes_ == sequential.bytes_);
      vector_sink decoded;
      REQUIRE(dacoexec::test::read_archive<dacoexec::ans::decoder>(parallel.bytes_, decoded, {}).has_value());
      REQUIRE(decoded.bytes_ == input);
    }
  }
}

TEST_CASE("ANS parallel frame writes propagate sink failures", "[ans][execution]")
{
  namespace ans = dacoexec::detail::ans;
  constexpr std::size_t ans_block_size = 4096;
  constexpr std::size_t archive_and_frame_headers = 2;

  struct failing_sink
  {
    std::size_t writes_ = 0;

    auto write([[maybe_unused]] std::span<std::byte const> data) -> void
    {
      if (++writes_ > archive_and_frame_headers) { throw std::runtime_error("ANS sink failed"); }
    }
  } sink;

  exec::static_thread_pool pool{ 1 };
  bytes input(ans_block_size, std::byte{ 'A' });
  auto sender = ans::encode_parallel_on(pool.get_scheduler(), input, sink);
  REQUIRE_THROWS_WITH(stdexec::sync_wait(std::move(sender)), "ANS sink failed");
  REQUIRE(sink.writes_ == archive_and_frame_headers + 1);
}

TEST_CASE("ANS cancellation drains in-flight frames without committing", "[ans][execution]")
{
  namespace ans = dacoexec::detail::ans;
  constexpr std::size_t ans_block_size = 4096;
  constexpr std::size_t capacity = 2;
  exec::static_thread_pool pool{ capacity };
  stdexec::inplace_stop_source stop;
  bytes input(ans_block_size * (capacity + 1), std::byte{ 'A' });
  auto source = std::views::all(input);
  vector_sink sink;
  using source_type = ans::parallel_source<decltype(source), vector_sink>;
  std::latch entered(capacity);
  std::latch release(1);
  std::atomic<std::size_t> finished{ 0 };
  auto encode = [&](dacoexec::detail::byte_block block) -> source_type::result_type {
    entered.count_down();
    release.wait();
    auto frame = ans::prepare_worker{}(std::move(block));
    finished.fetch_add(1);
    return frame;
  };
  std::promise<int> promise;
  auto future = promise.get_future();
  auto operation =
    stdexec::connect(dacoexec::detail::execution::ordered_parallel_on(pool.get_scheduler(),
                       source_type{ source, &sink, { .block_size_ = ans_block_size, .max_in_flight_ = capacity } },
                       encode,
                       capacity),
      completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
  stdexec::start(operation);
  entered.wait();
  stop.request_stop();
  release.count_down();
  REQUIRE(future.get() == stopped_completion);
  REQUIRE(finished.load() == capacity);
  REQUIRE(sink.bytes_.size() == dacoexec::detail::codec::native_archive_size);
}

TEST_CASE("ANS cancellation before start leaves source and sink untouched", "[ans][execution]")
{
  exec::static_thread_pool pool{ 1 };
  stdexec::inplace_stop_source stop;
  stop.request_stop();
  vector_sink sink;
  std::size_t reads = 0;
  auto input =
    std::views::iota(std::size_t{ 0 }, block_size) | std::views::transform([&reads](std::size_t value) -> std::byte {
      ++reads;
      return static_cast<std::byte>(value);
    });
  std::promise<int> promise;
  auto future = promise.get_future();
  auto operation = stdexec::connect(dacoexec::detail::ans::encode_parallel_on(pool.get_scheduler(), input, sink),
    completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
  stdexec::start(operation);
  REQUIRE(future.get() == stopped_completion);
  REQUIRE(reads == 0);
  REQUIRE(sink.bytes_.empty());
}

namespace {
template<bool use_ans, class Scheduler, class R, class Destination>
auto public_parallel(Scheduler scheduler, R &&source, Destination &&destination)
{
  if constexpr (use_ans) {
    return dacoexec::ans::compress_parallel_on(std::move(scheduler),
      std::forward<R>(source),
      std::forward<Destination>(destination),
      { .block_size_ = block_size, .max_in_flight_ = batch_size });
  } else {
    return dacoexec::huffman::compress_parallel_on(std::move(scheduler),
      std::forward<R>(source),
      std::forward<Destination>(destination),
      { .block_size_ = block_size, .max_in_flight_ = batch_size });
  }
}

template<class R>
concept public_huffman_parallel_range = requires(R &&source, bytes &output) {
  dacoexec::huffman::compress_parallel_on(
    stdexec::inline_scheduler{}, std::forward<R>(source), std::back_inserter(output));
};
template<class R>
concept public_ans_parallel_range = requires(R &&source, bytes &output) {
  dacoexec::ans::compress_parallel_on(stdexec::inline_scheduler{}, std::forward<R>(source), std::back_inserter(output));
};
static_assert(public_huffman_parallel_range<std::vector<char> &>);
static_assert(public_ans_parallel_range<std::ranges::owning_view<bytes>>);
static_assert(!public_huffman_parallel_range<std::vector<int> &>);
static_assert(!public_ans_parallel_range<std::vector<int> &>);
static_assert(!public_huffman_parallel_range<std::vector<bool> &>);
static_assert(!public_ans_parallel_range<std::vector<bool> &>);

struct observed_sink
{
  bytes bytes_;
  std::size_t writes_ = 0;

  auto write(std::span<std::byte const> data) -> void
  {
    ++writes_;
    bytes_.insert(bytes_.end(), data.begin(), data.end());
  }
};

struct tracked_output
{
  using difference_type = std::ptrdiff_t;
  using iterator_category = std::output_iterator_tag;
  bytes *output_;
  std::shared_ptr<int> lifetime_;
  std::size_t fail_after_ = std::numeric_limits<std::size_t>::max();

  auto operator*() -> tracked_output & { return *this; }

  auto operator++() -> tracked_output & { return *this; }

  auto operator++(int) -> tracked_output { return *this; }

  auto operator=(std::byte value) -> tracked_output &
  {
    if (!lifetime_) { throw std::logic_error("Output adapter lost its lifetime"); }
    if (output_->size() == fail_after_) { throw std::runtime_error("public output failed"); }
    output_->push_back(value);
    return *this;
  }
};

static_assert(std::output_iterator<tracked_output, std::byte>);

template<bool use_ans> auto check_public_owned_lifetimes() -> void
{
  exec::static_thread_pool pool{ 1 };
  timed_gate entered(1);
  timed_gate release(1);
  auto blocker = std::async(std::launch::async, [&]() -> void {
    static_cast<void>(stdexec::sync_wait(stdexec::schedule(pool.get_scheduler()) | stdexec::then([&]() -> void {
      entered.arrive();
      if (!release.wait()) { throw std::runtime_error("Lifetime gate timed out"); }
    })));
  });
  bool const blocked = entered.wait();
  bytes output;
  bytes const input((block_size * batch_size) + 1, std::byte{ 'a' });
  std::weak_ptr<int> lifetime;
  {
    auto owner = std::make_shared<int>(0);
    lifetime = owner;
    auto sender = public_parallel<use_ans>(pool.get_scheduler(),
      std::ranges::owning_view{ bytes(input) },
      tracked_output{ .output_ = &output, .lifetime_ = std::move(owner) });
    stdexec::inplace_stop_source const stop;
    std::promise<int> promise;
    auto future = promise.get_future();
    auto operation =
      stdexec::connect(std::move(sender), completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
    stdexec::start(operation);
    bool const retained = !lifetime.expired();
    release.arrive();
    blocker.get();
    REQUIRE(future.get() == value_completion);
    REQUIRE(blocked);
    REQUIRE(retained);
    if constexpr (use_ans) {
      REQUIRE(
        output == dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(input, { .block_size_ = block_size }));
    } else {
      REQUIRE(output
              == dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(input, { .block_size_ = block_size }));
    }
  }
  REQUIRE(lifetime.expired());
}

template<bool use_ans> auto check_public_cancellation() -> void
{
  exec::static_thread_pool pool{ 1 };
  stdexec::inplace_stop_source stop;
  stop.request_stop();
  std::size_t reads = 0;
  auto source =
    std::views::iota(std::size_t{ 0 }, block_size) | std::views::transform([&](std::size_t value) -> std::byte {
      ++reads;
      return static_cast<std::byte>(value);
    });
  auto run_stopped = [&](auto &&destination) -> void {
    std::promise<int> promise;
    auto future = promise.get_future();
    auto operation = stdexec::connect(
      public_parallel<use_ans>(pool.get_scheduler(), source, std::forward<decltype(destination)>(destination)),
      completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
    stdexec::start(operation);
    REQUIRE(future.get() == stopped_completion);
  };
  bytes output;
  run_stopped(std::back_inserter(output));
  std::ostringstream stream;
  run_stopped(stream);
  REQUIRE(reads == 0);
  REQUIRE(output.empty());
  REQUIRE(stream.str().empty());

  stdexec::inplace_stop_source active_stop;
  timed_gate entered(1);
  timed_gate release(1);
  auto blocker = std::async(std::launch::async, [&]() -> void {
    static_cast<void>(stdexec::sync_wait(stdexec::schedule(pool.get_scheduler()) | stdexec::then([&]() -> void {
      entered.arrive();
      if (!release.wait()) { throw std::runtime_error("Cancellation gate timed out"); }
    })));
  });
  bool const blocked = entered.wait();
  observed_sink sink;
  std::promise<int> promise;
  auto future = promise.get_future();
  auto operation =
    stdexec::connect(public_parallel<use_ans>(pool.get_scheduler(), bytes(block_size * batch_size), sink),
      completion_receiver{ .promise_ = &promise, .token_ = active_stop.get_token() });
  stdexec::start(operation);
  active_stop.request_stop();
  release.arrive();
  blocker.get();
  REQUIRE(future.get() == stopped_completion);
  REQUIRE(blocked);
  REQUIRE(sink.writes_ == 1);// Only the archive header; no queued batch was committed.
}

template<bool use_ans> auto check_public_failures() -> void
{
  exec::static_thread_pool pool{ 2 };
  observed_sink scheduler_sink;
  REQUIRE_THROWS_WITH(stdexec::sync_wait(public_parallel<use_ans>(
                        error_scheduler{ pool.get_scheduler() }, bytes(block_size * batch_size), scheduler_sink)),
    "scheduler failed");
  REQUIRE(scheduler_sink.writes_ == 1);

  observed_sink submission_sink;
  std::size_t submissions = 0;
  throwing_scheduler const scheduler{ .scheduler_ = pool.get_scheduler(), .submissions_ = &submissions, .fail_at_ = 0 };
  REQUIRE_THROWS_WITH(
    stdexec::sync_wait(public_parallel<use_ans>(scheduler, bytes(block_size * batch_size), submission_sink)),
    "submission failed");
  REQUIRE(submission_sink.writes_ == 1);// A failed batch submission cannot commit any frame.

  bytes output;
  auto owner = std::make_shared<int>(0);
  auto sender = public_parallel<use_ans>(pool.get_scheduler(),
    bytes(block_size * batch_size),
    tracked_output{ .output_ = &output, .lifetime_ = owner, .fail_after_ = scheduler_sink.bytes_.size() });
  REQUIRE_THROWS_WITH(stdexec::sync_wait(std::move(sender)), "public output failed");
  REQUIRE(output == scheduler_sink.bytes_);// No retry or subsequent frame output.

  auto check_stream_failure = [&pool](std::ostream &stream) -> void {
    auto broken = public_parallel<use_ans>(pool.get_scheduler(), bytes(block_size), stream);
    std::optional<dacoexec::failure> seen;
    auto handle = [&seen](auto const &reason)
      -> std::conditional_t<use_ans, dacoexec::ans::stream_statistics, dacoexec::huffman::stream_statistics> {
      if constexpr (std::is_same_v<std::remove_cvref_t<decltype(reason)>, dacoexec::failure>) {
        seen = reason;
      } else {
        std::rethrow_exception(reason);
      }
      return {};
    };
    auto const completion = stdexec::sync_wait(stdexec::upon_error(std::move(broken), handle));
    REQUIRE(completion.has_value());
    CHECK(seen == dacoexec::failure{ dacoexec::errc::io_error, dacoexec::field::output });
  };
  std::ostream broken_stream(nullptr);
  check_stream_failure(broken_stream);
  std::ostringstream at_eof;
  at_eof.setstate(std::ios::eofbit);
  check_stream_failure(at_eof);
  CHECK(at_eof.str().empty());
}
}// namespace

TEST_CASE("Public parallel facades own move-only sources and asynchronous output adapters", "[execution][facade]")
{
  check_public_owned_lifetimes<false>();
  check_public_owned_lifetimes<true>();
}

TEST_CASE("Public parallel facades preserve cancellation through destination adapters", "[execution][facade]")
{
  check_public_cancellation<false>();
  check_public_cancellation<true>();
}

TEST_CASE("Public parallel facades propagate scheduler and output errors without batch commits", "[execution][facade]")
{
  check_public_failures<false>();
  check_public_failures<true>();
}

TEST_CASE("Parallel tANS and rANS4 match sequential archives", "[ans][tans][rans4][execution]")
{
  namespace ans = dacoexec::detail::ans;
  constexpr std::size_t input_size = 16384;
  constexpr std::size_t ans_block_size = 4096;
  bytes input(input_size, std::byte{ 'A' });
  for (auto coder : { ans::entropy_coder::tans, ans::entropy_coder::rans4 }) {
    vector_sink sequential;
    auto const stats = dacoexec::test::encode_checked(
      input, sequential, dacoexec::ans::encode_options{ .block_size_ = ans_block_size, .coder_ = coder });
    exec::static_thread_pool pool{ 2 };
    vector_sink parallel;
    auto result = stdexec::sync_wait(ans::encode_parallel_on(
      pool.get_scheduler(), input, parallel, { .block_size_ = ans_block_size, .max_in_flight_ = 2, .coder_ = coder }));
    if (result) {
      auto const &parallel_stats = std::get<0>(*result);
      CHECK(parallel_stats.input_bytes_ == stats.input_bytes_);
      CHECK(parallel_stats.output_bytes_ == stats.output_bytes_);
      CHECK(parallel_stats.frames_ == stats.frames_);
      REQUIRE(parallel.bytes_ == sequential.bytes_);
    } else {
      FAIL("Parallel ANS stopped before writing the archive");
    }
  }
}

TEST_CASE("Parallel ANS rejects unknown coders before writing", "[ans][tans][execution]")
{
  bytes input;
  bytes output;
  auto reject = [&](dacoexec::ans::parallel_options options, dacoexec::errc expected) {
    auto sender =
      dacoexec::ans::compress_parallel_on(stdexec::inline_scheduler{}, input, std::back_inserter(output), options);
    std::optional<dacoexec::failure> seen;
    auto handle = [&seen](auto const &reason) -> dacoexec::ans::stream_statistics {
      if constexpr (std::is_same_v<std::remove_cvref_t<decltype(reason)>, dacoexec::failure>) {
        seen = reason;
      } else {
        std::rethrow_exception(reason);
      }
      return {};
    };
    REQUIRE(stdexec::sync_wait(stdexec::upon_error(std::move(sender), handle)).has_value());
    REQUIRE(seen);
    CHECK(seen->code_ == expected);
    CHECK(output.empty());
  };
  using coder = dacoexec::ans::entropy_coder;
  reject({ .coder_ = static_cast<coder>(255) }, dacoexec::errc::unsupported_coder);
  reject({ .coder_ = coder::tans, .table_log_ = 7 }, dacoexec::errc::invalid_argument);
  reject({ .max_in_flight_ = 0 }, dacoexec::errc::invalid_argument);
  reject({ .block_size_ = 0 }, dacoexec::errc::invalid_argument);
}

TEST_CASE("Structured worker errors keep their field and position on the typed channel", "[execution][error]")
{
  exec::static_thread_pool pool{ batch_size };
  std::vector<std::size_t> committed;
  constexpr dacoexec::failure expected{ dacoexec::errc::invalid_payload, dacoexec::field::body, 168 };
  auto process = [expected](std::size_t) -> integer_source::result_type { return { .diagnostic_ = expected }; };
  std::atomic<std::size_t> acquired{ 0 };
  auto sender = dacoexec::detail::execution::ordered_parallel_on(pool.get_scheduler(),
    integer_source{ .count_ = 1, .committed_ = &committed, .acquired_ = &acquired },
    process,
    batch_size);
  std::optional<dacoexec::failure> seen;
  auto handle = [&seen](auto const &reason) -> std::size_t {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(reason)>, dacoexec::failure>) {
      seen = reason;
    } else {
      std::rethrow_exception(reason);
    }
    return 0;
  };
  REQUIRE(stdexec::sync_wait(stdexec::upon_error(std::move(sender), handle)).has_value());
  CHECK(seen == expected);
  CHECK(committed.empty());
}

TEST_CASE("Parallel decompression cancellation drains verified workers without writes", "[execution][decode]")
{
  auto check = []<class Format>() -> void {
    constexpr std::size_t capacity = 2;
    vector_sink archive;
    bytes const input(block_size * (capacity + 1), std::byte{ 'A' });
    if constexpr (std::is_same_v<Format, dacoexec::detail::huffman::batch_format>) {
      static_cast<void>(
        dacoexec::test::encode_checked(input, archive, dacoexec::huffman::encode_options{ .block_size_ = block_size }));
    } else {
      static_cast<void>(
        dacoexec::test::encode_checked(input, archive, dacoexec::ans::encode_options{ .block_size_ = block_size }));
    }
    auto source = std::views::all(archive.bytes_);
    using source_type = dacoexec::detail::codec::checked_decode_source<decltype(source), vector_sink, Format>;
    vector_sink output;
    timed_gate entered(capacity);
    timed_gate release(1);
    std::atomic<std::size_t> finished{ 0 };
    dacoexec::detail::codec::verify_body<Format> decode{};
    auto worker = [&](typename source_type::input_type frame) -> typename source_type::result_type {
      entered.arrive();
      if (!release.wait()) { throw std::runtime_error("Decode gate timed out"); }
      auto result = decode(std::move(frame));
      finished.fetch_add(1);
      return result;
    };
    exec::static_thread_pool pool{ capacity };
    stdexec::inplace_stop_source stop;
    std::promise<int> promise;
    auto future = promise.get_future();
    auto operation = stdexec::connect(dacoexec::detail::execution::ordered_parallel_on(
                                        pool.get_scheduler(), source_type{ source, &output, {} }, worker, capacity),
      completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
    stdexec::start(operation);
    bool const workers_entered = entered.wait();
    stop.request_stop();
    release.arrive();
    REQUIRE(future.get() == stopped_completion);
    REQUIRE(workers_entered);
    REQUIRE(finished.load() == capacity);
    REQUIRE(output.bytes_.empty());
  };
  check.operator()<dacoexec::detail::huffman::batch_format>();
  check.operator()<dacoexec::detail::ans::batch_format>();
}

TEST_CASE("Parallel decompression stopped before start reads and writes nothing", "[execution][decode]")
{
  stdexec::inplace_stop_source stop;
  stop.request_stop();
  std::size_t reads = 0;
  constexpr int source_size = 100;
  auto source = std::views::iota(0, source_size) | std::views::transform([&](int) -> std::byte {
    ++reads;
    return std::byte{};
  });
  auto check = [&](auto sender) -> void {
    std::promise<int> promise;
    auto future = promise.get_future();
    auto operation =
      stdexec::connect(std::move(sender), completion_receiver{ .promise_ = &promise, .token_ = stop.get_token() });
    stdexec::start(operation);
    REQUIRE(future.get() == stopped_completion);
  };
  bytes output;
  check(dacoexec::huffman::decompress_parallel_on(stdexec::inline_scheduler{}, source, std::back_inserter(output)));
  check(dacoexec::ans::decompress_parallel_on(stdexec::inline_scheduler{}, source, std::back_inserter(output)));
  REQUIRE(reads == 0);
  REQUIRE(output.empty());
}

TEST_CASE("DHF1 ordered acquisition and verification send typed diagnostics before publication", "[execution][dhf1]")
{
  using dacoexec::failure;
  using dacoexec::errc;
  using dacoexec::field;
  auto probe = [](auto wire, std::size_t capacity, std::size_t cap) -> std::optional<failure> {
    auto input = std::as_bytes(std::span(wire));
    vector_sink output;
    using source = dacoexec::detail::huffman::batch_source<decltype(input), vector_sink>;
    auto sender = dacoexec::detail::execution::ordered_parallel_on(stdexec::inline_scheduler{},
      source{ input, &output, { .max_frame_size_ = 4, .max_output_bytes_ = cap } },
      dacoexec::detail::huffman::batch_worker{},
      capacity);
    std::optional<failure> seen;
    auto handle = [&seen](auto const &error) -> dacoexec::detail::codec::stream_statistics {
      if constexpr (std::is_same_v<std::remove_cvref_t<decltype(error)>, failure>) {
        seen = error;
      } else {
        std::rethrow_exception(error);
      }
      return {};
    };
    auto const done = stdexec::sync_wait(stdexec::upon_error(std::move(sender), handle));
    REQUIRE(done.has_value());
    if (seen) {
      CHECK(output.bytes_.empty());
    } else {
      auto const stats = std::get<0>(*done);
      CHECK(stats.frames_ == 1);
      CHECK(stats.input_bytes_ == wire.size());
      CHECK(stats.output_bytes_ == 4);
      CHECK(output.bytes_ == bytes{ std::byte{ 'A' }, std::byte{ 'B' }, std::byte{ 'A' }, std::byte{ 'B' } });
    }
    return seen;
  };
  auto wire = dacoexec::test::dhf_wire;
  CHECK_FALSE(probe(wire, 2, 4));
  CHECK(probe(wire, 0, 4) == failure{ errc::invalid_argument, field::limits });
  constexpr std::size_t plain_offset = 72;
  CHECK(probe(wire, 2, 3) == failure{ errc::output_limit_exceeded, field::plain_size, plain_offset });
  constexpr std::size_t checksum_offset = 136;
  wire.at(checksum_offset / std::numeric_limits<unsigned char>::digits) ^= 1U;
  CHECK(probe(wire, 2, 4) == failure{ errc::checksum_mismatch, field::checksum, checksum_offset });
}

TEST_CASE("DHF1 public decompression passes a named span to the sink", "[execution][dhf1]")
{
  struct cursor_sink
  {
    bytes output_;

    auto write(std::span<std::byte const> &data) -> void
    {
      output_.insert(output_.end(), data.begin(), data.end());
      data = {};
    }
  };

  cursor_sink sink;
  auto const input = std::as_bytes(std::span(dacoexec::test::dhf_wire));
  auto const done =
    stdexec::sync_wait(dacoexec::huffman::decompress_parallel_on(stdexec::inline_scheduler{}, input, sink));
  if (done) {
    CHECK(std::get<0>(*done).output_bytes_ == 4);
  } else {
    FAIL("A complete DHF1 archive unexpectedly stopped");
  }
  CHECK(sink.output_ == bytes{ std::byte{ 'A' }, std::byte{ 'B' }, std::byte{ 'A' }, std::byte{ 'B' } });
}

TEST_CASE("DHF1 ordered encoding stops before publishing a failed worker result", "[execution][dhf1]")
{
  using dacoexec::failure;
  using dacoexec::errc;
  using dacoexec::field;
  namespace detail = dacoexec::detail;
  namespace dhf = detail::huffman;
  bytes plain(block_size * 2, std::byte{ 'x' });
  auto input = std::views::all(plain);
  vector_sink output;
  using source = dhf::checked_source<decltype(input), vector_sink, dhf::parallel_options>;
  std::size_t failed = 0;
  SECTION("failure in the first slot skips the second") { failed = 0; }
  SECTION("failure in the second slot discards the first") { failed = 1; }
  std::size_t started = 0;
  auto worker = [&](detail::byte_block block) -> auto {
    ++started;
    if (block.sequence_ == failed) { block.bytes_.clear(); }
    return dhf::prepare_worker{}(std::move(block));
  };
  auto sender = detail::execution::ordered_parallel_on(
    stdexec::inline_scheduler{}, source{ input, &output, { .block_size_ = block_size } }, worker, 2);
  std::optional<failure> seen;
  auto handle = [&seen](auto const &reason) -> detail::codec::stream_statistics {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(reason)>, failure>) {
      seen = reason;
    } else {
      std::rethrow_exception(reason);
    }
    return {};
  };
  auto const completed = stdexec::sync_wait(stdexec::upon_error(sender, handle));
  REQUIRE(completed.has_value());
  CHECK(started == failed + 1);
  CHECK(seen == failure{ errc::invalid_argument, field::plain_size });
  CHECK(std::ranges::equal(output.bytes_, dhf::signature));
}
