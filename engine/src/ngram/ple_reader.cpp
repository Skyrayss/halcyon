// src/ngram/ple_reader.cpp - see include/strata/ngram/ple_reader.hpp.
//
// Modified by Halcyon: the scan-resistant S3-FIFO row cache and the SPLE0001 cache-file
// persistence were adapted from MoE-Turbo (formerly Qwen4-8G-Turbo) commit 69dbeec,
// Copyright 2026 Qwen4-8G-Turbo Contributors, licensed under the Apache License 2.0
// (full text in LICENSE-APACHE at the repository root; see also NOTICE and
// THIRD_PARTY_NOTICES.md). Per Apache-2.0 section 4(b) this file states that it was
// changed: the cache was fitted to the newer PolyStrata ple_reader layout.
#include "strata/ngram/ple_reader.hpp"
#include "strata/platform/aux_cpus.hpp"
#include "strata/core/progress.hpp"   // #4682: a completed table read is progress for the serve watchdog

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace strata::ngram {

using platform::Completion;
using platform::DirectFile;
using platform::now_us;

double ReaderStats::percentile(double q) const {
    if (read_us.empty()) return 0.0;
    std::vector<float> v(read_us);
    const size_t k = std::min(v.size() - 1, (size_t) (q * (double) (v.size() - 1) + 0.5));
    std::nth_element(v.begin(), v.begin() + (ptrdiff_t) k, v.end());
    return v[k];
}

namespace {

constexpr size_t LATENCY_RING = 65536;
constexpr uint32_t WAYS = 8;
constexpr uint32_t EMPTY = 0xFFFFFFFFu;

struct FlatHash {
    size_t mask = 0;
    std::vector<uint32_t> keys;
    std::vector<uint32_t> vals;

    static uint64_t mix(uint32_t r) {
        uint64_t x = (uint64_t) r * 0x9E3779B97F4A7C15ull;
        return x ^ (x >> 29);
    }
    static size_t next_pow2(size_t n) {
        size_t p = 4;
        while (p < n) p <<= 1;
        return p;
    }
    void init(size_t expected, bool store_vals) {
        if (expected == 0) { mask = 0; keys.clear(); vals.clear(); return; }
        const size_t cap = next_pow2(expected * 2);
        mask = cap - 1;
        keys.assign(cap, EMPTY);
        if (store_vals) vals.assign(cap, EMPTY);
        else vals.clear();
    }
    uint32_t find(uint32_t key) const {
        if (mask == 0 || key == EMPTY) return EMPTY;
        size_t i = (size_t) mix(key) & mask;
        for (;;) {
            const uint32_t k = keys[i];
            if (k == EMPTY) return EMPTY;
            if (k == key) return vals.empty() ? 1u : vals[i];
            i = (i + 1) & mask;
        }
    }
    void insert(uint32_t key, uint32_t val = 1u) {
        if (mask == 0 || key == EMPTY) return;
        size_t i = (size_t) mix(key) & mask;
        for (;;) {
            const uint32_t k = keys[i];
            if (k == EMPTY || k == key) {
                keys[i] = key;
                if (!vals.empty()) vals[i] = val;
                return;
            }
            i = (i + 1) & mask;
        }
    }
    void erase(uint32_t key) {
        if (mask == 0 || key == EMPTY) return;
        size_t i = (size_t) mix(key) & mask;
        for (;;) {
            const uint32_t k = keys[i];
            if (k == EMPTY) return;
            if (k == key) break;
            i = (i + 1) & mask;
        }
        size_t hole = i;
        for (;;) {
            i = (i + 1) & mask;
            const uint32_t k = keys[i];
            if (k == EMPTY) {
                keys[hole] = EMPTY;
                if (!vals.empty()) vals[hole] = EMPTY;
                return;
            }
            const size_t home = (size_t) mix(k) & mask;
            if (((i - hole) & mask) <= ((i - home) & mask)) {
                keys[hole] = k;
                if (!vals.empty()) vals[hole] = vals[i];
                hole = i;
            }
        }
    }
};

/// Scan-resistant S3-FIFO row cache (Small 10% + Main 90% + Ghost filter).
struct RowCache {
    uint64_t cap = 0, s_cap = 0, m_cap = 0, g_cap = 0;
    uint32_t rb = ROW_BYTES;
    std::vector<uint32_t> keys;
    std::vector<uint8_t> data;
    std::vector<uint8_t> freq;
    std::vector<uint32_t> s_q, m_q, ghost_q;
    uint64_t s_head = 0, s_tail = 0, s_len = 0;
    uint64_t m_head = 0, m_tail = 0, m_len = 0;
    uint64_t g_head = 0, g_tail = 0, g_len = 0;
    uint64_t next_free = 0, used = 0;
    FlatHash slot_ht, ghost_ht;

    uint64_t capacity() const { return cap; }

    void init(uint64_t rows, uint32_t row_bytes = ROW_BYTES) {
        cap = rows; rb = row_bytes;
        s_head = s_tail = s_len = 0;
        m_head = m_tail = m_len = 0;
        g_head = g_tail = g_len = 0;
        next_free = 0; used = 0;
        if (cap == 0) {
            s_cap = m_cap = g_cap = 0;
            keys.clear(); data.clear(); freq.clear();
            s_q.clear(); m_q.clear(); ghost_q.clear();
            slot_ht.init(0, true); ghost_ht.init(0, false);
            return;
        }
        if (cap == 1) { s_cap = 1; m_cap = 0; g_cap = 0; }
        else { s_cap = std::max<uint64_t>(1, cap / 10); m_cap = cap - s_cap; g_cap = m_cap; }
        keys.assign((size_t) cap, EMPTY);
        data.assign((size_t) cap * rb, 0);
        freq.assign((size_t) cap, 0);
        s_q.assign((size_t) s_cap, 0);
        m_q.assign((size_t) m_cap, 0);
        ghost_q.assign((size_t) g_cap, 0);
        slot_ht.init((size_t) cap, true);
        ghost_ht.init((size_t) g_cap, false);
    }
    void s_push(uint32_t sid) { s_q[(size_t) s_tail] = sid; s_tail = (s_tail + 1) % s_cap; ++s_len; }
    uint32_t s_pop() { const uint32_t sid = s_q[(size_t) s_head]; s_head = (s_head + 1) % s_cap; --s_len; return sid; }
    void m_push(uint32_t sid) { m_q[(size_t) m_tail] = sid; m_tail = (m_tail + 1) % m_cap; ++m_len; }
    uint32_t m_pop() { const uint32_t sid = m_q[(size_t) m_head]; m_head = (m_head + 1) % m_cap; --m_len; return sid; }
    void ghost_push(uint32_t row) {
        if (g_cap == 0 || row == EMPTY || ghost_ht.find(row) != EMPTY) return;
        if (g_len == g_cap) {
            const uint32_t old = ghost_q[(size_t) g_head];
            g_head = (g_head + 1) % g_cap; --g_len;
            ghost_ht.erase(old);
        }
        ghost_q[(size_t) g_tail] = row; g_tail = (g_tail + 1) % g_cap; ++g_len;
        ghost_ht.insert(row);
    }
    uint32_t evict_m() {
        for (;;) {
            const uint32_t sid = m_pop();
            if (freq[sid] > 0) { --freq[sid]; m_push(sid); }
            else { slot_ht.erase(keys[sid]); keys[sid] = EMPTY; --used; return sid; }
        }
    }
    uint32_t evict_s_or_m() {
        while (s_len > 0) {
            const uint32_t sid = s_pop();
            if (freq[sid] > 0 && m_cap > 0) {
                freq[sid] = 0;
                if (m_len == m_cap) { const uint32_t victim = evict_m(); m_push(sid); return victim; }
                m_push(sid);
            } else {
                const uint32_t old_key = keys[sid];
                slot_ht.erase(old_key); keys[sid] = EMPTY; --used;
                ghost_push(old_key);
                return sid;
            }
        }
        return (next_free < cap) ? (uint32_t) next_free++ : evict_m();
    }
    const uint8_t* find(uint32_t row) {
        if (cap == 0 || row == EMPTY) return nullptr;
        const uint32_t sid = slot_ht.find(row);
        if (sid == EMPTY) return nullptr;
        if (freq[sid] < 3) ++freq[sid];
        return &data[(size_t) sid * rb];
    }
    void insert(uint32_t row, const uint8_t* bytes, bool preload = false) {
        if (cap == 0 || row == EMPTY || slot_ht.find(row) != EMPTY) return;
        const bool in_ghost = (!preload && g_cap > 0 && ghost_ht.find(row) != EMPTY);
        const bool to_main = (preload || in_ghost) && m_cap > 0;
        uint32_t sid;
        if (to_main) {
            if (m_len < m_cap) sid = (next_free < cap) ? (uint32_t) next_free++ : evict_s_or_m();
            else sid = evict_m();
        } else {
            if (s_len < s_cap && next_free < cap) sid = (uint32_t) next_free++;
            else sid = evict_s_or_m();
        }
        keys[sid] = row; freq[sid] = 0;
        std::memcpy(&data[(size_t) sid * rb], bytes, rb);
        slot_ht.insert(row, sid); ++used;
        if (to_main && m_len < m_cap) m_push(sid);
        else if (s_len < s_cap) s_push(sid);
        else m_push(sid);
    }
};

struct Use {
    uint32_t row;
    uint32_t in_page;      // byte offset of the row inside the read buffer
    uint8_t* dst;
};

struct Job {
    uint64_t offset = 0;   // aligned file offset
    uint32_t length = 0;   // PAGE or 2 * PAGE (a row that straddles a page boundary)
    uint32_t ticket = 0;
    std::vector<Use> uses;
    double issued_us = 0;
    bool keepalive = false;// no rows and no ticket: it only keeps the SSD awake (`set_keepalive`)
};

struct Miss {
    uint64_t first;
    uint32_t length;
    uint32_t row;
    uint32_t in_page;
    uint32_t order;
    uint8_t* dst;
};

struct TicketState {
    uint32_t pending = 0;  // jobs not yet completed
};

}  // namespace

// THREADING. With `io_thread` (the default) one worker thread owns every DirectFile call: it submits queued jobs
// and reaps completions, so `issue` on the caller's thread only builds jobs and wakes it (~11 us per ReadFile
// no longer lands on the host loop). `mu` guards everything below except `file`, which only the worker touches
// (plus `wake`, which is thread-safe). Without `io_thread` the caller does all of it, as before.
struct PleReader::Impl {
    DirectFile file;
    uint64_t table_offset = 0;
    uint64_t n_rows = 0;
    uint32_t row_bytes = ROW_BYTES;
    uint32_t max_inflight = 0;
    uint8_t* slab = nullptr;              // max_inflight slots of 2 pages
    std::vector<uint32_t> free_slots;
    std::vector<Job> inflight;            // indexed by slot
    std::vector<Completion> delayed;      // completed but held back by fault injection
    std::deque<Job> queue;                // not yet submitted
    std::unordered_map<uint32_t, TicketState> tickets;
    uint32_t next_ticket = 1;
    RowCache cache;
    uint64_t cache_loaded_used = 0;
    std::string cache_persist_path;
    ReaderStats stats;
    size_t ring_pos = 0;
    double delay_us = 0;
    std::string error;
    // the keep-alive (`set_keepalive`), steady-clock microseconds; `keep_us` 0 = off
    double keep_us = 0;
    double keep_window_us = 0;
    double last_issue_us = 0;             // the last `issue`
    double last_read_us = 0;              // the last read that went out, rows or keep-alive
    uint64_t rng = 0x9E3779B97F4A7C15ull;

    bool threaded = false;
    bool stop = false;
    std::mutex mu;
    std::condition_variable cv_work;      // worker: there is something to submit
    std::condition_variable cv_done;      // collectors: a ticket may have completed
    std::thread worker;

    uint8_t* slot_buf(uint32_t s) { return slab + (size_t) s * 2 * PAGE; }
    bool busy() const { return free_slots.size() < max_inflight || !delayed.empty(); }

    void cancel_queued() {
        for (const Job& job : queue) {
            auto it = tickets.find(job.ticket);
            if (it != tickets.end() && it->second.pending > 0) --it->second.pending;
        }
        queue.clear();
    }

    void record_latency(double us) {
        stats.read_us_sum += us;
        if (stats.read_us.size() < LATENCY_RING) stats.read_us.push_back((float) us);
        else stats.read_us[ring_pos++ % LATENCY_RING] = (float) us;
    }

    bool pump() {
        while (!queue.empty() && !free_slots.empty()) {
            const uint32_t s = free_slots.back();
            free_slots.pop_back();
            inflight[s] = std::move(queue.front());
            queue.pop_front();
            Job& j = inflight[s];
            j.issued_us = now_us();
            std::string kerr;             // a keep-alive read that cannot go out must not fail the reader
            if (!file.submit(j.offset, slot_buf(s), j.length, s, j.keepalive ? kerr : error)) {
                if (j.keepalive) {                 // no more of them: the SSD may sleep as before
                    keep_us = 0;
                    j.keepalive = false;
                    free_slots.push_back(s);
                    continue;
                }
                j.uses.clear();
                auto it = tickets.find(j.ticket);
                if (it != tickets.end() && it->second.pending > 0) --it->second.pending;
                free_slots.push_back(s);
                cancel_queued();
                return false;
            }
            last_read_us = j.issued_us;
            if (!j.keepalive) {                    // a keep-alive read counts when it completes (`finish`)
                stats.submit_us += now_us() - j.issued_us;
                ++stats.reads;
            }
        }
        return true;
    }

    /// When the next keep-alive read is due, or < 0 when none is: it is off, the reader failed, or no rows
    /// were asked for within the window (then the SSD may sleep; the next `issue` re-arms it).
    double keepalive_due(double now) const {
        if (keep_us <= 0 || !error.empty() || last_issue_us <= 0 || now - last_issue_us > keep_window_us) return -1;
        return last_read_us + keep_us;
    }

    /// One page of the table, a different one each time, so the SSD really reads (not its controller's buffer).
    void queue_keepalive() {
        rng ^= rng << 13;
        rng ^= rng >> 7;
        rng ^= rng << 17;
        const uint64_t first = table_offset / PAGE, end = (table_offset + n_rows * (uint64_t) row_bytes) / PAGE;
        Job j;
        j.offset = (first + (end > first ? rng % (end - first) : 0)) * PAGE;
        j.length = PAGE;
        j.keepalive = true;
        queue.push_back(std::move(j));
    }

    bool finish(const Completion& c) {
        const uint32_t s = (uint32_t) c.tag;
        if (s >= inflight.size()) {
            error = "PleReader: invalid table-read completion";
            cancel_queued();
            return false;
        }
        Job& j = inflight[s];
        if (j.keepalive) {                         // no rows: it counts once it is done, with how long it took;
            if (c.ok) {                            // a failed one turns the keep-alive off, not the reader
                ++stats.keepalive_reads;
                stats.keepalive_us_max = std::max(stats.keepalive_us_max, now_us() - j.issued_us);
            } else {
                keep_us = 0;
            }
            j.keepalive = false;
            free_slots.push_back(s);
            return error.empty() ? pump() : true;
        }
        if (!c.ok) {
            error = "PleReader: a table read failed";
            cancel_queued();
            j.uses.clear();
            auto it = tickets.find(j.ticket);
            if (it != tickets.end() && it->second.pending > 0) --it->second.pending;
            free_slots.push_back(s);
            return false;
        }
        strata::core::progress_beat();   // #4682: a slow drive that still returns rows is not a stopped engine (--ple-io direct: random 4 KiB reads, 16 a token)
        record_latency(now_us() - j.issued_us);
        stats.bytes += c.bytes;
        const uint8_t* buf = slot_buf(s);
        for (const Use& u : j.uses) {
            if (u.in_page + row_bytes > c.bytes) {
                error = "PleReader: short read inside the table";
                cancel_queued();
                j.uses.clear();
                auto it = tickets.find(j.ticket);
                if (it != tickets.end() && it->second.pending > 0) --it->second.pending;
                free_slots.push_back(s);
                return false;
            }
        }
        for (const Use& u : j.uses) {
            std::memcpy(u.dst, buf + u.in_page, row_bytes);
            cache.insert(u.row, buf + u.in_page);
        }
        auto it = tickets.find(j.ticket);
        if (it != tickets.end() && it->second.pending > 0) --it->second.pending;
        j.uses.clear();
        free_slots.push_back(s);
        return error.empty() ? pump() : true;
    }

    /// Completions (or wake packets) just returned by `file.wait`, applying fault injection.
    bool process(const Completion* got, int n) {
        bool ok = true;
        for (int i = 0; i < n; ++i) {
            if (got[i].tag == DirectFile::WAKE_TAG) continue;
            if (got[i].tag >= inflight.size()) {
                error = "PleReader: invalid table-read completion";
                cancel_queued();
                ok = false;
                continue;
            }
            if (delay_us > 0 && now_us() - inflight[(uint32_t) got[i].tag].issued_us < delay_us) {
                delayed.push_back(got[i]);
                ++stats.late_injected;
                continue;
            }
            if (!finish(got[i])) ok = false;   // drain the rest of this batch so no completed slot is stranded
        }
        return ok;
    }

    bool release_delayed() {
        const double now = now_us();
        for (size_t i = 0; i < delayed.size();) {
            if (now - inflight[(uint32_t) delayed[i].tag].issued_us >= delay_us) {
                const Completion c = delayed[i];
                delayed.erase(delayed.begin() + (ptrdiff_t) i);
                if (!finish(c)) return false;
            } else {
                ++i;
            }
        }
        return true;
    }

    /// Caller-thread mode: process whatever has completed; blocks up to `timeout_ms` for the first completion.
    bool drain(int timeout_ms) {
        Completion got[64];
        if (!delayed.empty()) {
            if (!release_delayed()) return false;
            timeout_ms = 0;                        // keep polling the held completions
        }
        const int n = file.wait(got, 64, timeout_ms);
        return process(got, n);
    }

    void worker_loop() {
        std::unique_lock<std::mutex> lk(mu);
        for (;;) {
            // Idle: wait for work. While rows are being asked for, the wait ends in time for a keep-alive read.
            while (!(stop || !queue.empty() || busy())) {
                const double now = now_us();
                const double due = keepalive_due(now);
                if (due < 0) cv_work.wait(lk);
                else if (now >= due) queue_keepalive();
                else cv_work.wait_for(lk, std::chrono::microseconds(std::max<int64_t>(1000, (int64_t) (due - now))));
            }
            if (stop && !busy()) break;
            if (error.empty() && !pump() && error.empty()) error = "PleReader: submit failed";
            if (!delayed.empty() && !release_delayed() && error.empty()) error = "PleReader: read failed";
            if (!error.empty()) {
                cv_done.notify_all();
                if (!busy()) { cv_work.wait(lk, [&] { return stop; }); break; }
            }
            if (!busy()) { cv_done.notify_all(); continue; }
            // Block in the port WITHOUT the lock, so `issue` can queue work; `issue` wakes us with a packet.
            const int timeout = delayed.empty() ? -1 : 0;
            lk.unlock();
            Completion got[64];
            const int n = file.wait(got, 64, timeout);
            lk.lock();
            if (!process(got, n) && error.empty()) error = "PleReader: read failed";
            cv_done.notify_all();
        }
    }
};

PleReader::PleReader() : impl_(new Impl) {}
PleReader::~PleReader() {
    close();
    delete impl_;
}

bool PleReader::open(const std::string& path, uint64_t table_offset, uint64_t n_rows, uint32_t max_inflight,
                     uint64_t cache_rows, std::string& err, bool io_thread, uint32_t row_bytes) {
    close();
    if (max_inflight == 0 || max_inflight > 1024) { err = "PleReader: max_inflight must be 1..1024"; return false; }
    if (row_bytes == 0 || row_bytes > PAGE) { err = "PleReader: row_bytes must be 1..4096"; return false; }
    if (!impl_->file.open(path, err)) return false;
    impl_->row_bytes = row_bytes;
    if (table_offset + n_rows * (uint64_t) row_bytes > impl_->file.size()) {
        err = "PleReader: the table extends past the end of " + path;
        close();
        return false;
    }
    impl_->table_offset = table_offset;
    impl_->n_rows = n_rows;
    impl_->slab = (uint8_t*) DirectFile::alloc_aligned((size_t) max_inflight * 2 * PAGE);
    if (impl_->slab == nullptr) { err = "PleReader: cannot allocate read buffers"; close(); return false; }
    impl_->inflight.assign(max_inflight, Job{});
    impl_->free_slots.clear();
    for (uint32_t s = max_inflight; s-- > 0;) impl_->free_slots.push_back(s);
    impl_->max_inflight = max_inflight;
    impl_->cache.init(cache_rows, row_bytes);
    impl_->cache_loaded_used = 0;
    impl_->cache_persist_path.clear();
    if (cache_rows > 0) {
        if (const char* cf = std::getenv("STRATA_PLE_CACHE_FILE"); cf && *cf) {
            impl_->cache_persist_path = cf;
            std::ifstream in(cf, std::ios::binary);
            if (in) {
                struct PleCacheHdr {
                    char magic[8];
                    uint64_t n_rows;
                    uint64_t table_offset;
                    uint32_t row_bytes;
                    uint32_t count;
                } hdr{};
                if (in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr)) &&
                    std::memcmp(hdr.magic, "SPLE0001", 8) == 0 &&
                    hdr.n_rows == n_rows && hdr.table_offset == table_offset &&
                    hdr.row_bytes == row_bytes && hdr.count > 0 && hdr.count <= cache_rows) {
                    const double t0 = now_us();
                    const size_t rec_sz = sizeof(uint32_t) + row_bytes;
                    std::vector<uint8_t> buf(std::min<size_t>(hdr.count, 65536) * rec_sz);
                    uint32_t rem = hdr.count;
                    while (rem > 0 && in) {
                        const uint32_t take = std::min<uint32_t>(rem, 65536);
                        if (!in.read(reinterpret_cast<char*>(buf.data()), (std::streamsize) (take * rec_sz))) break;
                        for (uint32_t k = 0; k < take; ++k) {
                            const uint8_t* p = buf.data() + (size_t) k * rec_sz;
                            uint32_t key = 0;
                            std::memcpy(&key, p, sizeof(uint32_t));
                            impl_->cache.insert(key, p + sizeof(uint32_t), /*preload=*/true);
                        }
                        rem -= take;
                    }
                    impl_->cache_loaded_used = impl_->cache.used;
                    std::fprintf(stderr, "ple: preloaded %llu cached rows from %s in %.1f ms\n",
                                 (unsigned long long) impl_->cache.used, cf, (now_us() - t0) / 1000.0);
                }
            }
        }
    }
    impl_->error.clear();
    impl_->keep_us = 0;
    impl_->last_issue_us = impl_->last_read_us = 0;
    impl_->rng = 0x9E3779B97F4A7C15ull ^ (uint64_t) now_us();
    if (impl_->rng == 0) impl_->rng = 1;
    reset_stats();
    impl_->stop = false;
    impl_->threaded = io_thread;
    if (io_thread) {
        try {
            impl_->worker = std::thread([this] { strata::aux_cpus::pin_current_thread(); impl_->worker_loop(); });
        } catch (const std::exception& e) {
            err = std::string("PleReader: cannot create I/O worker: ") + e.what();
            close();
            return false;
        } catch (...) {
            err = "PleReader: cannot create I/O worker";
            close();
            return false;
        }
    }
    return true;
}

