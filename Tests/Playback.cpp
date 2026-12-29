#include "Animation/Timeline.hpp"
#include "Core/Replay.hpp"
#include "Network/Channel.hpp"
#include "UI/Controls.hpp"
#include <thread>
#include <stdexcept>
#include <iostream>

#define CHECK(x)                                                                                                 \
    do {                                                                                                         \
        if (!(x)) throw std::runtime_error(#x);                                                                  \
    } while (false)
using namespace std::chrono_literals;

int main() try {
    using namespace be::animation;
    Timeline seq;
    seq.tween(1, 0, 10, 1, Ease::Smooth)
        .cue(3)
        .parallel(Timeline{}.tween(2, 1, 0, 2).at(.5f, 2))
        .waitForInput()
        .then(Timeline{}.cue(4).wait(1));
    Player p;
    p.play(seq);
    p.speed(2);
    p.pause();
    p.advance(9);
    CHECK(p.time() == 0);
    p.resume();
    p.advance(.25f);
    CHECK(p.value(1) == 5 && p.value(2) == .75f);
    p.advance(2);
    CHECK(p.waiting() && p.time() == 2);
    const auto events = p.events.drain();
    CHECK(events.size() == 2 && events[0].payload.id == 2 && events[1].payload.id == 3);
    p.resume();
    p.advance(.5f);
    CHECK(p.done() && p.events.drain().front().payload.id == 4);
    p.seek(1);
    p.advance(1);
    CHECK(p.events.empty() && p.waiting());
    p.skip();
    CHECK(p.done() && p.events.empty());
    be::Replay tape;
    for (int i = 0; i < 99; ++i) CHECK(tape.append("frame" + std::to_string(i) + "tail", {uint32_t(i), 50}));
    auto bytes = tape.encode();
    auto copy = be::Replay::decode(bytes);
    CHECK(copy && copy->frame(71) == "frame71tail" && copy->mark(3).kind == 3 && copy->latest() == tape.latest());
    CHECK(!be::Replay::decode(bytes + "x") && !be::Replay::decode(bytes.substr(0, 25)));
    CHECK(!be::patched("a", be::difference("prefix", "prefix longer"), 64));
    be::Replay varied;
    std::vector<std::string> expected;
    for (int i = 0; i < 97; ++i) {
        auto state = std::string(2048, '\0') + std::string((i % 8) * 32, char(i)) + "tail";
        state[511] = char(i);
        expected.push_back(state);
        CHECK(varied.append(state, {}));
    }
    auto restored = be::Replay::decode(varied.encode());
    CHECK(restored && restored->encode() == varied.encode());
    for (size_t i = expected.size(); i-- > 0;) CHECK(restored->frame(i) == expected[i]);
    be::ui::Controls<int> controls;
    controls.add(0, 0, 40, 40, 1);
    controls.add(0, 0, 20, 20, 3);
    CHECK(controls.hit(5, 5) == 3 && controls.hit(20, 20) == 1);
    controls.move(-1);
    CHECK(controls.focus() == 3);
    controls.begin();
    CHECK(!controls.focus());
    be::net::Channel listener, client;
    be::net::Beacon room, browser;
    // The OS chooses a free TCP port, but the same UDP number may already
    // be in use. Reserve both before starting either end of the test.
    bool bound = false;
    for (int attempt = 0; attempt < 8 && !bound; ++attempt) {
        CHECK(listener.listen(0, 4, true));
        bound = browser.listen(listener.port());
        if (!bound) listener.close();
    }
    CHECK(bound);
    CHECK(!room.announce(listener.port(), std::string(513, 'x'), true));
    CHECK(room.announce(listener.port(), "loopback", true));
    std::optional<be::net::Announcement> announcement;
    for (int i = 0; i < 200 && !announcement; ++i) {
        announcement = browser.receive();
        std::this_thread::sleep_for(2ms);
    }
    CHECK(announcement && announcement->address == "127.0.0.1" && announcement->message == "loopback");
    CHECK(client.connect("127.0.0.1", listener.port()));
    std::unique_ptr<be::net::Channel> remote;
    client.send(bytes);
    client.send("two");
    for (int i = 0; i < 200; ++i) {
        client.poll(1048576, 2s);
        if (!remote) remote = listener.accept();
        if (remote) {
            remote->poll(1048576, 2s);
            if (auto message = remote->receive()) {
                CHECK(*message == bytes);
                break;
            }
        }
        std::this_thread::sleep_for(2ms);
    }
    CHECK(remote);
    std::optional<std::string> msg;
    for (int i = 0; i < 200 && !msg; ++i) {
        remote->poll(1024, 2s);
        msg = remote->receive();
        std::this_thread::sleep_for(1ms);
    }
    CHECK(msg == "two");
    auto frame = [](int i) { return std::to_string(i) + std::string(32, '\0') + char(i % 127); };
    int received = 0;
    for (int batch = 1; batch <= 4; ++batch) {
        for (int i = 0; i < 512; ++i) client.send(frame((batch - 1) * 512 + i));
        // Leave some unread frames in the queue for the following append.
        const int target = batch * 512 - (batch == 4 ? 0 : 80);
        for (int i = 0; i < 500 && received < target; ++i) {
            client.flush();
            remote->poll(65536, 5s);
            while (received < target) {
                auto packet = remote->receive();
                if (!packet) break;
                CHECK(*packet == frame(received));
                ++received;
            }
            if (received < target) std::this_thread::sleep_for(1ms);
        }
        CHECK(received == target && !remote->closed());
    }
    client.send("oversized");
    client.flush();
    for (int i = 0; i < 100 && !remote->closed(); ++i) {
        remote->poll(4, 2s);
        (void)remote->receive();
        std::this_thread::sleep_for(1ms);
    }
    CHECK(remote->closed());
    std::cout << "Timeline, events, replay, UI and transport passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
