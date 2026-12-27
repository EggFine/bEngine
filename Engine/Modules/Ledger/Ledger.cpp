#include "Modules/Ledger/Ledger.hpp"

#include "Core/File.hpp"
#include "Modules/Ledger/Region.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <utility>

namespace be::ledger {

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr size_t FileLimit = size_t(1) << 30, HeadLimit = size_t(64) << 20;
constexpr std::string_view Ending = ".region";
// Chunks from the player to the nearest edge of a region: read by then, and let go of past that.
constexpr int32_t Near = 10, Far = 20;

double since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

std::string fileName(RegionPos r, uint32_t number) {
    return std::to_string(r.x) + '.' + std::to_string(r.z) + '.' + std::to_string(number) + std::string(Ending);
}
// The number in such a name.
std::optional<uint32_t> numberIn(std::string_view name) {
    if (!name.ends_with(Ending)) return {};
    name.remove_suffix(Ending.size());
    const size_t dot = name.rfind('.');
    if (dot == name.npos) return {};
    uint32_t number = 0;
    const auto [end, failed] = std::from_chars(name.data() + dot + 1, name.data() + name.size(), number);
    if (failed != std::errc() || end != name.data() + name.size()) return {};
    return number;
}

// A virus scanner or an indexer may hold a file for a moment.
template <class F> auto patiently(F run) {
    for (int attempt = 0;; ++attempt) {
        try {
            return run();
        } catch (const std::exception&) {
            if (attempt == 4) throw;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10 << attempt));
    }
}

int32_t chunksTo(RegionPos r, world::ChunkPos c) {
    const auto gap = [](int64_t first, int64_t at) {
        return std::max<int64_t>({first - at, at - (first + RegionChunks - 1), 0});
    };
    return int32_t(std::max(gap(int64_t(r.x) * RegionChunks, c.x), gap(int64_t(r.z) * RegionChunks, c.z)));
}

} // namespace

struct Ledger::Impl {
    // What the game sees. Only its own thread touches these.
    struct Held {
        Region region;
        bool changed = false;             // Since it was last handed over.
        uint64_t job = 0;                 // The last one it was handed to.
        bool leaving = false;             // To be let go once it is written.
    };
    fs::path folder;
    Origin origin;
    std::string name;
    std::vector<fs::path> heads;
    std::map<RegionPos, uint32_t> numbers; // The file each region is in, also when that is still to be written.
    std::map<RegionPos, Held> held;
    std::set<RegionPos> asked; // To be read by the thread.
    std::optional<world::ChunkPos> middle;
    uint32_t next = 1;
    uint64_t jobs = 0, saves = 0, done = 0;
    std::vector<Notice> told;
    Costs cost;

    // Between the two threads.
    struct Sheet {
        Region region; // Shares its pages. Neither side changes a page it shares.
        uint32_t number = 0;
    };
    struct Job {
        uint64_t id = 0;
        std::optional<RegionPos> read; // Otherwise it writes.
        uint32_t number = 0;
        std::vector<Sheet> sheets;
        std::optional<fs::path> head;
        std::string text;
        std::set<uint32_t> needs; // The files the head names.
    };
    struct Result {
        Job job;
        std::optional<Region> region;
        std::string failure; // Empty when all went well.
        fs::path file;       // That failed.
        size_t bytes = 0;
        double ms = 0;
    };
    mutable std::mutex lock;
    std::condition_variable wake, ready;
    std::deque<Job> queue;
    std::vector<Result> results;
    std::atomic<bool> some = false; // Results.
    bool stopping = false;
    std::set<uint32_t> missing; // Files that could not be written. Only the thread's.
    std::thread thread;

    void work();
    void write(Result&);
    void sweep(std::set<uint32_t> kept);
    Region load(RegionPos, uint32_t number) const;

    void send(Job job, bool first = false) {
        {
            const std::lock_guard guard(lock);
            first ? queue.push_front(std::move(job)) : queue.push_back(std::move(job));
        }
        wake.notify_one();
    }
    void prefetch(RegionPos);
    void collect();
    void settle(Result&&);
    void damaged(RegionPos, uint32_t number, const std::string& reason);
    Held& need(RegionPos);
    Page* page(world::ChunkPos, bool make);
    Sheet hand(Held&, uint64_t job);
    uint64_t pending() const { return jobs - done; }
};

