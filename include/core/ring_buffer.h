#pragma once

#include <atomic>
#include <cstddef>
#include <cstring>
#include <optional>
#include <type_traits>

namespace coretypes {

/// @brief Fixed-capacity lock-free single-producer single-consumer ring buffer.
/// Capacity must be a power of two because the implementation uses a bitmask to 
/// convert ever-increasing head/tail counters into the indexes within the buffer's 
/// Capacity (fixed-size array).
/// To map unbounded head/tail counters to the fixed-size array, buffer[t & mask] is used
/// in push() and pop() -> see details in the implementation.
/// Capacity is specified at compile time.
/// Overflow policy is drop-oldest: when full, push overwrites the oldest entry.
/// Thread safety: exactly one producer thread may call push(); exactly one
/// consumer thread may call pop(). No other synchronisation is required.
/// Each slot carries a version number (seqlock), so pop() can detect that push()
/// overwrote the slot while pop() was copying it, and retry instead of returning
/// a mix of old and new bytes. The producer never waits for the consumer.
template <typename T, std::size_t Capacity>
class RingBuffer
{
    static_assert(Capacity > 0 && (Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
	// T must be trivially copyable (e.g. with memcpy). No user-defined copy/move constructors or destructors.
    // Because the buffer copies objects using plain memory copies, without any mutexes or locks.
    // And that works only if if construction, copying and destruction can't do anything "clever".
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable for lock-free operation");

public:
    RingBuffer() = default;

    // Non-copyable, non-movable.
    RingBuffer(const RingBuffer&) = delete;
    RingBuffer& operator=(const RingBuffer&) = delete;
    RingBuffer(RingBuffer&&) = delete;
    RingBuffer& operator=(RingBuffer&&) = delete;

    /// @brief Push an item. If the buffer is full, the oldest item is overwritten.
    void push(const T& item)
    {
        // Load current write index (head)
        // (producer is the only one writing to head)
        // Relaxed = just read 64 bit value, no bit ordering constraints here, since only the producer thread writes to head
		// std::atomic<std::size_t> load() same as T x = y, but explicit
        std::size_t h = head.load(std::memory_order_relaxed);

        // Select the ring buffer slot
		// (h & mask) = h % Capacity -> wrap the index into [0, Capacity-1]
		// E.g. For Capacity = 8, mask = 7 (0b111).
		// If h = 10 (0b1010), then h & mask = 0b1010 & 0b0111 = 0b0010 = 2 -> write to buffer[2].
        Slot& slot = buffer[h & mask];

        // When the buffer is full, this slot still holds the oldest item and the consumer
        // may be copying it right now.
        // Odd number = "write in progress", even number "slot holds item number h".         
		slot.version.store(h * 2 + 1, std::memory_order_relaxed); // Mark the slot as "write in progress" - consumer doesn't read it yet.
        std::atomic_thread_fence(std::memory_order_release); // relsease = stores fefore this fence cannod be reordered after it by the compiler or CPU. 

        // Write the item into the ring buffer slot, one byte at a time. 
        // Every byte is an atomic - a consumer reading the slot at the same time gets a detectable conflict (version mismatch), 
        // not undefined behaviour. 
        // memcpy is valid because T is trivially copyable.
        unsigned char bytes[sizeof(T)];
        std::memcpy(bytes, &item, sizeof(T));
        for (std::size_t i = 0; i < sizeof(T); ++i)
            slot.bytes[i].store(bytes[i], std::memory_order_relaxed);

        // Mark the slot complete. Release = the byte stores above cannot be moved after this store.
        slot.version.store(h * 2 + 2, std::memory_order_release);

        // Publish the new head index
        // Release ensures that buffer write (above) cannot be reordered with this store by the
        // compiler or CPU.
        // h+1 = publish a new head index - comsumer sees new item is available
        head.store(h + 1, std::memory_order_release);
    }

    /// @brief Pop the oldest item, or return std::nullopt if empty.
    std::optional<T> pop()
    {
        // Retry until one -slot is copied without the producer overwriting it in the meantime.
        // A retry only happens when the producer laps the consumer during the copy.
        for (;;)
        {
            // Relaxed: only the consumer thread writes tail.
            std::size_t t = tail.load(std::memory_order_relaxed);

            // Acquire = everything after this load waits until we see 
            // what another thread has published before this load.
            std::size_t h = head.load(std::memory_order_acquire);
            if (t == h)
                return std::nullopt; // Buffer is empty

            // Overflow check: if producer has advanced more than Capacity
            // -> buffer is full -> oldest items were overwritten and are dropped by advancing tail index
            // (drop-oldest). Continue with the oldest item still in the buffer, h - Capacity.
            // E.g. Capacity = 8, t = 2, h = 12 -> items 2 and 3 are gone, next item is 4.
            if (h - t > Capacity)
                t = h - Capacity;

            const Slot& slot = buffer[t & mask];
            const std::size_t version = t * 2 + 2; 

			// Load the version first - must be even - means producer finished writing the item into 
            // the slot - we must start over.            
            if (slot.version.load(std::memory_order_acquire) != version)
                continue;

            unsigned char bytes[sizeof(T)];
            for (std::size_t i = 0; i < sizeof(T); ++i)
                bytes[i] = slot.bytes[i].load(std::memory_order_relaxed);
            
			// Acquire fence = all loads before this fence cannot be reordered after it by the compiler or CPU.
            std::atomic_thread_fence(std::memory_order_acquire);
            if (slot.version.load(std::memory_order_relaxed) != version)
                continue;

            T item;
            std::memcpy(&item, bytes, sizeof(T));

            // Publish the new tail index
            tail.store(t + 1, std::memory_order_release);
            return item;
        }
    }

    /// @brief Return the number of items currently available to the consumer.
    std::size_t size() const
    {
        // Load tail first: head only grows and tail never passes head, so a head loaded
        // afterwards is never behind this tail and h - t cannot underflow.
        std::size_t t = tail.load(std::memory_order_acquire);
        std::size_t h = head.load(std::memory_order_acquire);

        // After an overflow head can be more than Capacity ahead until pop() skips the
        // overwritten items, but only Capacity of them still exist.
        return h - t > Capacity ? Capacity : h - t;
    }

    /// @brief Return true when no items are available.
    bool empty() const { return size() == 0; }

private:
    // Bitmask for wrapping elements into the buffer. 
	// Capacity must be a power of two so that mask wraps the index 
    // into the range [0, Capacity-1] using bitwise AND.
    static constexpr std::size_t mask = Capacity - 1;

    // Lock-free = these atomics compile to plain CPU instructions. Otherwise std::atomic
    // would fall back to a hidden lock and the buffer would no longer be lock-free.
    static_assert(std::atomic<unsigned char>::is_always_lock_free, "Byte atomics must be lock-free");
    static_assert(std::atomic<std::size_t>::is_always_lock_free, "Index atomics must be lock-free");

    // One buffer entry: the item stored as atomic bytes plus its version number (seqlock).
    // version 0 = never written, odd = write in progress, n * 2 + 2 = holds item number n.
    struct Slot
    {
        std::atomic<std::size_t> version{0};
        std::atomic<unsigned char> bytes[sizeof(T)]{};
    };

    Slot buffer[Capacity]{};

    // Alignas forces head and tail onto separate 64-byte cache lines. 
    // Without this they'd likely share one line at some point 
	// Since the producer writes head on every push() and the consumer writes tail
    // on every pop(), this would cause false sharing.
	// Downside: 64 bytes instead of 8 bytes for each atomic variable
    alignas(64) std::atomic<std::size_t> head{0};
    alignas(64) std::atomic<std::size_t> tail{0};
};

} // namespace coretypes
