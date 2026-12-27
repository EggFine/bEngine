#include "Core/Deterministic.hpp"
#include "Core/File.hpp"
#include "Modules/Ledger/Ledger.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace {
using namespace be::ledger;
namespace fs = std::filesystem;
namespace world = be::world;
using Clock = std::chrono::steady_clock;

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

double since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

constexpr Origin Home{20261222, 23, 32};
Table fresh(const char* folder = "world") {
    Table t;
    t.origin = Home;
    t.folder = folder;
    return t;
}
// The rest of a head is the game's own business.
std::function<std::string(const Table&)> with(std::string text) {
    return [text](const Table& t) { return text + '\n' + t.text(); };
}
Table tableOf(const fs::path& head) {
    const auto t = Table::find(be::readFile(head, 1 << 24));
    check(t.has_value(), "No table in a head");
    return *t;
}
Key at(int64_t gx, int64_t gz, int32_t kind = 1, int32_t a = 0, int32_t b = 0, int32_t c = 0) {
    return {world::WorldPos::at(gx, gz), kind, a, b, c};
}
// Says how it went, and that nothing else did.
Notice only(Ledger& book) {
    book.finish();
    auto told = book.notices();
    check(told.size() == 1, "Expected one notice");
    return told.front();
}
std::vector<fs::path> files(const fs::path& folder) {
    std::vector<fs::path> out;
    for (const auto& e : fs::directory_iterator(folder)) out.push_back(e.path());
    std::ranges::sort(out);
    return out;
}

void roundTrip(const fs::path& dir) {
    const fs::path head = dir / "slot.sav";
    const std::string odd("bytes \0 \n LEDGER \xff", 17);
    {
        Ledger book(dir, fresh(), {head});
        check(!book.find(at(5, 5)) && book.ready({0, 0}), "A new world has changes");
        book.put(at(5, 5, 1, 2, 3, 4), "cupboard", 100);
        book.put(at(5, 5, 2, 2, 3, 4), odd, 101);
        book.put(at(-5, -5), "", 102);
        book.put(at(640 * 16 * 40, 0), "far", 103);
        book.put(at(7, 7), "gone again", 104);
        book.erase(at(7, 7));
        book.save(head, with("PLAYER"));
        const Notice n = only(book);
        check(n.kind == Notice::Kind::Saved && n.file == head && !book.saving(), "Saved");
    }
    const Table t = tableOf(head);
    check(t.origin == Home && t.regions.size() == 3, "One file for each region that changed");
    Ledger book(dir, t, {head});
    check(!book.ready({0, 0}) && book.ready({500, 500}), "Ready before it was read");
    const Record* r = book.find(at(5, 5, 1, 2, 3, 4));
    check(r && r->data == "cupboard" && r->time == 100, "Read back");
    r = book.find(at(5, 5, 2, 2, 3, 4));
    check(r && r->data == odd, "Any bytes read back");
    r = book.find(at(-5, -5));
    check(r && r->data.empty() && r->time == 102, "An empty record is not none");
    check(!book.find(at(7, 7)) && !book.find(at(5, 5, 1, 2, 3, 5)), "Something out of nothing");
    check(book.ready({0, 0}) && book.costs().waits == 2, "Read on the spot");
    book.prefetch({16 * 40, 0});
    book.prefetch({16 * 40, 0});
    book.finish();
    check(book.ready({16 * 40, 0}) && book.find(at(640 * 16 * 40, 0))->data == "far" && book.costs().waits == 2,
          "Explicit prefetch did not collect a distant region");

    // The same again is no change: the time stays, and no file is written.
    book.put(at(5, 5, 1, 2, 3, 4), "cupboard", 900);
    check(book.find(at(5, 5, 1, 2, 3, 4))->time == 100, "Changed to the same");
    const auto before = files(dir / "world");
    book.save(head, with("PLAYER moved"));
    only(book);
    check(files(dir / "world") == before && tableOf(head) == t, "Saving again wrote the world again");
    check(be::readFile(head, 1 << 20).starts_with("PLAYER moved"), "The head was not replaced");

    // In the order of the keys, whatever the order they came in.
    for (int k : {3, 1, 2}) book.put(at(9, 9, 5, k), std::to_string(k), 7);
    std::string seen;
    book.each({0, 0}, 5, [&](const Key& key, const Record& rec) { seen += std::to_string(key.a) + rec.data; });
    check(seen == "112233", "Visited in order");

    // All of a region undone: its file goes.
    book.erase(at(-5, -5));
    book.save(head, with("PLAYER"));
    only(book);
    check(tableOf(head).regions.size() == 2 && files(dir / "world").size() == 2, "Files nobody needs");
}

