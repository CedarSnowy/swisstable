// Concurrent benchmark: ConcurrentUnorderedMap (global shared_mutex + swisstable)
// vs boost::concurrent_flat_map, across thread counts and write ratios.
//
// Workload: table pre-filled with N = 1M uint64->uint64 entries (keys 0..N-1).
//   read  op: find on a key drawn from [0, 2N)  -> 50% hit / 50% miss
//   write op: erase(key in [0,N)) then insert the same key back (keeps size stable);
//             half of writes also touch keys via erase-miss path uniformly.
// Write ratio sweeps 0%..100%: this is the lock-contention axis.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <random>
#include <thread>
#include <vector>
#include <algorithm>

#include <boost/unordered/concurrent_flat_map.hpp>

#include "concurrent_swisstable.h"

using Key = uint64_t;
using Value = uint64_t;

static constexpr size_t kTableSize = 1'000'000;
static constexpr size_t kTotalOps = 5'000'000;
static constexpr int kReps = 3;

// ---------------- swisstable wrapper adapter ----------------

struct OursAdapter {
    ConcurrentUnorderedMap<Key, Value> map;
    OursAdapter() : map(kTableSize * 3 / 2) {}
    void prefill_one(Key k) { map.insert(k, k); }
    bool find(Key k, Value &out) { return map.find(k, out); }
    void write(Key k, std::mt19937_64 &rng) {
        Value v = k ^ rng();
        map.erase(k);
        map.insert(k, v);
    }
    size_t size() { return map.size(); }
};

// ---------------- boost adapter ----------------

struct BoostAdapter {
    boost::unordered::concurrent_flat_map<Key, Value> map;
    BoostAdapter() { map.reserve(kTableSize * 3 / 2); }
    void prefill_one(Key k) { map.emplace(k, k); }
    bool find(Key k, Value &out) {
        bool hit = false;
        map.visit(k, [&](const std::pair<const Key, Value> &kv) {
            out = kv.second;
            hit = true;
        });
        return hit;
    }
    void write(Key k, std::mt19937_64 &rng) {
        Value v = k ^ rng();
        map.erase(k);
        map.insert_or_assign(k, v);
    }
    size_t size() { return map.size(); }
};

// ---------------- driver ----------------

template <typename MapT>
double run_once(int nthreads, int write_permille) {
    MapT m;
    // prefill single-threaded
    for (size_t i = 0; i < kTableSize; ++i) {
        m.prefill_one(i);
    }

    std::atomic<size_t> done_count{0};
    std::atomic<bool> go{false};
    std::vector<std::thread> threads;
    size_t ops_per_thread = kTotalOps / nthreads;

    for (int t = 0; t < nthreads; ++t) {
        threads.emplace_back([&, t] {
            std::mt19937_64 rng(0x9E3779B97F4A7C15ULL * (t + 1));
            // uniform over [0, 2N): 50% hits for reads
            std::uniform_int_distribution<Key> key_dist(0, 2 * kTableSize - 1);
            std::uniform_int_distribution<int> op_dist(0, 999);
            Value sink = 0;
            while (!go.load(std::memory_order_acquire)) {}
            for (size_t i = 0; i < ops_per_thread; ++i) {
                Key k = key_dist(rng);
                if (op_dist(rng) < write_permille) {
                    // writes stay within [0, N) to keep size stable
                    Key wk = k % kTableSize;
                    m.write(wk, rng);
                } else {
                    Value v;
                    if (m.find(k, v)) sink += v;
                }
            }
            done_count.fetch_add(sink & 1);  // keep sink alive
        });
    }

    auto start = std::chrono::steady_clock::now();
    go.store(true, std::memory_order_release);
    for (auto &th : threads) th.join();
    auto end = std::chrono::steady_clock::now();

    double secs = std::chrono::duration<double>(end - start).count();
    if (m.size() != kTableSize) {
        fprintf(stderr, "size drift: %zu != %zu\n", m.size(), kTableSize);
        std::exit(1);
    }
    (void)done_count;
    return kTotalOps / secs;
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

int main() {
    const int threads[] = {1, 2, 4, 8};
    const int writes[] = {0, 100, 250, 500, 750, 1000};  // permille

    printf("%-6s %-6s | %16s %16s | %8s\n", "thr", "write%", "ours_ops/s", "boost_ops/s", "ours/boost");
    printf("---------------------------------------------------------------\n");
    for (int nt : threads) {
        for (int w : writes) {
            std::vector<double> a, b;
            for (int r = 0; r < kReps; ++r) a.push_back(run_once<OursAdapter>(nt, w));
            for (int r = 0; r < kReps; ++r) b.push_back(run_once<BoostAdapter>(nt, w));
            double ma = median(a), mb = median(b);
            printf("%-6d %-6s | %16.0f %16.0f | %8.2f\n",
                   nt, (std::to_string(w / 10) + "%").c_str(), ma, mb, ma / mb);
        }
    }
    return 0;
}
