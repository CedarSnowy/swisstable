#pragma once

#include "swisstable.h"

#include <array>
#include <atomic>
#include <limits>
#include <mutex>
#include <thread>

// Readers may access the same entry concurrently. Hash, equality and value
// copies must support simultaneous const access. User callbacks must not
// reenter this map. Join all users before destruction.
// ShardBits selects 2^ShardBits inline shards (8 = 256, 10 = 1024).
// More shards reduce contention but increase object size and size() cost.
template <typename Key, typename Value,
          class Hasher = DefaultHasher<Key>,
          class KeyEqual = std::equal_to<Key>,
          class Allocator = std::allocator<HashPair<Key, Value>>,
          size_t ShardBits = 8>
class ConcurrentUnorderedMap {
    static constexpr size_t hash_bits = std::numeric_limits<size_t>::digits;
    static_assert(ShardBits > 0 && ShardBits < hash_bits, "invalid shard bit count");
    static constexpr size_t shard_count = size_t{1} << ShardBits;
    using Map = UnorderedMap<Key, Value, Hasher, KeyEqual, Allocator>;

    struct alignas(64) Shard {
        mutable std::atomic<bool> busy{false};
        Map map;
        // FlatTable::reserve unconditionally rehashes, even for smaller
        // requests. Track a lower bound on capacity in elements.
        size_t reserved = 15;

        explicit Shard(const Hasher &hash) : map(0, hash) {}

        void lock() const noexcept {
            while (busy.exchange(true, std::memory_order_seq_cst)) {
                while (busy.load(std::memory_order_relaxed)) std::this_thread::yield();
            }
        }
        void unlock() const noexcept { busy.store(false, std::memory_order_release); }
    };

    // Transpose the counters so readers on different stripes write separate
    // cache lines, even when accessing the same shard. Threads sharing a
    // stripe share counters, never ownership of a slot or a map pointer.
    static constexpr size_t stripe_count = 8;
    // Writers scan one counter per stripe. Limit each 64-byte line to two
    // shards so reads on unrelated shards invalidate fewer scanned lines.
    // At 256 shards the eight stripes occupy 64 KiB per map.
    struct alignas(32) ReaderCounter {
        std::atomic<unsigned> count{0};
    };
    struct alignas(64) ReaderStripe {
        std::array<ReaderCounter, shard_count> active{};
    };

    const Hasher hash_{};
    std::array<Shard, shard_count> shards_;
    mutable std::array<ReaderStripe, stripe_count> readers_{};

    static size_t reader_stripe() noexcept {
        static std::atomic<size_t> next{0};
        static thread_local const size_t index =
            next.fetch_add(1, std::memory_order_relaxed) % stripe_count;
        return index;
    }

    // Registration and the gate check must be ordered against the writer's
    // gate closure and scan. With seq_cst they cannot both miss each other.
    struct ReadGuard {
        std::atomic<unsigned> &count;

        ReadGuard(const ConcurrentUnorderedMap &owner, size_t index) noexcept
            : count(owner.readers_[reader_stripe()].active[index].count) {
            const auto &busy = owner.shards_[index].busy;
            for (;;) {
                count.fetch_add(1, std::memory_order_seq_cst);
                if (!busy.load(std::memory_order_seq_cst)) return;
                count.fetch_sub(1, std::memory_order_release);
                while (busy.load(std::memory_order_relaxed)) std::this_thread::yield();
            }
        }
        ~ReadGuard() { count.fetch_sub(1, std::memory_order_release); }
        ReadGuard(const ReadGuard &) = delete;
        ReadGuard &operator=(const ReadGuard &) = delete;
    };

    struct WriteGuard {
        std::lock_guard<Shard> gate;

        WriteGuard(ConcurrentUnorderedMap &owner, size_t index)
            : gate(owner.shards_[index]) {
            for (const auto &stripe : owner.readers_) {
                while (stripe.active[index].count.load(std::memory_order_seq_cst) != 0)
                    std::this_thread::yield();
            }
        }
    };