void damage(const fs::path& dir) {
    const fs::path head = dir / "slot.sav";
    {
        Ledger book(dir, fresh(), {head});
        book.put(at(0, 0), "here", 1);
        book.put(at(640 * 16, 0), "next door", 1);
        book.save(head, with(""));
        book.finish();
    }
    const Table t = tableOf(head);
    const fs::path file = files(dir / "world").front();
    const std::string good = be::readFile(file, 1 << 20);
    const auto put = [&](const std::string& bytes) {
        std::ofstream(file, std::ios::binary | std::ios::trunc).write(bytes.data(), std::streamsize(bytes.size()));
    };
    // Cut off anywhere, or with any byte altered, it is never taken for good.
    for (size_t k = 0; k < good.size(); ++k) {
        std::string bad = good;
        bad[k] = char(bad[k] ^ 0x10);
        for (const std::string& bytes : {bad, good.substr(0, k), good + bad[k]}) {
            if (k % 7 && bytes.size() != k) continue;
            put(bytes);
            Ledger book(dir, t, {head});
            check(!book.find(at(0, 0)), "Damaged region accepted");
            const auto told = book.notices();
            check(told.size() == 1 && told[0].kind == Notice::Kind::Damaged && told[0].file == file && told[0].region == RegionPos{0, 0} &&
                      !told[0].reason.empty(), "Nobody was told of the damage");
            check(book.find(at(640 * 16, 0)) != nullptr, "The neighbour was lost too");
        }
        if (k > 60) k += 6;
    }
    // Playing on writes a new file beside it. The damaged one is left alone.
    const std::string torn = good.substr(0, good.size() / 2);
    put(torn);
    {
        Ledger book(dir, t, {head});
        book.put(at(1, 1), "new", 2);
        book.save(head, with(""));
        book.finish();
        const auto told = book.notices();
        check(told.size() == 2 && told[1].kind == Notice::Kind::Saved, "Playing on after damage");
    }
    check(be::readFile(file, 1 << 20) == torn && files(dir / "world").size() == 3, "The damaged file was not kept");
    {
        Ledger book(dir, tableOf(head), {head});
        check(book.find(at(1, 1)) && !book.find(at(0, 0)) && book.find(at(640 * 16, 0)) && book.notices().empty(), "After the damage");
    }
    // A region of another world, or of another version of the generators.
    put(good);
    Table other = t;
    ++other.origin.building;
    Ledger book(dir, other, {head});
    check(!book.find(at(0, 0)) && book.notices().front().reason == "belongs to another world", "Another version's region accepted");
    fs::remove(file);
    Ledger without(dir, t, {head});
    without.follow({0, 0});
    without.finish();
    check(without.ready({0, 0}) && !without.find(at(0, 0)) && without.notices().size() == 1, "A lost file");
}

// Two saves of one world, played on from both.
void shared(const fs::path& dir) {
    const fs::path a = dir / "a.sav", b = dir / "b.sav";
    const auto read = [&](const fs::path& head, int k) {
        Ledger book(dir, tableOf(head), {a, b});
        const Record* r = book.find(at(0, 0, 1, k));
        return r ? r->data : std::string("-");
    };
    {
        Ledger book(dir, fresh(), {a, b});
        book.put(at(0, 0, 1, 1), "early", 1);
        book.save(a, with(""));
        book.put(at(0, 0, 1, 2), "later", 2);
        book.save(b, with(""));
        for (int k = 0; k < 5; ++k) book.put(at(0, 0, 1, 1), std::to_string(k), 3), book.save(b, with(""));
        book.finish();
    }
    check(read(a, 1) == "early" && read(a, 2) == "-" && read(b, 1) == "4" && read(b, 2) == "later", "Two saves of one world");
    check(files(dir / "world").size() == 2, "Files of saves that are gone");
    {
        Ledger book(dir, tableOf(a), {a, b});
        book.put(at(0, 0, 1, 1), "another way", 4);
        book.save(a, with(""));
        book.finish();
    }
    check(read(a, 1) == "another way" && read(b, 1) == "4", "Played on from the earlier one");
    // A head that cannot be understood may still name files.
    std::string text = be::readFile(b, 1 << 20);
    text.back() = 'x';
    be::writeFileReplacing(b, text);
    const auto before = files(dir / "world");
    {
        Ledger book(dir, tableOf(a), {a, b});
        book.put(at(0, 0, 1, 1), "once more", 5);
        book.save(a, with(""));
        book.finish();
    }
    for (const fs::path& f : before) check(fs::exists(f), "Deleted what a damaged head may need");
}

