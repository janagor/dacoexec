//! Acquire one independently tagged entropy frame before worker dispatch.
#ifndef DACOEXEC_MODEL_PARALLEL_DECODER_HPP
#define DACOEXEC_MODEL_PARALLEL_DECODER_HPP
#include <dacoexec/detail/codec/checked_parallel.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::model {
template<class Frame, auto Magic, auto Minima, auto Layout> struct entropy_batch
{
  using frame_type = Frame;
  using limits_type = codec::native_limits;
  static constexpr auto signature = Magic;
  static constexpr auto minima = Minima;

  static auto acquire(auto &source, codec::owned_body &body) -> bool
  {
    auto const layout = Layout(body.header_.kind_);
    auto const initial = initial_size(layout);
    auto &bytes = body.bytes_;
    bytes.resize(initial);
    if (!source.read(bytes, field::normalized_counts)) { return false; }
    auto size = initial;
    if (layout == model_layout::sparse) {
      auto const checked = metadata_length(std::span(bytes).template first<prefix_bytes>(), body.start_);
      if (auto const *error = checked.error_if()) {
        source.diagnostic_ = *error;
        return false;
      }
      size = *checked.value_if();
    }
    bytes.resize(size + body.header_.payload_size_);
    return source.read(std::span(bytes).subspan(initial, size - initial), field::normalized_counts)
           && source.read(std::span(bytes).subspan(size), field::body);
  }

  static auto preflight(Frame &frame, codec::step_io &pages) noexcept -> result<void>
  {
    if (!frame.payload_) { return result<void>::fail({ errc::invalid_state, field::body, frame.body_start_ }); }
    return frame.payload_->prepare(frame, pages);
  }
};
}// namespace dacoexec::detail::model
#endif
