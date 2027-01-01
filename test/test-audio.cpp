#include <cstdio>
#include <fstream>
#include <gtest/gtest.h>
#include <lib-sfx.hpp>
#include <mixer.hpp>
#include <playlist.hpp>
#include <set>

using namespace audio;

namespace
{

SoundPtr constSound(size_t frames, float value = 0.25f, uint32_t channels = 1)
{
    auto s = std::make_shared<Sound>();
    s->channels = channels;
    s->samples.assign(frames * channels, value);
    return s;
}

std::vector<float> render(Mixer& mixer, size_t frames)
{
    std::vector<float> out(2 * frames, 99.0f);
    mixer.render(out.data(), frames);
    return out;
}

StereoGain gainAt(double x, double y, float height = 0.0f)
{
    return calcStereoGain({.pos = {0.0, 0.0}, .height = height}, {x, y}, {});
}

}  // namespace

TEST(Spatial, PositionDeterminesTracks)
{
    const auto center = gainAt(0, 100);
    EXPECT_NEAR(center.left, center.right, 1e-6f);
    const auto left = gainAt(-100, 0);
    const auto right = gainAt(100, 0);
    EXPECT_GT(left.left, 3.0f * left.right);
    EXPECT_NEAR(left.left, right.right, 1e-6f);
    EXPECT_NEAR(left.right, right.left, 1e-6f);
    EXPECT_GT(left.right, 0.0f);
}

TEST(Spatial, DistanceDeterminesLoudness)
{
    float last = 1.0f;
    for (float d = 60.0f; d < 1000.0f; d += 20.0f)
    {
        const auto g = gainAt(0.6f * d, 0.8f * d);
        const float power = g.left * g.left + g.right * g.right;
        EXPECT_LT(power, last);
        EXPECT_GT(power, 0.0f);
        last = power;
    }
    EXPECT_EQ(gainAt(1000, 0).right, 0.0f);
    EXPECT_EQ(gainAt(5000, 0).right, 0.0f);
    // Zoomed out
    EXPECT_LT(gainAt(50, 0, 400.0f).right, gainAt(50, 0, 20.0f).right);
}

TEST(Spatial, HearingDistanceDampens)
{
    auto powerAt = [](float hearing, double d)
    {
        const auto g =
            calcStereoGain({}, {0.0, d}, {.hearingDistance = hearing});
        return g.left * g.left + g.right * g.right;
    };
    EXPECT_NEAR(powerAt(300, 40), 1.0f, 1e-5f);
    EXPECT_NEAR(powerAt(3000, 40), 1.0f, 1e-5f);
    EXPECT_LT(powerAt(300, 200), 0.5f * powerAt(1000, 200));
    EXPECT_LT(powerAt(1000, 200), powerAt(3000, 200));
    EXPECT_EQ(powerAt(300, 300), 0.0f);
    EXPECT_GT(powerAt(3000, 2900), 0.0f);
    // Invalid config, hearing distance below full distance
    EXPECT_EQ(powerAt(20, 20), 0.0f);
    EXPECT_GT(powerAt(20, 5), 0.0f);
}

TEST(Spatial, PreciseFarFromWorldCenter)
{
    const auto g = calcStereoGain(
        {.pos = {1e9, 1e9}, .height = 0.0f}, {1e9 + 100.0, 1e9}, {});
    EXPECT_NEAR(g.right, gainAt(100, 0).right, 1e-6f);
}

TEST(Mixer, ParallelSoundsAreAdded)
{
    Mixer mixer({});
    mixer.play({.sound = constSound(1000, 0.1f), .bus = Bus::Ui});
    mixer.play({.sound = constSound(300, 0.2f), .bus = Bus::Ui});
    const auto out = render(mixer, 1200);
    EXPECT_NEAR(out[0], 0.3f, 1e-6f);
    EXPECT_NEAR(out[2 * 299 + 1], 0.3f, 1e-6f);
    EXPECT_NEAR(out[2 * 300], 0.1f, 1e-6f);
    EXPECT_NEAR(out[2 * 999 + 1], 0.1f, 1e-6f);
    EXPECT_EQ(out[2 * 1000], 0.0f);
    EXPECT_EQ(mixer.getVoiceCount(), 0u);
}