// The writing thread.

Region Ledger::Impl::load(RegionPos r, uint32_t number) const {
    return patiently([&] { return decode(readFile(folder / fileName(r, number), FileLimit), origin, r); });
}

void Ledger::Impl::work() {
    std::unique_lock guard(lock);
    while (true) {
        wake.wait(guard, [&] { return stopping || !queue.empty(); });
        if (queue.empty()) return;
        Result result;
        result.job = std::move(queue.front());
        queue.pop_front();
        guard.unlock();
        const auto start = Clock::now();
        if (result.job.read) {
            result.file = folder / fileName(*result.job.read, result.job.number);
            try {
                result.region = load(*result.job.read, result.job.number);
            } catch (const std::exception& e) {
                result.failure = e.what();
            }
        } else {
            write(result);
        }
        result.ms = since(start);
        guard.lock();
        results.push_back(std::move(result));
        some = true;
        ready.notify_all();
    }
}

void Ledger::Impl::write(Result& result) {
    for (const Sheet& s : result.job.sheets) {
        const fs::path file = folder / fileName(s.region.pos, s.number);
        try {
            const std::string bytes = encode(s.region, origin);
            patiently([&] {
                fs::create_directories(folder);
                writeFileReplacing(file, bytes, true);
            });
            result.bytes += bytes.size();
        } catch (const std::exception& e) {
            missing.insert(s.number);
            result.failure = e.what();
            result.file = file;
        }
    }
    if (!result.job.head) return;
    if (result.failure.empty())
        for (uint32_t number : result.job.needs)
            if (missing.contains(number)) result.failure = "An earlier part could not be written", result.file = *result.job.head;
    if (!result.failure.empty()) return; // The old head still names files that are all there.
    try {
        patiently([&] { writeFileReplacing(*result.job.head, result.job.text, true); });
        result.bytes += result.job.text.size();
    } catch (const std::exception& e) {
        result.failure = e.what();
        result.file = *result.job.head;
        return;
    }
    sweep(result.job.needs);
}

// Deletes the files of this world that no head names. Rather leaves too many:
// nothing goes while a head cannot be read, and what is damaged never does.
void Ledger::Impl::sweep(std::set<uint32_t> kept) {
    try {
        for (const fs::path& head : heads) {
            if (!fs::exists(head)) continue;
            const std::string text = readFile(head, HeadLimit);
            if (const auto table = Table::find(text)) {
                if (table->folder != name) continue;
                for (const Table::Entry& e : table->regions) kept.insert(e.number);
            } else if (text.find(name) != text.npos) {
                return;
            }
        }
        std::vector<fs::path> old;
        for (const auto& entry : fs::directory_iterator(folder)) {
            const std::string file = pathText(entry.path().filename());
            const auto number = numberIn(file);
            if ((number && !kept.contains(*number)) || file.ends_with(std::string(Ending) + ".tmp")) old.push_back(entry.path());
        }
        for (const fs::path& file : old) {
            std::error_code ignored;
            if (file.extension() == ".tmp" || whole(readFile(file, FileLimit))) fs::remove(file, ignored);
        }
    } catch (const std::exception&) {
        // The next save tries again.
    }
}

// The game's thread.

void Ledger::Impl::damaged(RegionPos r, uint32_t number, const std::string& reason) {
    told.push_back({Notice::Kind::Damaged, folder / fileName(r, number), reason, r});
}

void Ledger::Impl::settle(Result&& result) {
    if (result.job.read) {
        const RegionPos r = *result.job.read;
        // Whoever could not wait has read it already.
        const auto file = numbers.find(r);
        if (file == numbers.end() || file->second != result.job.number) return;
        if (!asked.erase(r) || held.contains(r)) return;
        Held& h = held[r];
        if (result.region) h.region = std::move(*result.region);
        else damaged(r, result.job.number, result.failure);
        h.region.pos = r;
        return;
    }
    done = result.job.id;
    cost.written += result.bytes;
    cost.writeWorst = std::max(cost.writeWorst, result.ms);
    const bool failed = !result.failure.empty();
    for (const Sheet& s : result.job.sheets) {
        const auto it = held.find(s.region.pos);
        if (it == held.end()) continue;
        Held& h = it->second;
        if (failed) h.changed = true; // The next save writes it once more, under a new number.
        if (h.leaving && !h.changed && h.job == result.job.id) held.erase(it);
    }
    if (failed) told.push_back({Notice::Kind::Failed, result.file, result.failure, {}, result.job.head ? result.job.id : 0});
    else if (result.job.head) told.push_back({Notice::Kind::Saved, *result.job.head, {}, {}, result.job.id});
    saves -= result.job.head.has_value();
}