void retry(const fs::path& dir) {
    const fs::path head = dir / "slot.sav";
    Ledger book(dir, fresh(), {head});
    book.put(at(0,0), "first", 1);
    book.put(at(16000,0), "erase", 1);
    book.save(head, with("first"));
    only(book);
    book.put(at(0,0), "second", 2);
    book.erase(at(16000,0));
    bool threw = false;
    try {
        book.save(head, [](const Table&) -> std::string { throw std::runtime_error("no head"); });
    } catch (const std::runtime_error&) { threw = true; }
    check(threw && !book.saving() && book.notices().empty(), "A rejected head started a job");
    check(tableOf(head).regions.size() == 2, "A rejected head replaced the last save");
    const auto id = book.save(head, with("retry"));
    const auto saved = only(book);
    check(id && saved.kind == Notice::Kind::Saved && saved.request == id, "Wrong retry notice");
    Ledger again(dir, tableOf(head), {head});
    const auto* r = again.find(at(0,0));
    check(r && r->data == "second" && !again.find(at(16000,0)), "Retry lost changes");

    // A region write can fail before the head is touched.
    const auto blocked = dir / "blocked";
    std::ofstream(blocked) << "file in place of directory";
    Ledger other(dir, fresh("blocked"), {head});
    other.put(at(0,0), "third", 3);
    const auto failed = other.save(head, with("failed"));
    const auto n = only(other);
    check(n.kind == Notice::Kind::Failed && n.request == failed && n.file != head, "Unidentified region failure");
    check(tableOf(head).folder == "world", "Failed region replaced the head");
    fs::remove(blocked);
    const auto last = other.save(head, with("ok"));
    const auto ok = only(other);
    check(last != failed && ok.kind == Notice::Kind::Saved && ok.request == last, "Wrong notice after a failed region");
    Ledger finalRead(dir, tableOf(head), {head});
    const auto* value = finalRead.find(at(0,0));
    check(value && value->data == "third", "No record after a failed region");
}

// Ten thousand changes, as a long game leaves them.
void large(const fs::path& dir) {
    const fs::path head = dir / "slot.sav";
    constexpr int Count = 10000;
    be::det::Rng rng(11);
    std::vector<Key> keys;
    for (int k = 0; k < Count; ++k)
        keys.push_back(at(rng.range(-20480, 20479), rng.range(-20480, 20479), 1, rng.range(0, 8), rng.range(0, 40), k));
    const std::string cupboard = "6 soda 2 0 bread 1 0 - - battery 4 0 -";
    Ledger book(dir, fresh(), {head});
    auto start = Clock::now();
    for (const Key& key : keys) book.put(key, cupboard, 1000);
    const double put = since(start);
    start = Clock::now();
    book.save(head, with(""));
    const double handed = since(start);
    book.finish();
    const double written = since(start);
    size_t bytes = 0;
    for (const fs::path& f : files(dir / "world")) bytes += size_t(fs::file_size(f));
    const size_t regions = files(dir / "world").size();

    // More changes while all of it is being written. Those after the last save are lost.
    constexpr int LastSave = 150;
    double busy = 0;
    for (int k = 0; k < 200; ++k) {
        start = Clock::now();
        book.put(keys[size_t(k)], "0 " + std::to_string(k), 2000);
        if (k % 50 == 0) book.save(head, with(""));
        busy = std::max(busy, since(start));
    }
    book.finish();

    Ledger again(dir, tableOf(head), {head});
    start = Clock::now();
    for (int32_t z = -2; z < 2; ++z)
        for (int32_t x = -2; x < 2; ++x) (void)again.find(at(int64_t(x) * 10240, int64_t(z) * 10240));
    const double read = since(start);
    start = Clock::now();
    int right = 0;
    for (int k = 0; k < Count; ++k) {
        const Record* r = again.find(keys[size_t(k)]);
        right += r && r->data == (k <= LastSave ? "0 " + std::to_string(k) : cupboard);
    }
    const double asked = since(start);
    if (right != Count) std::fprintf(stderr, "%d of %d are as they were saved\n", right, Count);
    check(right == Count, "Ten thousand changes read back");
    std::printf("%d changes: made in %.2f ms, handed over in %.3f ms, on disk after %.1f ms (%zu files, %zu KiB)\n", Count, put, handed, written,
                regions, bytes / 1024);
    std::printf("  read in %.2f ms (slowest region %.2f), all asked for in %.2f ms, slowest change or save while writing %.3f ms\n", read,
                again.costs().waitWorst, asked, busy);
}