TEST(Mixer, StereoSoundsKeepTheirTracks)
{
    auto s = std::make_shared<Sound>();
    s->channels = 2;
    s->samples = {0.1f, 0.5f, 0.1f, 0.5f};
    Mixer mixer({});
    mixer.play({.sound = s, .bus = Bus::Ambience});
    const auto out = render(mixer, 2);
    EXPECT_NEAR(out[2], 0.1f, 1e-6f);
    EXPECT_NEAR(out[3], 0.5f, 1e-6f);

    // but are mono with a position
    mixer.play({.sound = s, .pos = glm::dvec2{0.0, 0.0}});
    const auto sfx = render(mixer, 2);
    EXPECT_NEAR(sfx[0], 0.3f * std::sqrt(0.5f), 1e-5f);
    EXPECT_NEAR(sfx[0], sfx[1], 1e-6f);
}

TEST(Mixer, PlayingSoundsFollowTheCamera)
{
    Mixer mixer({});
    mixer.play({.sound = constSound(48000), .pos = glm::dvec2{100.0, 0.0}});
    auto out = render(mixer, 512);
    EXPECT_LT(out[1022], out[1023]);
    mixer.setListener({.pos = {200.0, 0.0}});
    out = render(mixer, 512);
    EXPECT_GT(out[1022], out[1023]);
    // No jumps, they would be audible
    for (size_t i = 2; i < out.size(); ++i)
    {
        EXPECT_LT(std::fabs(out[i] - out[i - 2]), 0.002f);
    }
}

TEST(Mixer, StopFadesOutLoop)
{
    Mixer mixer({});
    const auto id =
        mixer.play({.sound = constSound(10), .bus = Bus::Ui, .loop = true});
    EXPECT_NE(id, 0u);
    render(mixer, 1000);
    EXPECT_EQ(mixer.getVoiceCount(), 1u);
    mixer.stop(id, 0.01f);
    const auto out = render(mixer, 1000);
    EXPECT_NEAR(out[2 * 240], 0.125f, 0.01f);
    EXPECT_EQ(out[2 * 481], 0.0f);
    EXPECT_EQ(mixer.getVoiceCount(), 0u);
}

TEST(Mixer, LoopFadesInAndMoves)
{
    Mixer mixer({});
    const auto id = mixer.play({.sound = constSound(100),
                                .loop = true,
                                .fadeInSec = 0.01f,
                                .pos = glm::dvec2{-100.0, 0.0}});
    auto out = render(mixer, 1024);
    EXPECT_LT(out[0], 0.001f);
    EXPECT_NEAR(out[2 * 240], 0.5f * out[2 * 600], 0.005f);
    EXPECT_GT(out[2 * 1000], out[2 * 1000 + 1]);
    mixer.setPosition(id, {100.0, 0.0});
    out = render(mixer, 1024);
    EXPECT_LT(out[2 * 1000], out[2 * 1000 + 1]);
    EXPECT_EQ(mixer.getVoiceCount(), 1u);
    // Also while still fading in
    const auto id2 = mixer.play(
        {.sound = constSound(100), .loop = true, .fadeInSec = 1.0f});
    render(mixer, 100);
    mixer.stop(id);
    mixer.stop(id2);
    render(mixer, 4800);
    EXPECT_EQ(mixer.getVoiceCount(), 0u);
}

TEST(Mixer, PitchAndStart)
{
    auto ramp = std::make_shared<Sound>();
    for (int i = 0; i < 100; ++i)
    {
        ramp->samples.push_back(0.005f * (float)i);
    }
    Mixer mixer({});
    mixer.play({.sound = ramp, .bus = Bus::Ui, .pitch = 1.25f});
    auto out = render(mixer, 100);
    EXPECT_NEAR(out[2 * 10], 0.0625f, 1e-5f);
    EXPECT_NEAR(out[2 * 79], 0.005f * 98.75f, 1e-5f);
    EXPECT_EQ(out[2 * 80], 0.0f);

    mixer.play({.sound = ramp,
                .bus = Bus::Ui,
                .loop = true,
                .pitch = 0.5f,
                .start = 0.5f});
    out = render(mixer, 300);
    EXPECT_NEAR(out[0], 0.25f, 1e-5f);
    EXPECT_NEAR(out[2 * 11], 0.2775f, 1e-5f);
    EXPECT_NEAR(out[2 * 110], 0.025f, 1e-5f);  // second round
    EXPECT_EQ(mixer.getVoiceCount(), 1u);
}