    static size_t route(size_t hash) {
        constexpr size_t prime = sizeof(size_t) == 8 ? 0x9e3779b97f4a7c15ULL : 0x9e3779b9u;
        return (hash * prime) >> (hash_bits - ShardBits);
    }

    // Rehashing must use the same seed as routing, even for stateful hashers.
    template <size_t... I>
    explicit ConcurrentUnorderedMap(std::index_sequence<I...>)
        : shards_{((void)I, Shard(hash_))...} {}

public:
    explicit ConcurrentUnorderedMap(size_t capacity = 0)
        : ConcurrentUnorderedMap(std::make_index_sequence<shard_count>{}) {
        if (capacity) reserve(capacity);
    }

    bool find(const Key &key, Value &out) const {
        return cvisit(key, [&](const auto &entry) { out = entry.value(); });
    }

    // Invoke once on a hit. The reference is valid only during the callback.
    template <class F>
    bool cvisit(const Key &key, F &&f) const {
        const size_t hash = hash_(key);
        const size_t index = route(hash);
        ReadGuard guard(*this, index);
        const Map &map = shards_[index].map;
        auto it = map.cfind_with_hash(key, hash);
        if (it == map.cend()) return false;
        f(*it);
        return true;
    }

    bool contains(const Key &key) const {
        return cvisit(key, [](const auto &) {});
    }

    // Visit one shard at a time, not a whole-map snapshot. As in cvisit,
    // each entry reference is valid only for the duration of its callback.
    template <class F>
    size_t visit_all(F &&f) const {
        size_t visited = 0;
        for (size_t index = 0; index < shard_count; ++index) {
            ReadGuard guard(*this, index);
            const Map &map = shards_[index].map;
            map.ctraverse(map.cbegin(), map.cend(), f);
            visited += map.size();
        }
        return visited;
    }

    bool insert(const Key &key, const Value &value) {
        return try_emplace(key, value);
    }

    template <class... Args>
    bool try_emplace(const Key &key, Args &&...args) {
        const size_t hash = hash_(key);
        const size_t index = route(hash);
        WriteGuard guard(*this, index);
        return shards_[index].map.try_emplace_with_hash(key, hash, std::forward<Args>(args)...).second;
    }

    bool insert_or_assign(const Key &key, const Value &value) {
        const size_t hash = hash_(key);
        const size_t index = route(hash);
        WriteGuard guard(*this, index);
        auto [it, inserted] = shards_[index].map.try_emplace_with_hash(key, hash, value);
        if (!inserted) it->value() = value;
        return inserted;
    }

    bool erase(const Key &key) {
        return erase_if(key, [](const auto &) { return true; }) != 0;
    }

    // Pred runs under the shard write lock and may modify only the value.
    template <class Pred>
    size_t erase_if(const Key &key, Pred &&pred) {
        const size_t hash = hash_(key);
        const size_t index = route(hash);
        WriteGuard guard(*this, index);
        Map &map = shards_[index].map;
        auto it = map.find_with_hash(key, hash);
        if (it == map.end() || !pred(*it)) return 0;
        map.erase_at(it);
        return 1;
    }

    // Lock one shard at a time. This is not an atomic whole-map snapshot.
    template <class Pred>
    size_t erase_if(Pred &&pred) {
        size_t erased = 0;
        for (size_t index = 0; index < shard_count; ++index) {
            WriteGuard guard(*this, index);
            erased += shards_[index].map.erase_if(pred);
        }
        return erased;
    }

    // Holding all gates in array order freezes sizes. Existing readers can
    // finish concurrently because size() does not modify any shard.
    size_t size() const {
        size_t total = 0;
        for (const auto &s : shards_) {
            s.lock();
            total += s.map.size();
        }
        for (const auto &s : shards_) s.unlock();
        return total;
    }

    // Distribute the request evenly. Skewed shards can grow independently.
    void reserve(size_t n) {
        const size_t per = n / shard_count + (n % shard_count != 0);
        for (size_t index = 0; index < shard_count; ++index) {
            WriteGuard guard(*this, index);
            Shard &s = shards_[index];
            if (per <= s.reserved || per <= s.map.size()) continue;
            s.map.reserve(per);
            s.reserved = per;
        }
    }
};
