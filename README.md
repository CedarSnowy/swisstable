# swisstable

Implement the UnorderedMap and UnorderedSet containers based on Swisstable, has the same interface as STL(support mostly), and is 2 to 1000 times faster than STL.  

The implementation is more concise than the official one, and you can directly include the header file to use.



## compile

`g++ -O2 -std=c++17 ./perf_test.cpp -o perf_test`

## performance test

<table align="center" border="1" cellpadding="15">
  <!-- 表头：操作 + x86信息 + arm信息 -->
  <tr>
    <th></th>
    <th>
      <strong>x86_64</strong><br>
      - cpu: 16 Intel(R) Xeon(R) Gold 6161 CPU @ 2.20GHz<br>
      - memory: 64G
    </th>
    <th>
      <strong>ARM</strong><br>
      - cpu: Neoverse N2<br>
      - memory: 32G
    </th>
  </tr>

  <!-- 插入操作行 -->
  <tr>
    <td align="center" valign="middle"><strong>insert</strong></td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/x86_64/insert_performance_log.png" width="500" height="400" alt="x86 insert" />
    </td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/insert_performance_log.png" width="500" height="400" alt="arm insert" />
    </td>
  </tr>

  <!-- 查找操作行 -->
  <tr>
    <td align="center" valign="middle"><strong>find</strong></td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/x86_64/find_performance_log.png" width="500" height="400" alt="x86 find" />
    </td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/find_performance_log.png" width="500" height="400" alt="arm find" />
    </td>
  </tr>

  <!-- 删除操作行 -->
  <tr>
    <td align="center" valign="middle"><strong>erase</strong></td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/x86_64/erase_performance_log.png" width="500" height="400" alt="x86 erase" />
    </td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/erase_performance_log.png" width="500" height="400" alt="arm erase" />
    </td>
  </tr>

  <!-- 清空操作行 -->
  <tr>
    <td align="center" valign="middle"><strong>clear</strong></td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/x86_64/clear_performance_log.png" width="500" height="400" alt="x86 clear" />
    </td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/clear_performance_log.png" width="500" height="400" alt="arm clear" />
    </td>
  </tr>

  <!-- 迭代操作行 -->
  <tr>
    <td align="center" valign="middle"><strong>iterate</strong></td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/x86_64/iterate_performance_log.png" width="500" height="400" alt="x86 iterate" />
    </td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/iterate_performance_log.png" width="500" height="400" alt="arm iterate" />
    </td>
  </tr>

  <!-- 并发 map 行：perf_test.cpp 同场景（insert / find / erase / clear / iterate，100..10M 元素），8 线程绑核，
       ConcurrentUnorderedMap vs boost::unordered::concurrent_flat_map 1.86 vs std::unordered_map + shared_mutex，3 次运行取中位数 -->

  <tr>
    <td align="center" valign="middle"><strong>concurrent insert</strong></td>
    <td align="center">-</td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/concurrent_insert_performance_log.png" width="500" height="400" alt="arm concurrent insert" />
    </td>
  </tr>

  <tr>
    <td align="center" valign="middle"><strong>concurrent find</strong></td>
    <td align="center">-</td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/concurrent_find_performance_log.png" width="500" height="400" alt="arm concurrent find" />
    </td>
  </tr>

  <tr>
    <td align="center" valign="middle"><strong>concurrent erase</strong></td>
    <td align="center">-</td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/concurrent_erase_performance_log.png" width="500" height="400" alt="arm concurrent erase" />
    </td>
  </tr>

  <tr>
    <td align="center" valign="middle"><strong>concurrent clear</strong></td>
    <td align="center">-</td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/concurrent_clear_performance_log.png" width="500" height="400" alt="arm concurrent clear" />
    </td>
  </tr>

  <tr>
    <td align="center" valign="middle"><strong>concurrent iterate</strong></td>
    <td align="center">-</td>
    <td align="center">
      <img src="https://github.com/CedarSnowy/swisstable/blob/main/img/arm/concurrent_iterate_performance_log.png" width="500" height="400" alt="arm concurrent iterate" />
    </td>
  </tr>
</table>

concurrent rows: the same scenario as the single-threaded rows above (perf_test.cpp: insert / find / erase / clear /
iterate over 100 .. 10M int -> int entries, find and erase keys drawn from [0, 2N) so about half hit, iterate = 10
traversals, total time per phase), run with 8 threads pinned one per core on ConcurrentUnorderedMap,
boost::unordered::concurrent_flat_map (Boost 1.86) and std::unordered_map + std::shared_mutex (one lock per
operation); clear of the concurrent map is erase_if over all shards; iterate visits every shard under a read guard with
FlatTable::ctraverse (SwissTable (ctraverse)); the cbegin/cend + operator++ path is shown for reference.
ARM Neoverse N2, GCC 11.5 -O3 -march=native, medians of 3 runs.

## usage

```c++
#include "swisstable.h"
int main() {
    UnorderedMap<int, int> m;

    for (size_t i = 0; i < 100; ++i) {
        m.try_empace(i, i);
    }

    for (size_t i = 0; i < 100; ++i) {
        m.find(i);
    }

    size_t sum = 0;
    auto cal_sum = [&sum](HashPair<int, int> &pair) {
        sum += pair.second;
    };
    map.ctraverse(map.cbegin(), map.cend(), cal_sum);

    for (size_t i = 0; i < 100; ++i) {
        m.erase(i);
    }
}
```