TEST(Mixer, VoiceLimitKeepsLoudSounds)
{
    Mixer mixer({.maxVoices = 2});
    auto playAt = [&](double y)
    {
        mixer.play({.sound = constSound(100000, 0.1f),
                    .pos = glm::dvec2{0.0, y}});
    };
    mixer.play({.sound = constSound(100000, 0.0f), .bus = Bus::Ui});
    playAt(900.0);
    playAt(10.0);   // replaces the far one, not the silent ui sound
    playAt(500.0);  // too quiet
    const auto out = render(mixer, 10);
    EXPECT_EQ(mixer.getVoiceCount(), 2u);
    EXPECT_NEAR(out[0], 0.1f * std::sqrt(0.5f), 1e-3f);
}

TEST(Mixer, NeverExceedsRange)
{
    Mixer mixer({});
    for (int i = 0; i < 50; ++i)
    {
        mixer.play({.sound = constSound(1000, 1.0f), .bus = Bus::Ui});
    }
    for (const float s : render(mixer, 1000))
    {
        EXPECT_LE(s, 1.0f);
        EXPECT_GT(s, 0.9f);
    }
}

TEST(Mixer, Volumes)
{
    Mixer mixer({});
    mixer.setMasterVolume(0.5f);
    mixer.setBusVolume(Bus::Ui, 0.5f);
    mixer.play({.sound = constSound(100, 0.4f), .bus = Bus::Ui});
    EXPECT_NEAR(render(mixer, 10)[0], 0.1f, 1e-6f);
}

TEST(Sound, LoadsAndResamplesWav)
{
    // 0.5 s mono, 16 bit, 24 kHz
    const std::string path = testing::TempDir() + "sphy-test-audio.wav";
    constexpr uint32_t rate = 24000;
    constexpr uint32_t bytes = rate;
    {
        std::ofstream f(path, std::ios::binary);
        auto put = [&f](auto v) { f.write((const char*)&v, sizeof(v)); };
        f << "RIFF";
        put(uint32_t(36 + bytes));
        f << "WAVEfmt ";
        put(uint32_t(16));
        put(uint16_t(1));
        put(uint16_t(1));
        put(rate);
        put(uint32_t(rate * 2));
        put(uint16_t(2));
        put(uint16_t(16));
        f << "data";
        put(bytes);
        for (uint32_t i = 0; i < bytes / 2; ++i)
        {
            put(int16_t(16384));
        }
    }
    const auto s = loadSound("test", path, false);
    std::remove(path.c_str());
    ASSERT_TRUE(s);
    EXPECT_EQ(s->channels, 1u);
    EXPECT_NEAR((double)s->frames(), 0.5 * kSampleRate, 10.0);
    EXPECT_NEAR(s->samples[s->samples.size() / 2], 0.5f, 0.01f);
    EXPECT_FALSE(loadSound("missing", path));
}

TEST(Sound, NormalizedToSameLoudness)
{
    auto tone = [](float amplitude, uint32_t channels)
    {
        Sound s;
        s.channels = channels;
        for (int i = 0; i < 24000; ++i)
        {
            const float v = amplitude * std::sin(i * 6.2832f * 997 / 48000);
            s.samples.insert(s.samples.end(), channels, v);
        }
        return s;
    };
    // The K-weighting is 0.69 dB at 997 Hz, a full scale sine -3.01 dB
    EXPECT_NEAR(measureLoudness(tone(1.0f, 1)), -2.32f, 0.1f);
    EXPECT_NEAR(measureLoudness(tone(1.0f, 2)), -2.32f, 0.1f);

    for (const float amplitude : {0.03f, 0.2f, 1.0f})
    {
        const Sound original = tone(amplitude, 2);
        Sound s = original;
        normalizeLoudness(s);
        EXPECT_NEAR(measureLoudness(s), kTargetLoudness, 0.01f);
        // Same shape, only one factor
        const float factor = s.samples[20] / original.samples[20];
        EXPECT_NEAR(s.samples[9000], factor * original.samples[9000], 1e-5f);
    }

    Sound silence;
    silence.samples.assign(1000, 0.0f);
    normalizeLoudness(silence);
    EXPECT_EQ(silence.samples[500], 0.0f);
}