void PleReader::close() {
    Impl& m = *impl_;
    if (m.worker.joinable()) {
        {
            std::lock_guard<std::mutex> lk(m.mu);
            m.stop = true;
            m.queue.clear();                       // unsubmitted work is dropped; in-flight reads still drain
        }
        m.cv_work.notify_all();
        m.file.wake();
        m.worker.join();
    }
    // Outstanding reads must finish before their buffers are released (caller-thread mode, or a worker that
    // stopped on an error).
    if (m.file.is_open()) {
        while (m.free_slots.size() < m.max_inflight) {
            Completion c[64];
            const int n = m.file.wait(c, 64, -1);
            if (n == 0) break;
            for (int i = 0; i < n; ++i)
                if (c[i].tag != DirectFile::WAKE_TAG) m.free_slots.push_back((uint32_t) c[i].tag);
        }
    }
    m.file.close();
    DirectFile::free_aligned(m.slab);
    m.slab = nullptr;
    m.queue.clear();
    m.tickets.clear();
    m.delayed.clear();
    m.inflight.clear();
    m.free_slots.clear();
    m.max_inflight = 0;
    if (!m.cache_persist_path.empty() && m.cache.cap > 0 && m.cache.used > m.cache_loaded_used) {
        const std::string tmp = m.cache_persist_path + ".tmp";
        std::error_code ec;
        const auto parent = std::filesystem::path(tmp).parent_path();
        if (!parent.empty()) std::filesystem::create_directories(parent, ec);
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (out) {
            struct PleCacheHdr {
                char magic[8];
                uint64_t n_rows;
                uint64_t table_offset;
                uint32_t row_bytes;
                uint32_t count;
            } hdr{};
            std::memcpy(hdr.magic, "SPLE0001", 8);
            hdr.n_rows = m.n_rows;
            hdr.table_offset = m.table_offset;
            hdr.row_bytes = m.row_bytes;
            hdr.count = (uint32_t) std::min<uint64_t>(m.cache.used, 0xFFFFFFFFu);
            out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
            const size_t rec_sz = sizeof(uint32_t) + m.row_bytes;
            std::vector<uint8_t> buf;
            buf.reserve(65536 * rec_sz);
            uint32_t written = 0;
            auto write_ring = [&](const std::vector<uint32_t>& q, uint64_t head, uint64_t len, uint64_t qcap) {
                for (uint64_t n = 0; n < len && written < hdr.count; ++n) {
                    const uint32_t sid = q[(size_t) ((head + n) % qcap)];
                    const uint32_t key = m.cache.keys[sid];
                    if (key == EMPTY) continue;
                    const size_t pos = buf.size();
                    buf.resize(pos + rec_sz);
                    std::memcpy(buf.data() + pos, &key, sizeof(uint32_t));
                    std::memcpy(buf.data() + pos + sizeof(uint32_t), &m.cache.data[(size_t) sid * m.row_bytes], m.row_bytes);
                    ++written;
                    if (buf.size() >= 65536 * rec_sz) {
                        out.write(reinterpret_cast<const char*>(buf.data()), (std::streamsize) buf.size());
                        buf.clear();
                    }
                }
            };
            if (m.cache.m_cap > 0) write_ring(m.cache.m_q, m.cache.m_head, m.cache.m_len, m.cache.m_cap);
            if (m.cache.s_cap > 0) write_ring(m.cache.s_q, m.cache.s_head, m.cache.s_len, m.cache.s_cap);
            if (!buf.empty()) out.write(reinterpret_cast<const char*>(buf.data()), (std::streamsize) buf.size());
            out.flush();
            const bool ok = (bool) out;
            out.close();
            if (ok) {
                std::filesystem::rename(tmp, m.cache_persist_path, ec);
                if (ec) {
                    std::filesystem::remove(m.cache_persist_path, ec);
                    ec.clear();
                    std::filesystem::rename(tmp, m.cache_persist_path, ec);
                }
            } else {
                std::filesystem::remove(tmp, ec);
            }
        }
    }
    m.cache_persist_path.clear();
    m.cache_loaded_used = 0;
    m.cache.init(0);
    m.threaded = false;
    m.stop = false;
    m.keep_us = 0;
    m.last_issue_us = m.last_read_us = 0;
}