void Ledger::Impl::collect() {
    if (!some.load(std::memory_order_relaxed)) return;
    std::vector<Result> fresh;
    {
        const std::lock_guard guard(lock);
        fresh.swap(results);
        some = false;
    }
    for (Result& r : fresh) settle(std::move(r));
}

Ledger::Impl::Held& Ledger::Impl::need(RegionPos r) {
    collect();
    if (const auto it = held.find(r); it != held.end()) return it->second;
    const auto file = numbers.find(r);
    if (file != numbers.end()) {
        const auto start = Clock::now();
        std::optional<Region> region;
        std::string failure;
        try {
            region = load(r, file->second);
        } catch (const std::exception& e) {
            failure = e.what();
        }
        asked.erase(r);
        ++cost.waits;
        cost.waitWorst = std::max(cost.waitWorst, since(start));
        Held& h = held[r];
        if (region) h.region = std::move(*region);
        else damaged(r, file->second, failure);
        h.region.pos = r;
        return h;
    }
    Held& h = held[r];
    h.region.pos = r;
    return h;
}

Page* Ledger::Impl::page(world::ChunkPos c, bool make) {
    Held& h = need(RegionPos::of(c));
    const uint8_t index = chunkIn(c);
    const auto it = h.region.pages.find(index);
    if (it == h.region.pages.end()) return make ? (h.region.pages[index] = std::make_shared<Page>()).get() : nullptr;
    if (!make) return it->second.get();
    // Only this thread creates snapshots. Each stays in its job through
    // delivery of the result, so shared pages must be copied before edits.
    if (it->second.use_count() > 1) it->second = std::make_shared<Page>(*it->second);
    return it->second.get();
}

Ledger::Impl::Sheet Ledger::Impl::hand(Held& h, uint64_t job) {
    h.changed = false;
    h.job = job;
    const uint32_t number = next++;
    numbers[h.region.pos] = number;
    return {h.region, number};
}

Ledger::Ledger(fs::path worlds, Table table, std::vector<fs::path> heads) : impl_(std::make_unique<Impl>()) {
    Impl& m = *impl_;
    (void)table.text(); // Throws when the name of the folder is none.
    m.folder = worlds / table.folder;
    m.name = table.folder;
    m.origin = table.origin;
    m.heads = std::move(heads);
    for (const Table::Entry& e : table.regions) {
        m.numbers[e.region] = e.number;
        m.next = std::max(m.next, e.number + 1);
    }
    std::error_code none;
    for (fs::directory_iterator it(m.folder, none), end; !none && it != end; it.increment(none))
        if (const auto number = numberIn(pathText(it->path().filename()))) m.next = std::max(m.next, *number + 1);
    m.thread = std::thread([&m] { m.work(); });
}

Ledger::~Ledger() {
    {
        const std::lock_guard guard(impl_->lock);
        impl_->stopping = true;
    }
    impl_->wake.notify_one();
    impl_->thread.join();
}

const Record* Ledger::find(const Key& key) {
    const Page* page = impl_->page(key.at.chunk, false);
    if (!page) return nullptr;
    const auto it = page->find(key);
    return it == page->end() ? nullptr : &it->second;
}

void Ledger::each(world::ChunkPos chunk, int32_t kind, const std::function<void(const Key&, const Record&)>& visit) {
    if (const Page* page = impl_->page(chunk, false))
        for (const auto& [key, record] : *page)
            if (key.kind == kind) visit(key, record);
}

void Ledger::put(const Key& key, std::string data, int64_t time) {
    if (key.at.x < 0 || key.at.x >= world::ChunkSize || key.at.z < 0 || key.at.z >= world::ChunkSize)
        throw std::invalid_argument("A key outside its chunk");
    // As it was already: nothing happened.
    if (const Record* now = find(key); now && now->data == data) return;
    impl_->page(key.at.chunk, true)->insert_or_assign(key, Record{time, std::move(data)});
    impl_->held.at(RegionPos::of(key.at.chunk)).changed = true;
}

