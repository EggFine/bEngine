#include "Audio/Impact.hpp"
#include "Audio/Mixer.hpp"
#include "Audio/Music.hpp"
#include "Audio/Shot.hpp"
#include "Audio/Reverb.hpp"
#include <array>
#include "Audio/Voice.hpp"
#include "Audio/Weather.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <new>
#include <numbers>
#include <stdexcept>
#include <thread>

// Nobody listens to these: the mixer renders into an array without a device,
// and the tests measure levels, delays and spectra in it.
using namespace be::audio;

namespace {
std::atomic<int> allocations{};
}
void* operator new(size_t n) {
    allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

namespace {

// A quarter of a second of a 500 Hz tone in Ogg Vorbis, mono, 48 kHz.
constexpr const char* Tone =
    "T2dnUwACAAAAAAAAAACP1r8OAAAAAEl1zhsBHgF2b3JiaXMAAAAAAYC7AAAAAAAAgDgBAAAAAAC4AU9nZ1MAAAAAAAAAAAAAj9a/DgEAAAAA"
    "VGB+DjD///////////////+BA3ZvcmJpcwYAAABmZm1wZWcBAAAAFgAAAGVuY29kZXI9TGF2YyBsaWJ2b3JiaXMBBXZvcmJpcyJCQ1YBAEAA"
    "ACRzGCpGpXMWhBAaQlAZ4xxCzmvsGUJMEYIcMkxbyyVzkCGkoEKIWyiB0JBVAABAAACHQXgUhIpBCCGEJT1YkoMnPQghhIg5eBSEaUEIIYQQ"
    "QgghhBBCCCGERTlokoMnQQgdhOMwOAyD5Tj4HIRFOVgQgydB6CCED0K4moOsOQghhCQ1SFCDBjnoHITCLCiKgsQwuBaEBDUojILkMMjUgwtC"
    "iJqDSTX4GoRnQXgWhGlBCCGEJEFIkIMGQcgYhEZBWJKDBjm4FITLQagahCo5CB+EIDRkFQCQAACgoiiKoigKEBqyCgDIAAAQQFEUx3EcyZEc"
    "ybEcCwgNWQUAAAEACAAAoEiKpEiO5EiSJFmSJVmSJVmS5omqLMuyLMuyLMsyEBqyCgBIAABQUQxFcRQHCA1ZBQBkAAAIoDiKpViKpWiK54iO"
    "CISGrAIAgAAABAAAEDRDUzxHlETPVFXXtm3btm3btm3btm3btm1blmUZCA1ZBQBAAAAQ0mlmqQaIMAMZBkJDVgEACAAAgBGKMMSA0JBVAABA"
    "AACAGEoOogmtOd+c46BZDppKsTkdnEi1eZKbirk555xzzsnmnDHOOeecopxZDJoJrTnnnMSgWQqaCa0555wnsXnQmiqtOeeccc7pYJwRxjnn"
    "nCateZCajbU555wFrWmOmkuxOeecSLl5UptLtTnnnHPOOeecc84555zqxekcnBPOOeecqL25lpvQxTnnnE/G6d6cEM4555xzzjnnnHPOOeec"
    "IDRkFQAABABAEIaNYdwpCNLnaCBGEWIaMulB9+gwCRqDnELq0ehopJQ6CCWVcVJKJwgNWQUAAAIAQAghhRRSSCGFFFJIIYUUYoghhhhyyimn"
    "oIJKKqmooowyyyyzzDLLLLPMOuyssw47DDHEEEMrrcRSU2011lhr7jnnmoO0VlprrbVSSimllFIKQkNWAQAgAAAEQgYZZJBRSCGFFGKIKaec"
    "cgoqqIDQkFUAACAAgAAAAABP8hzRER3RER3RER3RER3R8RzPESVREiVREi3TMjXTU0VVdWXXlnVZt31b2IVd933d933d+HVhWJZlWZZlWZZl"
    "WZZlWZZlWZYgNGQVAAACAAAghBBCSCGFFFJIKcYYc8w56CSUEAgNWQUAAAIACAAAAHAUR3EcyZEcSbIkS9IkzdIsT/M0TxM9URRF0zRV0RVd"
    "UTdtUTZl0zVdUzZdVVZtV5ZtW7Z125dl2/d93/d93/d93/d93/d9XQdCQ1YBABIAADqSIymSIimS4ziOJElAaMgqAEAGAEAAAIriKI7jOJIk"
    "SZIlaZJneZaomZrpmZ4qqkBoyCoAABAAQAAAAAAAAIqmeIqpeIqoeI7oiJJomZaoqZoryqbsuq7ruq7ruq7ruq7ruq7ruq7ruq7ruq7ruq7r"
    "uq7ruq7ruq4LhIasAgAkAAB0JEdyJEdSJEVSJEdygNCQVQCADACAAAAcwzEkRXIsy9I0T/M0TxM90RM901NFV3SB0JBVAAAgAIAAAAAAAAAM"
    "ybAUy9EcTRIl1VItVVMt1VJF1VNVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVN0zRNEwgNWQkAAAEA0FpzzK2XjkHorJfIKKSg"
    "10455qTXzCiCnOcQMWOYx1IxQwzGlkGElAVCQ1YEAFEAAIAxyDHEHHLOSeokRc45Kh2lxjlHqaPUUUqxplo7SqW2VGvjnKPUUcoopVpLqx2l"
    "VGuqsQAAgAAHAIAAC6HQkBUBQBQAAIEMUgophZRizinnkFLKOeYcYoo5p5xjzjkonZTKOSedkxIppZxjzinnnJTOSeack9JJKAAAIMABACDA"
    "Qig0ZEUAECcA4HAcTZM0TRQlTRNFTxRd1xNF1ZU0zTQ1UVRVTRRN1VRVWRZNVZYlTTNNTRRVUxNFVRVVU5ZNVbVlzzRt2VRV3RZV1bZlW/Z9"
    "V5Z13TNN2RZV1bZNVbV1V5Z1XbZt3Zc0zTQ1UVRVTRRV11RV2zZV1bY1UXRdUVVlWVRVWXZdWddVV9Z9TRRV1VNN2RVVVZZV2dVlVZZ1X3RV"
    "3VZd2ddVWdZ929aFX9Z9wqiqum7Krq6rsqz7si77uu3rlEnTTFMTRVXVRFFVTVe1bVN1bVsTRdcVVdWWRVN1ZVWWfV91ZdnXRNF1RVWVZVFV"
    "ZVmVZV13ZVe3RVXVbVV2fd90XV2XdV1YZlv3hdN1dV2VZd9XZVn3ZV3H1nXf90zTtk3X1XXTVXXf1nXlmW3b+EVV1XVVloVflWXf14XheW7d"
    "F55RVXXdlF1fV2VZF25fN9q+bjyvbWPbPrKvIwxHvrAsXds2ur5NmHXd6BtD4TeGNNO0bdNVdd10XV+Xdd1o67pQVFVdV2XZ91VX9n1b94Xh"
    "9n3fGFXX91VZFobVlp1h932l7guVVbaF39Z155htXVh+4+j8vjJ0dVto67qxzL6uPLtxdIY+AgAABhwAAAJMKAOFhqwIAOIEABiEnENMQYgU"
    "gxBCSCmEkFLEGITMOSkZc1JCKamFUlKLGIOQOSYlc05KKKGlUEpLoYTWQimxhVJabK3VmlqLNYTSWiiltVBKi6mlGltrNUaMQcick5I5J6WU"
    "0loopbXMOSqdg5Q6CCmllFosKcVYOSclg45KByGlkkpMJaUYQyqxlZRiLCnF2FpsucWYcyilxZJKbCWlWFtMObYYc44Yg5A5JyVzTkoopbVS"
    "UmuVc1I6CCllDkoqKcVYSkoxc05KByGlDkJKJaUYU0qxhVJiKynVWEpqscWYc0sx1lBSiyWlGEtKMbYYc26x5dZBaC2kEmMoJcYWY66ttRpD"
    "KbGVlGIsKdUWY629xZhzKCXGkkqNJaVYW425xhhzTrHlmlqsucXYa2259Zpz0Km1WlNMubYYc465BVlz7r2D0FoopcVQSoyttVpbjDmHUmIr"
    "KdVYSoq1xZhza7H2UEqMJaVYS0o1thhrjjX2mlqrtcWYa2qx5ppz7zHm2FNrNbcYa06x5Vpz7r3m1mMBAAADDgAAASaUgUJDVgIAUQAABCFK"
    "MQahQYgx56Q0CDHmnJSKMecgpFIx5hyEUjLnIJSSUuYchFJSCqWkklJroZRSUmqtAACAAgcAgAAbNCUWByg0ZCUAkAoAYHAcy/I8UTRV2XYs"
    "yfNE0TRV1bYdy/I8UTRNVbVty/NE0TRV1XV13fI8UTRVVXVdXfdEUTVV1XVlWfc9UTRVVXVdWfZ901RV1XVlWbaFXzRVV3VdWZZl31hd1XVl"
    "WbZ1WxhW1XVdWZZtWzeGW9d13feFYTk6t27ruu/7wvE7xwAA8AQHAKACG1ZHOCkaCyw0ZCUAkAEAQBiDkEFIIYMQUkghpRBSSgkAABhwAAAI"
    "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";

constexpr float Pi = std::numbers::pi_v<float>;
constexpr int Rate = Mixer::Rate;
int failures = 0;
void check(bool ok, const char* what) {
    if (ok) return;
    ++failures;
    std::printf("FAILED: %s\n", what);
}
bool throws(const std::function<void()>& f) {
    try {
        f();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

struct Heard {
    std::vector<float> left, right;
};
Heard listen(Mixer& m, float seconds, int piece = 480) {
    Heard h;
    std::vector<float> buffer(size_t(piece) * 2);
    for (int todo = int(seconds * Rate); todo > 0; todo -= piece) {
        m.feed();
        const int n = std::min(todo, piece);
        m.render(buffer.data(), n);
        for (int i = 0; i < n; ++i) {
            h.left.push_back(buffer[size_t(2 * i)]);
            h.right.push_back(buffer[size_t(2 * i + 1)]);
        }
    }
    return h;
}
Clip tone(float hz, float seconds, float level = .5f) {
    Clip c;
    for (int i = 0; i < int(seconds * Rate); ++i)
        c.samples.push_back(int16_t(std::lround(32767 * level * std::sin(2 * Pi * hz * float(i) / Rate))));
    return c;
}
Clip noise(float seconds, float level = .3f) {
    Clip c;
    uint32_t r = 1;
    for (int i = 0; i < int(seconds * Rate); ++i) {
        r ^= r << 13, r ^= r >> 17, r ^= r << 5;
        c.samples.push_back(int16_t(level * float(int32_t(r)) / 65536));
    }
    return c;
}
float rms(const std::vector<float>& x, float from = 0, float to = 1e9f) {
    double sum = 0;
    const size_t a = size_t(from * Rate), b = std::min(x.size(), size_t(std::min(to, 1e4f) * Rate));
    for (size_t i = a; i < b; ++i) sum += double(x[i]) * x[i];
    return float(std::sqrt(sum / double(std::max<size_t>(1, b - a))));
}
float db(float ratio) { return 20 * std::log10(std::max(ratio, 1e-9f)); }
// Level of what a first difference keeps: mostly the top of the spectrum.
float edge(const std::vector<float>& x, float from, float to) {
    std::vector<float> d(x.size());
    for (size_t i = 1; i < x.size(); ++i) d[i] = x[i] - x[i - 1];
    return rms(d, from, to);
}
float jump(const std::vector<float>& x, size_t from = 1) {
    float most = 0;
    for (size_t i = std::max<size_t>(from, 1); i < x.size(); ++i) most = std::max(most, std::abs(x[i] - x[i - 1]));
    return most;
}
float top(const std::vector<float>& x) {
    float most = 0;
    for (const float v : x) most = std::max(most, std::abs(v));
    return most;
}
// Frames by which b trails a.
int trails(const std::vector<float>& a, const std::vector<float>& b) {
    int best = 0;
    double most = -1;
    for (int lag = -60; lag <= 60; ++lag) {
        double sum = 0;
        for (int i = 9600; i < 19200; ++i) sum += double(a[size_t(i)]) * b[size_t(i + lag)];
        if (sum > most) most = sum, best = lag;
    }
    return best;
}
float pitch(const std::vector<float>& x, float from, float to) {
    int rising = 0;
    const size_t a = size_t(from * Rate), b = size_t(to * Rate);
    for (size_t i = a + 1; i < b; ++i) rising += x[i - 1] < 0 && x[i] >= 0;
    return float(rising) / (to - from);
}
std::vector<std::byte> toneFile() {
    std::vector<std::byte> out;
    const auto value = [](char c) {
        return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
               : c == '+' ? 62 : c == '/' ? 63 : -1;
    };
    uint32_t bits = 0;
    int have = 0;
    for (const char* p = Tone; *p; ++p) {
        if (value(*p) < 0) break;
        bits = bits << 6 | uint32_t(value(*p));
        if ((have += 6) >= 8) out.push_back(std::byte(bits >> (have -= 8) & 255));
    }
    return out;
}
Play placed(const Clip& c, Vec3 at) {
    return {.clip = &c, .loop = true, .placed = true, .position = at, .near = 1, .far = 200, .reverb = 0};
}

void clips() {
    const auto wav = [](uint16_t format, uint16_t bits, const std::vector<uint8_t>& data) {
        std::vector<uint8_t> f{'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0};
        const auto put = [&f](uint32_t v, int n) { for (int i = 0; i < n; ++i) f.push_back(uint8_t(v >> 8 * i)); };
        put(format, 2), put(1, 2), put(48000, 4), put(48000u * bits / 8, 4), put(bits / 8u, 2), put(bits, 2);
        f.insert(f.end(), {'d', 'a', 't', 'a'});
        put(uint32_t(data.size()), 4);
        f.insert(f.end(), data.begin(), data.end());
        return f;
    };
    const auto decode = [](const std::vector<uint8_t>& f) { return decodeClip(std::as_bytes(std::span(f))); };
    check(decode(wav(1, 16, {0x34, 0x12, 0, 0x80})).samples == std::vector<int16_t>{0x1234, -32768}, "16-bit WAV");
    check(decode(wav(1, 24, {0xff, 0x34, 0x12})).samples == std::vector<int16_t>{0x1234}, "24-bit WAV");
    check(decode(wav(1, 8, {128, 255})).samples == std::vector<int16_t>{0, 127 * 256}, "8-bit WAV");
    check(decode(wav(3, 32, {0, 0, 0, 0x3f})).samples == std::vector<int16_t>{16384}, "Float WAV");
    check(throws([&] { decode(wav(1, 16, {})); }), "A WAV without samples is refused");
    check(throws([&] { decode(wav(85, 16, {0, 0})); }), "A compressed WAV is refused");
    auto cut = wav(1, 16, {1, 2});
    cut.resize(30);
    check(throws([&] { decode(cut); }), "A cut WAV is refused");
    check(throws([] { loadClip("nowhere.wav"); }), "A missing file is refused");
    const auto vorbis = decodeClip(toneFile());
    check(vorbis.channels == 1 && vorbis.rate == 48000 && vorbis.frames() == 12000, "Vorbis length");
    std::vector<float> samples(vorbis.samples.begin(), vorbis.samples.end());
    check(std::abs(pitch(samples, .05f, .2f) - 500) < 10, "Vorbis pitch");
    Clip stereo{.samples = {100, 300, -100, -300}, .channels = 2};
    check(mixdown(stereo).samples == std::vector<int16_t>{200, -200}, "Stereo becomes mono");
}

void plain() {
    const auto clip = tone(440, .2f);
    Mixer a, b;
    check(!a.playing(1) && a.play({}) == 0, "Nothing starts without a clip");
    const auto id = a.play({.clip = &clip});
    b.play({.clip = &clip});
    check(a.playing(id), "A started sound is playing at once");
    const auto x = listen(a, .3f), y = listen(b, .3f, 37);
    float worst = 0;
    for (size_t i = 0; i < clip.samples.size(); ++i)
        worst = std::max(worst, std::abs(x.left[i + Mixer::Block] - float(clip.samples[i]) / 32768));
    check(worst < 1e-5f && x.left == x.right, "A plain sound comes out untouched, one block late");
    check(x.left == y.left && x.right == y.right, "The size of the device buffer does not matter");
    check(!a.playing(id), "A sound ends by itself");
    const auto stereo = Clip{.samples = {1, 2, 3, 4}, .channels = 2};
    check(throws([&] { a.play({.clip = &stereo, .placed = true}); }), "A stereo clip cannot be placed");
}

void directions() {
    const auto hiss = noise(1);
    const auto from = [&](Vec3 at, float occlusion = 0) {
        Mixer m;
        auto p = placed(hiss, at);
        p.occlusion = occlusion;
        m.play(p);
        return listen(m, .5f);
    };
    // The listener looks down -Z, so +X is on the right.
    const auto right = from({4, 0, 0}), left = from({-4, 0, 0}), ahead = from({0, 0, -4}), behind = from({0, 0, 4});
    check(db(rms(right.right) / rms(right.left)) > 5, "A sound on the right is louder on the right");
    check(std::abs(db(rms(right.right) / rms(left.left))) < .1f, "Left and right mirror each other");
    const int late = trails(right.right, right.left);
    check(late >= 26 && late <= 36, "The far ear hears it about 0.65 ms later");
    check(trails(left.left, left.right) == late, "And the same on the other side");
    check(trails(ahead.left, ahead.right) == 0 && std::abs(db(rms(ahead.left) / rms(ahead.right))) < .01f,
          "A sound ahead is centred");
    const auto shine = [](const Heard& h) { return db(edge(h.left, .1f, .5f) / rms(h.left, .1f, .5f)); };
    check(shine(behind) < shine(ahead) - 1.5f, "A sound behind is duller than one ahead");

    const float four = rms(ahead.left, .1f), eight = rms(from({0, 0, -8}).left, .1f);
    check(std::abs(db(four / eight) - 6) < .7f, "Twice the distance is about 6 dB less");
    check(top(from({0, 0, -201}).left) == 0, "Nothing is heard past the far distance");
    const auto hidden = from({0, 0, -4}, 1);
    check(db(rms(hidden.left, .1f) / four) < -15 && shine(hidden) < shine(ahead) - 6, "A wall takes level and top away");

    // Turning round swaps the sides.
    Mixer m;
    m.play(placed(hiss, {4, 0, 0}));
    m.listener({.forward = {0, 0, 1}});
    const auto turned = listen(m, .5f);
    check(db(rms(turned.left) / rms(turned.right)) > 5, "Directions follow the listener");
}

void movement() {
    const auto hum = tone(1000, .5f);
    const auto passing = [&](float speed) {
        Mixer m;
        auto p = placed(hum, {0, 0, -30});
        p.velocity = {0, 0, speed};
        m.play(p);
        return pitch(listen(m, .5f).left, .1f, .5f);
    };
    check(std::abs(passing(34.3f) - 1100) < 8, "A source coming at a tenth of the speed of sound is a tenth higher");
    check(std::abs(passing(-34.3f) - 900) < 8, "And lower when it leaves");

    Mixer far;
    const auto knock = noise(.05f);
    far.play({.clip = &knock, .placed = true, .position = {0, 0, -171.5f}, .far = 1000, .travel = true});
    const auto heard = listen(far, .7f);
    check(top(std::vector(heard.left.begin(), heard.left.begin() + Rate / 2)) == 0 && rms(heard.left, .5f, .56f) > 0,
          "Sound takes half a second for 171 metres");

    // Sixty steps a second from left to right, close by.
    const auto low = tone(110, 1);
    Mixer m;
    const auto id = m.play(placed(low, {-3, 0, -1}));
    Heard all;
    for (int i = 0; i < 40; ++i) {
        m.move(id, {-3 + .15f * float(i), 0, -1});
        m.occlude(id, i > 20 ? 1.f : 0.f);
        const auto part = listen(m, 1 / 60.f, 800);
        all.left.insert(all.left.end(), part.left.begin(), part.left.end());
    }
    // The tone itself climbs by 2 pi 110 / 48000 of its level per frame.
    check(jump(all.left, 400) < 2.2f * top(all.left) * 2 * Pi * 110 / Rate, "Moving and hiding a sound makes no steps");
}

void crowds() {
    std::vector<Clip> tones;
    for (int i = 0; i < 100; ++i) tones.push_back(tone(200, .5f, .01f));
    Mixer m;
    std::vector<Sound> ids;
    for (int i = 0; i < 100; ++i) ids.push_back(m.play({.clip = &tones[size_t(i)], .gain = i < 64 ? 1.f : .5f, .loop = true}));
    const auto busy = listen(m, .5f);
    auto s = m.stats();
    check(s.playing == 100 && s.heard == 64, "A hundred sounds play and the 64 loudest are computed");
    check(std::abs(rms(busy.left, .2f) - 64 * .01f / std::sqrt(2.f)) < .01f, "They add up");
    for (int i = 0; i < 64; ++i) m.stop(ids[size_t(i)]);
    const auto after = listen(m, .5f);
    s = m.stats();
    check(s.playing == 36 && s.heard == 36 && std::abs(rms(after.left, .2f) - 36 * .005f / std::sqrt(2.f)) < .005f,
          "The others come back, in step, when there is room");

    Mixer full;
    for (int i = 0; i < Mixer::MaxPlaying; ++i) full.play({.clip = &tones[0], .gain = .5f, .loop = true});
    listen(full, .05f);
    const auto lost = full.play({.clip = &tones[0], .gain = .1f});
    const auto kept = full.play({.clip = &tones[0], .gain = .1f, .priority = 1});
    listen(full, .02f);
    check(!full.playing(lost) && full.playing(kept) && full.stats().refused == 1, "Priority decides when the table is full");
}

void made() {
    Mixer m;
    for (int i = 0; i < 3 * Mixer::MaxMade; ++i) {
        const auto id = m.play(tone(200 + float(i), .01f), {.gain = .1f});
        check(id != 0, "Clips that were heard make room for new ones");
        const auto h = listen(m, .02f);
        check(!m.playing(id) && std::abs(top(h.left) - .05f) < .002f, "A clip made on the spot is heard in full");
    }
    for (int i = 0; i < Mixer::MaxMade; ++i) m.play(tone(200, .01f), {.gain = .1f});
    check(m.play(tone(200, .01f), {}) == 0, "Only so many wait at once");
    listen(m, .05f);
    check(m.play(tone(200, .01f), {}) != 0, "And they are all given back, heard or refused");
}

// Places made of a function that says what is solid: negative is air, anything
// else the share of sound its surface keeps.
using Solid = std::function<float(Vec3)>;
Surroundings feel(const Solid& solid, Vec3 ear = {0, 1.65f, 0}) {
    Surroundings s;
    s.count = Feelers;
    for (int i = 0; i < Feelers; ++i) {
        auto& f = s.around[size_t(i)];
        f.way = feeler(i);
        for (float t = .05f; t < 170; t += .05f)
            if (const float a = solid({ear.x + f.way.x * t, ear.y + f.way.y * t, ear.z + f.way.z * t}); a >= 0) {
                f.distance = t, f.absorb = a;
                break;
            }
    }
    return s;
}
bool within(float v, float a, float b) { return v > a && v < b; }
const std::vector<std::pair<const char*, Solid>>& places() {
    static const std::vector<std::pair<const char*, Solid>> all{
        {"field", [](Vec3 p) { return p.y < 0 ? .35f : -1.f; }},
        {"alley", [](Vec3 p) {
             if (p.y < 0) return .06f;
             return p.y < 14 && (!within(p.x, -1.4f, 1.6f) || p.z < -38) ? .1f : -1.f;
         }},
        {"crossroads", [](Vec3 p) {
             if (p.y < 0) return .06f;
             return p.y < 20 && !within(p.x, -7, 8) && !within(p.z, -8, 7) ? .08f : -1.f;
         }},
        {"small room", [](Vec3 p) { return within(p.x, -1.6f, 2.1f) && within(p.z, -2.2f, 1.7f) && within(p.y, 0, 2.7f) ? -1.f : .12f; }},
        {"hall", [](Vec3 p) { return within(p.x, -14, 17) && within(p.z, -31, 22) && within(p.y, 0, 9.5f) ? -1.f : .13f; }},
        {"doorway", [](Vec3 p) {
             if (p.y < 0) return .2f;
             if (p.z < -.1f) return -1.f; // Out of doors.
             if (p.z < .1f) return within(p.x, -.45f, .45f) && p.y < 2.1f ? -1.f : .12f;
             return within(p.x, -1.6f, 2.1f) && p.z < 3.9f && p.y < 2.7f ? -1.f : .12f;
         }},
    };
    return all;
}
Solid place(std::string_view name) {
    for (const auto& [n, solid] : places())
        if (n == name) return solid;
    throw std::logic_error("No such place");
}

// A click in front of the listener, and everything that comes back.
Heard echo(const Surroundings& s, float seconds) {
    const auto click = noise(.002f, .9f);
    Mixer m;
    m.surroundings(s);
    listen(m, .6f);
    auto p = placed(click, {0, 0, -1});
    p.loop = false, p.reverb = 1;
    m.play(p);
    return listen(m, seconds);
}
void reverbChanges() {
    Reverb a(48000);
    Tail target{1.2f, 12, 2000, .7f};
    for (float size : {12.f, 3.f, 30.f}) {
        target.size = size;
        a.set(target);
        Reverb b(48000);
        b.set(target);
        for (int i = 0; i < 160; ++i) {
            std::array<float, 128> input{}, left{}, right{}, referenceL{}, referenceR{};
            if (i == 0) input[0] = 1;
            if (i == 60) {
                target.decay += .25f;
                target.bright += 250;
                target.level *= .9f;
                b.follow(target);
            }
            a.follow(target);
            a.process(input.data(), left.data(), right.data(), 128);
            b.process(input.data(), referenceL.data(), referenceR.data(), 128);
            check(left == referenceL && right == referenceR, "Reverb room and coefficient changes");
        }
    }
}

void surroundings() {
    const auto after = [](const Heard& h, float from, float to) { return db(rms(h.left, from, to) / rms(h.left, 0, .006f)); };
    for (const auto& [name, solid] : places()) {
        const auto s = feel(solid);
        const auto t = tail(s);
        const auto h = echo(s, 1.5f);
        std::printf("  %-10s tail %.2f s, %4.1f m, level %.2f; heard after 20 ms %.0f dB, 60 ms %.0f, 200 ms %.0f, 600 ms %.0f\n", name,
                    double(t.decay), double(t.size), double(t.level), double(after(h, .02f, .04f)), double(after(h, .06f, .1f)),
                    double(after(h, .2f, .3f)), double(after(h, .6f, .8f)));
    }
    const auto field = echo(feel(place("field")), 1);
    check(after(field, .03f, .06f) < -45 && after(field, .1f, .9f) < -70, "Open ground gives back nothing but itself");
    const auto alley = echo(feel(place("alley")), 1);
    // The nearer wall is 1.4 m away. The limiter holds everything back by another 2.7 ms.
    const float answer = after(alley, .0105f, .0155f), just = after(alley, .02f, .05f), later = after(alley, .3f, .9f);
    std::printf("  between two near walls: %.0f dB when the nearer one answers, %.0f dB just after, %.0f dB later\n", double(answer), double(just), double(later));
    check(answer > -24 && later < just - 25, "An alley answers at once and briefly");

    // One wall a hundred metres off in an open field.
    const auto far = echo(feel([](Vec3 p) { return p.y < 0 ? .35f : p.z < -100 && p.y < 30 ? .05f : -1.f; }), 1);
    std::printf("  a wall 100 m away: %.0f dB while the sound is under way, %.0f dB when it is back\n",
                double(after(far, .15f, .5f)), double(after(far, .582f, .60f)));
    check(after(far, .15f, .5f) < -50 && after(far, .582f, .60f) > after(far, .15f, .5f) + 15, "A far wall answers after the way there and back");

    // Bounces follow what the rays saw, whichever place it is.
    for (const char* name : {"small room", "hall"}) {
        const auto s = feel(place(name));
        const auto t = tail(s);
        const auto h = echo(s, t.decay + .4f);
        const float a = t.decay * .15f, b = t.decay * .55f, w = .1f * t.decay;
        const float decay = 60 * (b - a) / (db(rms(h.left, a, a + w)) - db(rms(h.left, b, b + w)));
        std::printf("  %-10s wants %.2f s, measured %.2f s\n", name, double(t.decay), double(decay));
        check(decay > t.decay * .5f && decay < t.decay * 1.3f, "The tail lasts about as long as the walls say");
        double both = 0;
        for (size_t i = size_t(a * Rate); i < size_t((b + w) * Rate); ++i) both += double(h.left[i]) * h.right[i];
        both /= double(b + w - a) * Rate * double(rms(h.left, a, b + w)) * double(rms(h.right, a, b + w));
        check(std::abs(both) < .5, "The two ears hear different tails");
    }
    const float inside = tail(feel(place("small room"))).level, outside = tail(feel(place("field"))).level;
    const float between = tail(feel(place("doorway"))).level;
    check(between < inside * .8f && between > outside * 1.5f, "A doorway lies between the two");

    // Walking through the doorway with a low tone playing: nothing may step.
    Mixer m;
    const auto low = tone(110, 1);
    auto p = placed(low, {0, 0, -2});
    p.reverb = 1;
    m.play(p);
    listen(m, .3f);
    float worst = 0, most = 0;
    for (int i = 0; i < 240; ++i) {
        m.surroundings(feel(place("doorway"), {0, 1.65f, 2 - 4 * float(i) / 240}));
        const auto h = listen(m, 1 / 60.f);
        worst = std::max(worst, jump(h.left)), most = std::max(most, top(h.left));
    }
    check(worst < 3 * most * 2 * Pi * 110 / Rate, "Walking through a door makes no steps");
}

void loudness() {
    const auto big = tone(300, .5f, .9f), small = tone(300, 1, .1f);
    Mixer m;
    for (int i = 0; i < 12; ++i) m.play({.clip = &big, .delay = .2f});
    const auto h = listen(m, 1);
    check(top(h.left) <= .9701f && top(h.left) > .9f, "The limiter holds the ceiling without giving up level");
    check(m.stats().peak > 8, "The peak before it is reported");

    Mixer d;
    d.play({.clip = &small, .bus = Bus::Ambience, .loop = true});
    const float before = rms(listen(d, .5f).left, .1f);
    const auto shot = d.play({.clip = &big, .bus = Bus::Effects, .loop = true});
    listen(d, .5f);
    check(d.stats().duck > .9f, "A loud effect pushes the background down");
    d.stop(shot);
    const float just = rms(listen(d, .1f).left, .05f);
    listen(d, 5);
    const float later = rms(listen(d, .5f).left);
    check(db(just / before) < -5 && std::abs(db(later / before)) < .2f, "And the background returns");

    Mixer v;
    v.play({.clip = &small, .bus = Bus::Music, .loop = true});
    v.volume(Bus::Music, .5f);
    v.master(.5f);
    check(std::abs(db(rms(listen(v, 1).left, .5f) / before) + 12) < .2f, "Bus and master volume multiply");
}

void files() {
    const auto path = std::filesystem::temp_directory_path() / "bengine-audio-test.ogg";
    const auto bytes = toneFile();
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    {
        Mixer m;
        const auto id = m.stream(path, {.bus = Bus::Music});
        const auto once = listen(m, .5f);
        check(!m.playing(id) && std::abs(pitch(once.left, .05f, .2f) - 500) < 10, "A file plays and ends");
        check(rms(once.left, .27f) == 0, "Nothing follows it");
        for (int i = 0; i < 3 * Mixer::MaxStreams; ++i) {
            const auto next = m.stream(path, {.bus = Bus::Music, .loop = true});
            check(next != 0, "Finished files make room for new ones");
            listen(m, .05f);
            m.stop(next);
            listen(m, .1f);
        }
        Mixer again; // Starts on a whole block, so the delay is known.
        const auto loop = again.stream(path, {.bus = Bus::Music, .loop = true});
        const auto round = listen(again, 2);
        std::vector<float> whole(2 * 12001);
        check(VorbisFile(path).read(whole) == 12000, "The file holds a quarter of a second");
        float worst = 0;
        for (size_t i = Mixer::Block; i < round.left.size(); ++i)
            worst = std::max(worst, std::abs(round.left[i] - whole[(i - Mixer::Block) % 12000 * 2]));
        check(again.playing(loop) && worst < 1e-5f, "A looping file repeats without losing or adding a frame");
        check(again.stats().starved == 0 && m.stats().starved == 0, "Files are read in time");
        check(throws([&] { m.stream("nowhere.ogg", {}); }), "A missing file is reported");
    }
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

void threads() {
    const auto hall = feel(place("hall")), alley = feel(place("alley"));
    const auto hiss = noise(.05f);
    const auto path = std::filesystem::temp_directory_path() / "bengine-audio-threads.ogg";
    const auto bytes = toneFile();
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    {
        Mixer m;
        m.stream(path, {.bus = Bus::Ambience, .loop = true});
        std::atomic<bool> done{};
        std::atomic<int> inside{};
        std::thread device([&] {
            std::vector<float> out(960);
            while (!done) {
                m.render(out.data(), 480);
                ++inside;
                std::this_thread::yield();
            }
        });
        std::thread reader([&] {
            while (!done) m.feed(), std::this_thread::sleep_for(std::chrono::milliseconds(1));
        });
        Sound last = 0;
        for (int i = 0; i < 3000; ++i) {
            auto p = placed(hiss, {float(i % 7) - 3, 0, -2});
            p.loop = false;
            if (const auto id = m.play(p)) last = id;
            if (i % 5 == 0) m.move(last, {1, 0, 0}), m.surroundings(i % 2 ? hall : alley);
            if (i % 50 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        for (int i = 0; i < 2000 && m.playing(last); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(!m.playing(last) && inside > 0, "Sounds started on another thread play and end");
        done = true;
        device.join();
        reader.join();
    }
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

void cost() {
    const auto hiss = noise(1);
    Weather weather;
    weather.set({.rain = 1, .wind = 14, .cover = .5f, .roof = &materials::SheetIron, .leaves = 1});
    Mixer m;
    m.surroundings(feel(place("hall")));
    m.play({.source = &weather, .bus = Bus::Ambience});
    for (int i = 0; i < 63; ++i) {
        const float angle = float(i) * .7f;
        auto p = placed(hiss, {5 * std::cos(angle), 0, 5 * std::sin(angle)});
        p.reverb = 1, p.pitch = 1 + .001f * float(i);
        m.play(p);
    }
    std::vector<float> out(960);
    for (int i = 0; i < 50; ++i) m.render(out.data(), 480);
    std::vector<float> each(1000);
    const int before = allocations;
    for (float& ms : each) {
        const auto start = std::chrono::steady_clock::now();
        m.render(out.data(), 480);
        ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
    check(allocations == before, "Rendering allocates nothing");
    check(m.stats().heard == 64, "All 64 are computed");
    std::ranges::sort(each);
    float sum = 0;
    for (const float ms : each) sum += ms;
    // The median is what it costs. The rest is what else the machine was doing.
    std::printf("  64 sounds, rain, wind and a hall: %.1f%% of one core on average, %.1f%% at the median, slowest of 1000 blocks %.2f of 10 ms\n",
                double(sum / 100), double(each[500] * 10), double(each.back()));
}

float bright(const Clip& c) {
    std::vector<float> x(c.samples.begin(), c.samples.end());
    return edge(x, 0, c.seconds()) / rms(x);
}
constexpr const Material* AllMaterials[]{
    &materials::Concrete, &materials::Asphalt, &materials::Tile, &materials::Terrazzo, &materials::Brick, &materials::Wood, &materials::Bamboo,
    &materials::Steel, &materials::SheetIron, &materials::Aluminium, &materials::Glass, &materials::Ceramic,
    &materials::Plastic, &materials::Rubber, &materials::Flesh, &materials::Cloth, &materials::Earth, &materials::Gravel,
    &materials::Grass, &materials::Leaves, &materials::Mud, &materials::Water};

void impacts() {
    float slowest = 0, total = 0;
    int count = 0;
    for (const auto* a : AllMaterials)
        for (const auto* b : AllMaterials)
            for (const Form form : {Form::Lump, Form::Plate, Form::Bar}) {
                const Impact i{{a, form, .3f}, {b, Form::Plate, 1.5f, 0, .3f}, 1, 3, 0, 0, uint32_t(++count)};
                const auto start = std::chrono::steady_clock::now();
                const auto c = render(i);
                const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
                slowest = std::max(slowest, ms), total += ms;
                const float level = loudness(i);
                double mean = 0;
                for (const auto v : c.samples) mean += v;
                mean /= double(c.samples.size());
                const bool good = c.seconds() > .02f && c.seconds() <= 4 && std::isfinite(level) && level > 20 && level < 130 &&
                                  std::abs(mean) < 400 && std::abs(c.samples.back()) < 60;
                if (!good)
                    std::printf("  %s on %s: %.2f s, %.0f dB, mean %.0f\n", a->name.data(), b->name.data(), double(c.seconds()),
                                double(level), mean);
                check(good, "Every pair of materials has a sound");
            }
    std::printf("  %d impacts, %.2f ms each, %.1f ms at most\n", count, double(total / float(count)), double(slowest));
    const Impact knock{{&materials::Steel, Form::Bar, 1.2f, .048f}, {&materials::Concrete, Form::Plate, 4, 0, .8f}, 2, 3};
    check(render(knock).samples == render(knock).samples, "The same blow is the same sound");
    auto other = knock;
    other.seed = 2;
    check(render(other).samples != render(knock).samples, "Another blow is another sound");
    auto harder = knock;
    harder.speed = 6;
    check(loudness(harder) > loudness(knock) + 3 && bright(render(harder)) > bright(render(knock)), "Harder is louder and brighter");
    auto soft = knock;
    soft.striker.material = &materials::Rubber;
    check(render(soft).seconds() < render(knock).seconds() * .6f, "Rubber does not ring like steel");
    auto held = knock;
    held.striker.held = 1;
    check(render(held).seconds() < render(knock).seconds() * .5f, "A held pipe stops ringing");
    const Impact hammer{{&materials::Steel, Form::Lump, .11f, .026f, .45f}, {&materials::Concrete, Form::Plate, 3, 0, .25f}, .8f, 12};
    auto mallet = hammer;
    mallet.striker.material = &materials::Rubber;
    check(loudness(hammer) > 100 && loudness(hammer) < 118 && loudness(mallet) < loudness(hammer) - 15, "A hammer cracks on a wall, a rubber mallet thuds");
    const Swing stick{.width = .03f}, blade{.width = .006f}, slow{.speed = 6};
    check(bright(render(blade)) > 1.5f * bright(render(stick)), "A blade hisses, a stick hums");
    check(std::abs(loudness(Swing{}) - loudness(slow) - 18) < 1 && loudness(Swing{}) < 60, "Twice as fast is eighteen decibels");
    check(std::abs(render(Swing{}).seconds() - .25f) < .01f && render(Swing{}).samples == render(Swing{}).samples, "A swing lasts as long as it takes");
}

void footsteps() {
    float total = 0;
    int count = 0;
    for (const auto* g : AllMaterials)
        for (const float wet : {0.f, 1.f})
            for (uint32_t seed = 1; seed < 9; ++seed) {
                const Footstep s{.ground = g, .wet = wet, .seed = seed};
                const auto start = std::chrono::steady_clock::now();
                const auto c = render(s);
                total += std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
                ++count;
                check(c.seconds() > .1f && c.seconds() < 1.2f && loudness(s) > 40 && loudness(s) < 80, "Every ground has a footstep");
            }
    std::printf("  %d footsteps, %.2f ms each\n", count, double(total / float(count)));
    const auto level = [](float force) { return loudness(Footstep{.force = force}); };
    std::printf("  concrete: creeping %.0f dB, walking %.0f, running %.0f, landing %.0f\n", double(level(.2f)), double(level(.45f)),
                double(level(.75f)), double(level(1)));
    check(level(.2f) < level(.45f) - 5 && level(.75f) > level(.45f) + 3, "Creeping is quiet and running is loud");
}

// The same ground a thousand times: never twice the same, and never mistaken
// for another ground.
float centroid(const Clip& c) {
    // From differences, without a transform: the mean square of the slope over
    // that of the signal gives a root mean square frequency.
    double power = 0, slope = 0;
    for (size_t i = 1; i < c.samples.size(); ++i) {
        const double d = c.samples[i] - c.samples[i - 1];
        slope += d * d, power += double(c.samples[i]) * c.samples[i];
    }
    return float(std::asin(std::min(1., std::sqrt(slope / std::max(power, 1.)) / 2)) / std::numbers::pi * Rate);
}
void walks() {
    struct Way { const char* name; const Material* ground; float wet, depth, hollow; };
    const std::vector<Way> ways{{"concrete", &materials::Concrete, 0, 0, 0}, {"grass", &materials::Grass, 0, 0, 0},
                                {"mud", &materials::Mud, 0, 0, 0}, {"gravel", &materials::Gravel, 0, 0, 0},
                                {"wet ground", &materials::Concrete, 1, 0, 0}, {"puddle", &materials::Concrete, 1, .012f, 0},
                                {"over the shoe", &materials::Concrete, 1, .09f, 0}};
    std::vector<std::array<float, 4>> spread; // Lowest and highest tenth of pitch, of loudness.
    for (const auto& w : ways) {
        std::vector<float> tones, levels;
        std::vector<uint64_t> prints;
        for (uint32_t seed = 1; seed <= 1000; ++seed) {
            const Footstep s{.ground = w.ground, .wet = w.wet, .depth = w.depth, .hollow = w.hollow, .seed = seed};
            const auto c = render(s);
            uint64_t print = 1469598103934665603u;
            for (const auto v : c.samples) print = (print ^ uint16_t(v)) * 1099511628211u;
            prints.push_back(print), tones.push_back(centroid(c)), levels.push_back(loudness(s));
        }
        std::ranges::sort(prints), std::ranges::sort(tones), std::ranges::sort(levels);
        check(std::ranges::adjacent_find(prints) == prints.end(), "No two steps are the same");
        check(levels.back() - levels.front() < 7, "One ground is about as loud at every step");
        spread.push_back({tones[100], tones[900], levels[0], levels[999]});
        std::printf("  %-14s pitch %5.0f to %5.0f Hz, %.0f to %.0f dB\n", w.name, double(tones[100]), double(tones[900]),
                    double(levels[0]), double(levels[999]));
    }
    const auto middle = [&](size_t i) { return .5f * (spread[i][0] + spread[i][1]); };
    check(middle(1) > middle(0) * 1.3f && middle(2) < middle(0), "Grass is brighter than concrete, and mud is darker");
    check(middle(5) > middle(4) && middle(6) < middle(5), "A puddle slaps, deeper water rushes");
}
void shots() {
    const auto c = render(Shot{});
    std::vector<float> x;
    for (const auto v : c.samples) x.push_back(float(v) / 32768);
    size_t peak = 0;
    while (std::abs(x[peak]) < .8f * top(x)) ++peak;
    const float first = rms(x, 0, .003f);
    std::printf("  shot: near its peak after %.2f ms, then %.0f dB at 15 ms, %.0f dB at 30 ms\n", double(peak) / 48,
                double(db(rms(x, .014f, .017f) / first)), double(db(rms(x, .028f, .034f) / first)));
    check(peak < 48, "A shot is at its peak within a millisecond");
    check(db(rms(x, .028f, .034f) / first) < -20, "And over at once: the rest is the place around it");
    check(render(Shot{}).samples == c.samples && render(Shot{.seed = 2}).samples != c.samples, "The seed decides which one it is");
}
// The pitch between two bounds at which a clip repeats itself best.
float repeats(const Clip& c, float from, float seconds, float low, float high) {
    const auto at = [&](size_t i) { return double(c.samples[i * c.channels]); };
    const auto first = size_t(from * float(c.rate)), count = size_t(seconds * float(c.rate));
    double best = -1;
    float found = 0;
    for (auto lag = size_t(float(c.rate) / high); lag <= size_t(float(c.rate) / low); ++lag) {
        double same = 0, a = 1, b = 1;
        for (size_t i = first; i < first + count && i + lag < c.frames(); ++i) same += at(i) * at(i + lag), a += at(i) * at(i), b += at(i + lag) * at(i + lag);
        if (same / std::sqrt(a * b) > best) best = same / std::sqrt(a * b), found = float(c.rate) / float(lag);
    }
    return found;
}
void voices() {
    for (const float hz : {82.f, 130.f, 210.f}) {
        const auto c = render(Voice{.seconds = 1.5f, .pitch = hz, .rise = 0, .fall = 0, .breath = .1f, .rough = 0, .wet = 0});
        const float heard = repeats(c, .4f, .4f, hz * .7f, hz * 1.4f);
        std::printf("  a throat at %.0f Hz is heard at %.0f\n", double(hz), double(heard));
        check(std::abs(heard / hz - 1) < .08f, "A voice keeps its pitch");
    }
    float dull = 0, sharp = 0, grown = 0, small = 0, offset = 0, ms = 0;
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        const auto start = std::chrono::steady_clock::now();
        const auto groan = render(Voice{.force = .2f, .seed = seed});
        ms += std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count() / 20;
        const auto roar = render(Voice{.force = 1, .seed = seed}), child = render(Voice{.force = .2f, .size = .7f, .seed = seed});
        // The rates are the same, so slopes compare.
        dull += centroid(groan) / 20, sharp += centroid(roar) / 20, grown += centroid(groan) / 20, small += centroid(child) / 20;
        double sum = 0;
        for (const auto v : roar.samples) sum += v;
        offset = std::max(offset, float(std::abs(sum / double(roar.samples.size()) / 32768)));
        check(groan.samples != render(Voice{.force = .2f, .seed = seed + 100}).samples, "No two groans are alike");
    }
    std::printf("  a roar is %.2f times as bright as a groan, a small throat %.2f times; %.1f ms for two seconds, offset %.4f\n", double(sharp / dull), double(small / grown), double(ms), double(offset));
    check(sharp > dull * 1.05f && small > grown * 1.1f && offset < .004f, "Force and size shape a voice");
    check(loudness(Voice{.force = 1}) > loudness(Voice{.force = .2f}) + 20, "A roar carries");
}
void music() {
    const auto hz = [](float key) { return 440 * std::exp2((key - 69) / 12); };
    for (const auto* s : {&strings::Guitar, &strings::Qin, &strings::Pipa})
        for (const float key : {45.f, 57.f, 69.f}) {
            const auto c = render(Passage{.notes = {{.key = key, .on = s, .seconds = 3}}, .seconds = 3, .wet = 0});
            check(std::abs(repeats(c, .3f, .2f, hz(key - 3), hz(key + 3)) / hz(key) - 1) < .02f, "A string is in tune");
        }
    const auto level = [](const Clip& c, float from, float to) {
        double power = 0;
        for (auto i = size_t(from * float(c.rate)) * 2; i < size_t(to * float(c.rate)) * 2; ++i) power += double(c.samples[i]) * c.samples[i];
        return float(std::sqrt(power / (double(to - from) * c.rate * 2)));
    };
    const Passage open{.notes = {{.key = 50, .seconds = 5}}, .seconds = 6, .wet = 0};
    auto held = open, muted = open, slid = open, room = open;
    held.notes[0].until = .5f, muted.notes[0].mute = 1, slid.notes[0].drop = 5, slid.notes[0].dropFrom = .5f, room.wet = .5f;
    const auto a = render(open), b = render(held), c = render(muted), d = render(slid), e = render(room);
    std::printf("  a second and a half in: open %.0f, damped %.0f, muted %.0f; the room adds %.1f dB\n", double(level(a, 1.5f, 2)), double(level(b, 1.5f, 2)),
                double(level(c, 1.5f, 2)), double(db(level(e, .5f, 3) / level(a, .5f, 3))));
    check(level(b, 1.5f, 2) < level(a, 1.5f, 2) * .2f && level(c, 1.5f, 2) < level(a, 1.5f, 2) * .1f, "A hand stops a string");
    check(std::abs(repeats(d, 2, .3f, hz(42), hz(52)) / hz(45) - 1) < .03f, "A slide arrives where it is written");
    check(a.samples == render(open).samples, "The same seed plays the same");
    std::stop_source stop;
    stop.request_stop();
    check(render(open, stop.get_token()).samples.empty(), "It can be called off");
}

Heard hear(const Sky& sky, float seconds, uint32_t seed = 1) {
    Weather w(seed);
    w.set(sky);
    Mixer m;
    m.play({.source = &w, .bus = Bus::Ambience});
    return listen(m, seconds);
}
void weathers() {
    const auto tell = [](const char* name, const Heard& h) {
        const float level = rms(h.left, .5f);
        double mean = 0;
        for (const float v : h.left) mean += v;
        mean /= double(h.left.size());
        std::printf("  %-22s %5.1f dB, peak %.2f, mean %.5f, tone %5.0f Hz\n", name, double(db(level)), double(top(h.left)), mean,
                    double(std::asin(std::min(1.f, edge(h.left, .5f, 1e4f) / std::max(level, 1e-9f) / 2)) / Pi * Rate));
        check(std::abs(mean) < .002 && top(h.left) <= .98f, "The weather is clean");
        return level;
    };
    const float calm = tell("nothing", hear({}, 2));
    const float drizzle = tell("drizzle", hear({.rain = .15f}, 6)), shower = tell("shower", hear({.rain = .5f}, 6));
    const float downpour = tell("downpour", hear({.rain = 1}, 6));
    const float slab = tell("under a concrete porch", hear({.rain = 1, .cover = 1, .open = .3f}, 6));
    const float tin = tell("under a tin awning", hear({.rain = 1, .cover = 1, .roof = &materials::SheetIron, .open = .3f}, 6));
    const float room = tell("in a room, window open", hear({.rain = 1, .cover = 1, .open = .05f}, 6));
    const float closed = tell("in a closed room", hear({.rain = 1, .cover = 1, .open = 0}, 6));
    const float breeze = tell("breeze", hear({.wind = 4}, 12)), storm = tell("storm", hear({.wind = 20}, 12));
    const float inside = tell("storm, closed room", hear({.wind = 20, .cover = 1, .open = 0}, 12));
    check(calm < 1e-6f, "A calm dry day is silent");
    check(drizzle < shower && shower < downpour, "More rain is louder");
    check(tin > slab * 1.3f && slab > room && room > closed && closed < downpour * .2f, "What is overhead and around decides how rain sounds");
    check(breeze < storm * .2f && inside < storm * .4f, "Wind grows with its speed and stays outside");
    check(hear({.rain = 1, .wind = 9}, 1).left == hear({.rain = 1, .wind = 9}, 1).left, "The same seed is the same weather");
    // Under cover and out again: no step anywhere.
    Weather w;
    Mixer m;
    m.play({.source = &w, .bus = Bus::Ambience});
    w.set({.wind = 12});
    listen(m, 2);
    float before = 0, after = 0;
    before = jump(listen(m, 3).left);
    for (int i = 0; i < 12; ++i) {
        w.set({.wind = 12, .cover = i % 2 ? 1.f : 0.f, .open = i % 2 ? .02f : 1.f});
        after = std::max(after, jump(listen(m, .25f).left));
    }
    check(after < before * 2.5f, "Stepping under a roof makes no click");
}

// Nothing here can judge a sound, so `--listen <folder>` writes some to hear.
void write(const std::filesystem::path& file, const std::vector<int16_t>& samples, uint32_t channels) {
    std::ofstream f(file, std::ios::binary);
    const auto put = [&f](uint32_t v, int n) { for (int i = 0; i < n; ++i) f.put(char(v >> 8 * i)); };
    const auto size = uint32_t(samples.size() * 2);
    f << "RIFF", put(36 + size, 4), f << "WAVEfmt ", put(16, 4), put(1, 2), put(channels, 2), put(48000, 4), put(96000 * channels, 4),
        put(2 * channels, 2), put(16, 2);
    f << "data", put(size, 4);
    f.write(reinterpret_cast<const char*>(samples.data()), std::streamsize(size));
}
void save(const std::filesystem::path& file, const Heard& h) {
    std::vector<int16_t> out;
    for (size_t i = 0; i < h.left.size(); ++i)
        for (const float v : {h.left[i], h.right[i]}) out.push_back(int16_t(std::lround(std::clamp(v, -1.f, 1.f) * 32767)));
    write(file, out, 2);
}
void join(Heard& to, const Heard& more) {
    to.left.insert(to.left.end(), more.left.begin(), more.left.end());
    to.right.insert(to.right.end(), more.right.begin(), more.right.end());
}
void save(const std::filesystem::path& file, const std::vector<std::pair<float, Clip>>& parts) {
    std::vector<int16_t> out;
    for (const auto& [at, clip] : parts) {
        const size_t first = size_t(at * Rate);
        out.resize(std::max(out.size(), first + clip.samples.size() + Rate / 5));
        for (size_t i = 0; i < clip.samples.size(); ++i)
            out[first + i] = int16_t(std::clamp(out[first + i] + clip.samples[i] * 7 / 10, -32767, 32767));
    }
    write(file, out, 1);
}
void examples(const std::filesystem::path& folder) {
    std::filesystem::create_directories(folder);
    // One gun, one shot, six places.
    Heard guns;
    const auto shot = render(Shot{});
    for (const auto& [name, solid] : places()) {
        Mixer m;
        m.surroundings(feel(solid));
        listen(m, .5f);
        m.play({.clip = &shot, .gain = .8f, .placed = true, .position = {.16f, -.14f, -.6f}, .near = 3, .far = 600});
        join(guns, listen(m, 4));
    }
    save(folder / "one shot in six places.wav", guns);
    // Eight steps in each depth of water, on the same concrete, in a street.
    Heard wading;
    for (const float depth : {.0006f, .012f, .09f}) {
        Mixer m;
        m.surroundings(feel(place("crossroads")));
        listen(m, .5f);
        for (uint32_t i = 0; i < 8; ++i) {
            const Footstep step{.wet = 1, .depth = depth, .seed = i + 1};
            const float side = i & 1 ? .11f : -.11f, gain = .16f * std::pow(10.f, (loudness(step) - 60) / 20);
            m.play(render(step), {.gain = gain, .delay = .05f + .55f * float(i), .placed = true, .position = {side, -1.6f, -.25f}, .near = 1, .far = 28});
        }
        join(wading, listen(m, 6.2f));
    }
    save(folder / "steps in three depths of water.wav", wading);
    // Out in the rain, under a tin awning, by an open window, in a closed room.
    Weather sky(5);
    Mixer m;
    m.play({.source = &sky, .bus = Bus::Ambience, .gain = 1.6f});
    Heard rain;
    for (const Sky& s : {Sky{.rain = .2f, .wind = 3}, Sky{.rain = .8f, .wind = 8},
                         Sky{.rain = .8f, .wind = 8, .cover = 1, .roof = &materials::SheetIron, .open = .35f},
                         Sky{.rain = .8f, .wind = 8, .cover = 1, .open = .05f, .side = -.6f}, Sky{.rain = .8f, .wind = 8, .cover = 1, .open = 0},
                         Sky{.wind = 16, .leaves = .8f}, Sky{.wind = 16, .cover = 1, .open = .06f}}) {
        sky.set(s);
        join(rain, listen(m, 7));
    }
    save(folder / "rain and wind.wav", rain);
    for (const auto* g : AllMaterials) {
        std::vector<std::pair<float, Clip>> steps;
        for (uint32_t i = 0; i < 8; ++i)
            steps.push_back({.05f + .57f * float(i), render(Footstep{.ground = g, .hollow = g == &materials::Wood ? 1.f : 0.f, .seed = i + 1})});
        save(folder / ("step " + std::string(g->name) + ".wav"), steps);
        std::vector<std::pair<float, Clip>> knocks;
        for (uint32_t i = 0; i < 4; ++i)
            knocks.push_back({.05f + .9f * float(i), render(Impact{{g, i < 2 ? Form::Lump : Form::Bar, i < 2 ? .15f : .8f, i < 2 ? 0 : .03f},
                                                                   {&materials::Concrete, Form::Plate, 4, 0, .8f}, .8f, 2.5f, 0, 0, i + 1})});
        save(folder / ("drop " + std::string(g->name) + ".wav"), knocks);
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--listen") == 0) {
        examples(argv[2]);
        return 0;
    }
    for (const auto& [name, run] : std::initializer_list<std::pair<const char*, void (*)()>>{
             {"clips", clips}, {"plain", plain}, {"directions", directions}, {"movement", movement}, {"crowds", crowds},
             {"made", made}, {"reverb changes", reverbChanges}, {"surroundings", surroundings}, {"loudness", loudness}, {"files", files}, {"threads", threads}, {"cost", cost}, {"impacts", impacts}, {"footsteps", footsteps},
             {"walks", walks}, {"shots", shots}, {"voices", voices}, {"music", music}, {"weathers", weathers}}) {
        std::printf("%s\n", name);
        run();
    }
    if (failures == 0) std::printf("All audio tests passed\n");
    return failures ? 1 : 0;
}