bool PleReader::is_open() const { return impl_->file.is_open(); }
uint32_t PleReader::row_bytes() const { return impl_->row_bytes; }

PleReader::Ticket PleReader::issue(const uint32_t* rows, size_t n, uint8_t* out_raw) {
    Impl& m = *impl_;
    std::unique_lock<std::mutex> lk(m.mu, std::defer_lock);
    if (m.threaded) lk.lock();
    const uint32_t id = m.next_ticket++;
    if (m.next_ticket == 0) m.next_ticket = 1;
    const double now = now_us();
    const bool rearm = m.keep_us > 0 && (m.last_issue_us <= 0 || now - m.last_issue_us > m.keep_window_us);
    m.last_issue_us = now;
    TicketState& ts = m.tickets[id];
    // After a failed read the reader stays failed (`collect` reports `error` until the next `open`) and its worker has
    // parked (worker_loop). A ticket queued now would never be read and `collect` would wait for it for ever, so it
    // is not queued: it has no jobs, and `collect` returns the error at once.
    if (!m.error.empty()) {
        ts.pending = 0;
        return Ticket{id};
    }
    // The common batches -- a decode step's 1..16 rows, the prefetch of PLE_N_HEADS = 16 -- are folded in a fixed stack
    // buffer: no hash table, no temporary job vector, sorted by page offset and merged in one pass straight into the
    // queue.  A batch above kStackMisses (a prompt chunk's thousands of rows) takes the general path below: a hash by page,
    // as before.  Measured, the sort of every miss loses to the hash there when many rows share a page, so the stack path is
    // kept to the size it wins at.  Nothing here outlives the call, so concurrent issuers (they hold m.mu when threaded)
    // share no scratch.
    if (n > UINT32_MAX) {
        m.error = "PleReader: more than 2^32 rows in one issue";
        ts.pending = 0;
        return Ticket{id};
    }
    constexpr size_t kStackMisses = 64;
    uint32_t n_jobs = 0;
    if (n <= kStackMisses) {
        Miss misses[kStackMisses];
        size_t n_miss = 0;
        const uint32_t rb = m.row_bytes;
        for (size_t i = 0; i < n; ++i) {
            uint8_t* dst = out_raw + i * rb;
            ++m.stats.requests;
            if (rows[i] >= m.n_rows) {
                std::memset(dst, 0, rb);
                continue;
            }
            if (const uint8_t* hit = m.cache.find(rows[i])) {
                std::memcpy(dst, hit, rb);
                ++m.stats.cache_hits;
                continue;
            }
            const uint64_t at = m.table_offset + (uint64_t) rows[i] * rb;
            const uint64_t first = at / PAGE * PAGE;
            const uint32_t length = (uint32_t) ((at + rb - 1) / PAGE * PAGE - first + PAGE);
            misses[n_miss++] = Miss{first, length, rows[i], (uint32_t) (at - first), (uint32_t) i, dst};
        }
        // Sorted by offset: prefill chunks then read the SSD in near-sequential order, and equal pages sit adjacent.
        if (n_miss > 1) {
            std::sort(misses, misses + n_miss, [](const Miss& a, const Miss& b) {
                return a.first != b.first ? a.first < b.first : a.order < b.order;
            });
        }
        for (size_t k = 0; k < n_miss;) {
            const uint64_t first = misses[k].first;
            size_t end = k + 1;
            uint32_t length = misses[k].length;
            while (end < n_miss && misses[end].first == first) {
                length = std::max(length, misses[end].length);
                ++m.stats.dedup_rows;
                ++end;
            }
            Job j;
            j.offset = first;
            j.length = length;
            j.ticket = id;
            j.uses.reserve(end - k);
            for (; k < end; ++k) j.uses.push_back(Use{misses[k].row, misses[k].in_page, misses[k].dst});
            m.queue.push_back(std::move(j));
            ++n_jobs;
        }
    } else {
        std::unordered_map<uint64_t, size_t> by_page;     // aligned offset -> index in `jobs`
        std::vector<Job> jobs;
        for (size_t i = 0; i < n; ++i) {
            const uint32_t rb = m.row_bytes;
            uint8_t* dst = out_raw + i * rb;
            ++m.stats.requests;
            if (rows[i] >= m.n_rows) {
                std::memset(dst, 0, rb);
                continue;
            }
            if (const uint8_t* hit = m.cache.find(rows[i])) {
                std::memcpy(dst, hit, rb);
                ++m.stats.cache_hits;
                continue;
            }
            const uint64_t at = m.table_offset + (uint64_t) rows[i] * rb;
            const uint64_t first = at / PAGE * PAGE;
            const uint32_t length = (uint32_t) ((at + rb - 1) / PAGE * PAGE - first + PAGE);
            auto f = by_page.find(first);
            if (f != by_page.end()) {
                Job& j = jobs[f->second];
                j.length = std::max(j.length, length);
                j.uses.push_back(Use{rows[i], (uint32_t) (at - first), dst});
                ++m.stats.dedup_rows;
                continue;
            }
            by_page.emplace(first, jobs.size());
            Job j;
            j.offset = first;
            j.length = length;
            j.ticket = id;
            j.uses.push_back(Use{rows[i], (uint32_t) (at - first), dst});
            jobs.push_back(std::move(j));
        }
        // Sorted by offset: prefill chunks then read the SSD in near-sequential order.
        std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) { return a.offset < b.offset; });
        n_jobs = (uint32_t) jobs.size();
        for (Job& j : jobs) m.queue.push_back(std::move(j));
    }
    ts.pending = n_jobs;
    const bool has_jobs = ts.pending > 0;
    if (m.threaded) {
        lk.unlock();
        if (has_jobs) {
            m.cv_work.notify_one();
            m.file.wake();                         // in case the worker is blocked in the port
        } else if (rearm) {
            m.cv_work.notify_one();                // the keep-alive had lapsed: start it again
        }
    } else if (!m.pump() && m.error.empty()) {
        m.error = "PleReader: submit failed";
    }
    return Ticket{id};
}

