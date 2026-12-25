#include "peak_allocations.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>

namespace {
struct alignas(std::max_align_t) allocation_header
{
  std::size_t size_;
  void *allocation_;
};

using dacoexec::test::allocation_statistics;

// This replaces global new: containers/smart pointers here would recurse into
// the allocator being measured. Raw allocation and header arithmetic are local.
// NOLINTBEGIN(cppcoreguidelines-owning-memory,cppcoreguidelines-no-malloc,hicpp-no-malloc,cppcoreguidelines-pro-bounds-pointer-arithmetic)
auto allocate(std::size_t size, std::size_t alignment) -> void *
{
  ++allocation_statistics().attempts_;
  alignment = std::max(alignment, alignof(allocation_header));
  auto const capacity = std::max(size, std::size_t{ 1 });
  auto const overhead = sizeof(allocation_header) + alignment - 1U;
  if (capacity > std::numeric_limits<std::size_t>::max() - overhead) { throw std::bad_alloc(); }
  auto *allocation = std::malloc(capacity + overhead);
  if (allocation == nullptr) { throw std::bad_alloc(); }
  void *pointer = static_cast<std::byte *>(allocation) + sizeof(allocation_header);
  auto space = capacity + alignment - 1U;
  if (std::align(alignment, capacity, pointer, space) == nullptr) {
    std::free(allocation);
    throw std::bad_alloc();
  }
  auto *header = static_cast<allocation_header *>(pointer) - 1;
  std::construct_at(header, allocation_header{ .size_ = size, .allocation_ = allocation });
  allocation_statistics().retained_ += size;
  allocation_statistics().peak_ = std::max(allocation_statistics().peak_, allocation_statistics().retained_);
  return pointer;
}

auto deallocate(void *pointer) noexcept -> void
{
  if (pointer == nullptr) { return; }
  auto *header = static_cast<allocation_header *>(pointer) - 1;
  allocation_statistics().retained_ -= header->size_;
  std::free(header->allocation_);
}

// NOLINTEND(cppcoreguidelines-owning-memory,cppcoreguidelines-no-malloc,hicpp-no-malloc,cppcoreguidelines-pro-bounds-pointer-arithmetic)
}// namespace

// Isolated executable: track both ordinary and over-aligned heap allocations.
auto operator new(std::size_t size) -> void * { return allocate(size, alignof(std::max_align_t)); }

auto operator new[](std::size_t size) -> void * { return ::operator new(size); }

auto operator delete(void *pointer) noexcept -> void { deallocate(pointer); }

auto operator delete[](void *pointer) noexcept -> void { deallocate(pointer); }

auto operator delete(void *pointer, [[maybe_unused]] std::size_t size) noexcept -> void { deallocate(pointer); }

auto operator delete[](void *pointer, [[maybe_unused]] std::size_t size) noexcept -> void { deallocate(pointer); }

auto operator new(std::size_t size, std::align_val_t alignment) -> void *
{ return allocate(size, static_cast<std::size_t>(alignment)); }

auto operator new[](std::size_t size, std::align_val_t alignment) -> void * { return ::operator new(size, alignment); }

auto operator delete(void *pointer, [[maybe_unused]] std::align_val_t alignment) noexcept -> void
{ deallocate(pointer); }

auto operator delete[](void *pointer, [[maybe_unused]] std::align_val_t alignment) noexcept -> void
{ deallocate(pointer); }

auto operator delete(void *pointer,
  [[maybe_unused]] std::size_t size,
  [[maybe_unused]] std::align_val_t alignment) noexcept -> void
{ deallocate(pointer); }

auto operator delete[](void *pointer,
  [[maybe_unused]] std::size_t size,
  [[maybe_unused]] std::align_val_t alignment) noexcept -> void
{ deallocate(pointer); }
