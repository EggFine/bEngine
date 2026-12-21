#include "Audio/Mixer.hpp"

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

void rooms_() {
    const auto click = noise(.004f, .9f);
    for (const auto& [name, room] : {std::pair{"street", rooms::Street}, {"small room", rooms::SmallRoom},
                                     {"stairwell", rooms::Stairwell}, {"hall", rooms::Hall}, {"tunnel", rooms::Tunnel}}) {
        Mixer m;
        m.room(room, .02f);
        listen(m, .1f);
        auto p = placed(click, {0, 0, -2});
        p.loop = false, p.reverb = 1;
        m.play(p);
        const auto h = listen(m, room.decay + .5f);
        // The slope between a fifth and three fifths of the decay time.
        const float a = room.decay * .2f, b = room.decay * .6f, w = .1f * room.decay;
        const float slope = (db(rms(h.left, a, a + w)) - db(rms(h.left, b, b + w))) / (b - a);
        const float decay = 60 / slope;
        std::printf("  %-10s wants %.2f s, measured %.2f s\n", name, double(room.decay), double(decay));
        check(decay > room.decay * .55f && decay < room.decay * 1.25f, "The tail lasts about as long as asked");
        double both = 0;
        for (size_t i = size_t(a * Rate); i < size_t((b + w) * Rate); ++i) both += double(h.left[i]) * h.right[i];
        both /= double(b + w - a) * Rate * double(rms(h.left, a, b + w)) * double(rms(h.right, a, b + w));
        check(std::abs(both) < .5, "The two ears hear different tails");
    }
    Mixer m;
    const auto low = tone(110, 1);
    auto p = placed(low, {0, 0, -2});
    p.reverb = 1;
    m.play(p);
    listen(m, 1);
    m.room(rooms::Tunnel, .3f);
    m.room(rooms::SmallRoom, .3f);
    const auto h = listen(m, 2);
    check(jump(h.left) < 2.f * top(h.left) * 2 * Pi * 110 / Rate, "Changing rooms makes no steps");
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
            if (i % 5 == 0) m.move(last, {1, 0, 0}), m.room(i % 2 ? rooms::Hall : rooms::Street);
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
    Mixer m;
    m.room(rooms::Hall);
    for (int i = 0; i < 64; ++i) {
        const float angle = float(i) * .7f;
        auto p = placed(hiss, {5 * std::cos(angle), 0, 5 * std::sin(angle)});
        p.reverb = 1, p.pitch = 1 + .001f * float(i);
        m.play(p);
    }
    std::vector<float> out(960);
    m.render(out.data(), 480);
    const int before = allocations;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 500; ++i) m.render(out.data(), 480);
    const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
    check(allocations == before, "Rendering allocates nothing");
    check(m.stats().heard == 64, "All 64 are computed");
    std::printf("  64 placed sounds in a hall: %.1f ms per second of sound (%.1f%% of one core)\n", double(ms / 5),
                double(ms / 50));
}
} // namespace

int main() {
    for (const auto& [name, run] : std::initializer_list<std::pair<const char*, void (*)()>>{
             {"clips", clips}, {"plain", plain}, {"directions", directions}, {"movement", movement}, {"crowds", crowds},
             {"made", made}, {"rooms", rooms_}, {"loudness", loudness}, {"files", files}, {"threads", threads}, {"cost", cost}}) {
        std::printf("%s\n", name);
        run();
    }
    if (failures == 0) std::printf("All audio tests passed\n");
    return failures ? 1 : 0;
}