bool PleReader::collect(Ticket t, std::string& err) {
    Impl& m = *impl_;
    const double start = now_us();
    if (m.threaded) {
        std::unique_lock<std::mutex> lk(m.mu);
        auto it = m.tickets.find(t.id);
        if (it == m.tickets.end()) { err = "PleReader: unknown ticket"; return false; }
        m.cv_done.wait(lk, [&] {
            const auto current = m.tickets.find(t.id);
            return current == m.tickets.end() || current->second.pending == 0;
        });
        it = m.tickets.find(t.id);
        if (it == m.tickets.end()) { err = "PleReader: unknown ticket"; return false; }
        if (!m.error.empty()) { err = m.error; m.tickets.erase(it); return false; }
        m.stats.wait_us += now_us() - start;
        m.tickets.erase(it);
        return true;
    }
    auto it = m.tickets.find(t.id);
    if (it == m.tickets.end()) { err = "PleReader: unknown ticket"; return false; }
    while (it->second.pending > 0) {
        const bool drained = m.drain(-1);
        if (!drained && m.error.empty()) m.error = "PleReader: read failed";
        it = m.tickets.find(t.id);
        if (it == m.tickets.end()) { err = "PleReader: unknown ticket"; return false; }
    }
    if (!m.error.empty()) { err = m.error; m.tickets.erase(it); return false; }
    m.stats.wait_us += now_us() - start;
    m.tickets.erase(it);
    return true;
}