void Ledger::erase(const Key& key) {
    if (!find(key)) return;
    Page* page = impl_->page(key.at.chunk, true);
    page->erase(key);
    Impl::Held& h = impl_->held.at(RegionPos::of(key.at.chunk));
    if (page->empty()) {
        h.region.pages.erase(chunkIn(key.at.chunk));
    }
    h.changed = true;
}

bool Ledger::ready(world::ChunkPos chunk) const {
    const RegionPos r = RegionPos::of(chunk);
    return impl_->held.contains(r) || !impl_->numbers.contains(r);
}

void Ledger::Impl::prefetch(RegionPos r) {
    if (const auto it = held.find(r); it != held.end()) {
        it->second.leaving = false;
        return;
    }
    const auto file = numbers.find(r);
    if (file == numbers.end() || !asked.insert(r).second) return;
    Job job;
    job.read = r;
    job.number = file->second;
    send(std::move(job), true);
}

void Ledger::prefetch(world::ChunkPos chunk) { impl_->prefetch(RegionPos::of(chunk)); }

void Ledger::follow(world::ChunkPos chunk) {
    Impl& m = *impl_;
    m.collect();
    if (m.middle == chunk) return;
    m.middle = chunk;
    const RegionPos here = RegionPos::of(chunk);
    for (int32_t z = here.z - 1; z <= here.z + 1; ++z)
        for (int32_t x = here.x - 1; x <= here.x + 1; ++x) {
            const RegionPos r{x, z};
            if (chunksTo(r, chunk) > Near) continue;
            m.prefetch(r);
        }
    Impl::Job job;
    for (auto it = m.held.begin(); it != m.held.end();) {
        Impl::Held& h = it->second;
        if (chunksTo(it->first, chunk) <= Far) {
            ++it;
        } else if (h.changed) {
            if (job.sheets.empty()) job.id = ++m.jobs;
            job.sheets.push_back(m.hand(h, job.id));
            h.leaving = true;
            ++it;
        } else if (h.job > m.done) {
            h.leaving = true; // Its file is on the way.
            ++it;
        } else {
            it = m.held.erase(it);
        }
    }
    if (!job.sheets.empty()) m.send(std::move(job));
}

uint64_t Ledger::save(const fs::path& head, const std::function<std::string(const Table&)>& compose) {
    Impl& m = *impl_;
    m.collect();
    // Compose against a candidate file list. A failed compose or enqueue
    // must leave both the dirty pages and the last file numbers intact.
    Impl::Job job;
    job.id = m.jobs + 1;
    auto numbers = m.numbers;
    auto next = m.next;
    for (const auto& [r, h] : m.held) {
        if (!h.changed) continue;
        if (h.region.pages.empty()) {
            // All as generated again: no file.
            numbers.erase(r);
        } else {
            numbers[r] = next;
            job.sheets.push_back({h.region, next++});
        }
    }
    Table table;
    table.origin = m.origin;
    table.folder = m.name;
    table.regions.reserve(numbers.size());
    for (const auto& [r, number] : numbers) {
        table.regions.push_back({r, number});
        job.needs.insert(number);
    }
    job.head = head;
    job.text = compose(table);
    m.send(std::move(job));
    ++m.jobs;
    ++m.saves;
    m.numbers.swap(numbers);
    m.next = next;
    for (auto& [r, h] : m.held) {
        if (!h.changed) continue;
        h.changed = false;
        if (!h.region.pages.empty()) h.job = m.jobs;
    }
    return m.jobs;
}

bool Ledger::saving() const { return impl_->saves > 0; }

void Ledger::finish() {
    Impl& m = *impl_;
    while (true) {
        m.collect();
        if (!m.pending() && m.asked.empty()) return;
        std::unique_lock guard(m.lock);
        m.ready.wait(guard, [&] { return !m.results.empty(); });
    }
}

std::vector<Notice> Ledger::notices() {
    impl_->collect();
    return std::exchange(impl_->told, {});
}

Ledger::Costs Ledger::costs() const {
    Costs c = impl_->cost;
    c.regions = impl_->held.size();
    for (const auto& [r, h] : impl_->held)
        for (const auto& [index, page] : h.region.pages) c.records += page->size();
    return c;
}

const Origin& Ledger::origin() const { return impl_->origin; }

} // namespace be::ledger