// The game is cut off at any moment. Each save writes its number to six
// regions and the head, so half a save shows.
constexpr int Parts = 6;
Key part(int k) { return at(int64_t(k) * 640 * 16 + 5, 5, 1, k); }
[[noreturn]] void cutOff(const fs::path& dir, int milliseconds) {
    const fs::path head = dir / "slot.sav";
    Ledger book(dir, fs::exists(head) ? tableOf(head) : fresh(), {head});
    std::thread([milliseconds] {
        std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
        std::_Exit(3);
    }).detach();
    const Record* last = book.find(part(0));
    for (int k = last ? std::stoi(last->data) + 1 : 1;; ++k) {
        for (int p = 0; p < Parts; ++p) book.put(part(p), std::to_string(k) + ' ' + std::string(3000, 'x'), k);
        book.save(head, with(std::to_string(k)));
        if (k % 3 == 0) book.finish();
    }
}
void cuts(const fs::path& dir, const std::string& program) {
    const fs::path head = dir / "slot.sav";
    int reached = 0, moved = 0;
    for (int run = 0; run < 6; ++run) {
#ifdef _WIN32
        const std::string command = "\"\"" + program + "\" --cut \"" + be::pathText(dir) + "\" " + std::to_string(30 + run * 31) + "\"";
        check(std::system(command.c_str()) == 3, "The other program ended some other way");
#else
        std::string path = program, arg = "--cut", folder = be::pathText(dir), delay = std::to_string(30 + run * 31);
        char* argv[] = {path.data(), arg.data(), folder.data(), delay.data(), nullptr};
        pid_t child{};
        check(posix_spawn(&child, path.c_str(), nullptr, nullptr, argv, environ) == 0, "Cannot start cut test");
        int status{};
        check(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 3, "Unexpected exit");
#endif
        if (!fs::exists(head)) continue;
        const std::string text = be::readFile(head, 1 << 24);
        const int number = std::stoi(text);
        check(number >= reached, "Went back to an older save");
        moved += number > reached;
        reached = number;
        Ledger book(dir, tableOf(head), {head});
        for (int p = 0; p < Parts; ++p) {
            const Record* r = book.find(part(p));
            check(r && std::stoi(r->data) == number, "Half a save");
        }
        check(book.notices().empty(), "Damage after being cut off");
    }
    check(moved > 1, "Hardly ever got to save");
    std::printf("Cut off 6 times in the middle of saving: %d saves, always whole\n", reached);
}
} // namespace

int main(int count, char** words) {
    try {
        if (count == 4 && std::string_view(words[1]) == "--cut") cutOff(be::fromUtf8(words[2]), std::atoi(words[3]));
        const fs::path dir = fs::temp_directory_path() / ("bEngineLedger-" + std::to_string(Clock::now().time_since_epoch().count()));
        const auto in = [&](const char* name) {
            fs::create_directories(dir / name);
            return dir / name;
        };
        roundTrip(in("round"));
        retry(in("retry"));
        damage(in("damage"));
        shared(in("shared"));
        large(in("large"));
        cuts(in("cuts"), be::pathText(fs::absolute(be::fromUtf8(words[0]))));
        fs::remove_all(dir);
        std::puts("Ledger tests passed.");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Ledger: %s\n", e.what());
        return 1;
    }
}