void PleReader::set_keepalive(double period_ms, double window_s) {
    Impl& m = *impl_;
    {
        std::lock_guard<std::mutex> lk(m.mu);
        m.keep_us = m.threaded && period_ms > 0 ? period_ms * 1000.0 : 0.0;
        m.keep_window_us = window_s > 0 ? window_s * 1e6 : 0.0;
    }
    m.cv_work.notify_all();
}

void PleReader::set_injected_delay_us(double delay_us) {
    std::lock_guard<std::mutex> lk(impl_->mu);
    impl_->delay_us = delay_us < 0 ? 0 : delay_us;
}
const ReaderStats& PleReader::stats() const { return impl_->stats; }
ReaderStats PleReader::snapshot() const {
    Impl& m = *impl_;
    std::unique_lock<std::mutex> lk(m.mu, std::defer_lock);
    if (m.threaded) lk.lock();
    return m.stats;
}
void PleReader::reset_stats() {
    Impl& m = *impl_;
    std::unique_lock<std::mutex> lk(m.mu, std::defer_lock);
    if (m.threaded) lk.lock();                     // the worker may be counting a keep-alive read
    m.stats = ReaderStats{};
    m.ring_pos = 0;
}
uint64_t PleReader::cache_capacity() const { return impl_->cache.capacity(); }
uint64_t PleReader::cache_size() const { return impl_->cache.used; }

}  // namespace strata::ngram