TEST(Mixer, LevelScalesPlayingSound)
{
    Mixer mixer({});
    const auto id = mixer.play(
        {.sound = constSound(100), .volume = 0.8f, .level = 0.5f, .loop = true});
    EXPECT_NEAR(render(mixer, 512)[2 * 500], 0.25f * 0.4f, 1e-5f);
    mixer.setLevel(id, 1.0f);
    const auto out = render(mixer, 1024);
    // Without a jump
    EXPECT_NEAR(out[2 * 128], 0.25f * 0.6f, 1e-3f);
    EXPECT_NEAR(out[2 * 1000], 0.25f * 0.8f, 1e-5f);
    mixer.setLevel(id, 0.0f);
    EXPECT_EQ(render(mixer, 1024)[2 * 1000], 0.0f);
    EXPECT_EQ(mixer.getVoiceCount(), 1u);  // may get louder again
}

TEST(SfxRef, FromYaml)
{
    con::ItemLib<gobj::Sfx> lib;
    const auto shot = lib.addItem("shot", {});
    const YAML::Node node = YAML::Load("sfx-a: shot\n"
                                       "sfx-b: {name: shot, volume: 0.25, variation: 0.5}\n"
                                       "sfx-c: {name: shot, volume: -1}\n"
                                       "sfx-d: {name: missing}\n");
    auto get = [&](const char* key)
    { return gobj::SfxRef::fromYaml(node, key, lib); };
    EXPECT_EQ(get("sfx-a").sfx, shot);
    EXPECT_EQ(get("sfx-a").volume, 1.0f);
    EXPECT_EQ(get("sfx-b").sfx, shot);
    EXPECT_EQ(get("sfx-b").volume, 0.25f);
    EXPECT_EQ(get("sfx-b").variation, 0.5f);
    EXPECT_EQ(get("sfx-a").variation, 1.0f);
    EXPECT_EQ(get("sfx-c").volume, 0.0f);
    EXPECT_FALSE(get("sfx-d").sfx.isValid());
    EXPECT_FALSE(get("sfx-none").sfx.isValid());
}

TEST(Mixer, MusicAndVoiceHaveOwnVolumes)
{
    Mixer mixer({});
    mixer.setMasterVolume(0.5f);
    mixer.setBusVolume(Bus::Music, 0.5f);
    mixer.setBusVolume(Bus::Voice, 0.0f);
    mixer.play({.sound = constSound(1000, 0.4f), .bus = Bus::Music});
    mixer.play({.sound = constSound(1000, 0.4f), .bus = Bus::Voice});
    EXPECT_NEAR(render(mixer, 100)[0], 0.1f, 1e-6f);
}

TEST(Playlist, AllTracksBeforeRepetition)
{
    std::minstd_rand rng(1);
    Playlist list;
    EXPECT_EQ(list.next(rng), "");
    list.setTracks({"a", "b", "c", "d"});
    std::string last;
    std::set<std::vector<std::string>> orders;
    for (int round = 0; round < 50; ++round)
    {
        std::vector<std::string> order;
        for (int i = 0; i < 4; ++i)
        {
            order.push_back(list.next(rng));
            EXPECT_NE(order.back(), last);
            last = order.back();
        }
        EXPECT_EQ(std::set<std::string>(order.begin(), order.end()).size(), 4u);
        orders.insert(order);
    }
    EXPECT_GT(orders.size(), 5u);

    list.setTracks({"a", "b"});
    list.remove("b");
    EXPECT_EQ(list.next(rng), "a");
    EXPECT_EQ(list.next(rng), "a");  // no other one
    list.remove("a");
    EXPECT_TRUE(list.empty());
}
