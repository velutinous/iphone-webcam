// AudioBufferTest: checks the buffer between the iPhone's microphone and the sound card.
// Exit code 0 = all checks passed.

#include <cstdio>
#include <vector>

#include "../engine/AudioBuffer.h"

namespace
{
    int g_failures = 0;

    void Check(const char* name, bool ok)
    {
        if (!ok) ++g_failures;
        printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    }

    std::vector<int16_t> Ramp(size_t frames, int first)
    {
        std::vector<int16_t> samples(frames);
        for (size_t i = 0; i < frames; ++i) samples[i] = static_cast<int16_t>(first + i);
        return samples;
    }

    void Push(AudioBuffer& buffer, const std::vector<int16_t>& samples)
    {
        buffer.Push(reinterpret_cast<const uint8_t*>(samples.data()), samples.size() * 2);
    }

    std::vector<int16_t> Pull(AudioBuffer& buffer, size_t frames)
    {
        std::vector<int16_t> out(frames, 12345); // anything left over would show
        buffer.Pull(out.data(), frames);
        return out;
    }

    bool Silent(const std::vector<int16_t>& samples)
    {
        for (int16_t s : samples) if (s != 0) return false;
        return true;
    }
}

int main()
{
    constexpr size_t Start = AudioBuffer::StartFrames, Max = AudioBuffer::MaxFrames;
    {
        AudioBuffer b;
        Check("silent when empty", Silent(Pull(b, 480)));
        Push(b, Ramp(Start - 1, 1));
        Check("waits for enough sound", Silent(Pull(b, 480)) && b.Buffered() == Start - 1);
        Push(b, Ramp(1, static_cast<int>(Start)));
        Check("then plays in order", Pull(b, 480) == Ramp(480, 1) && Pull(b, 480) == Ramp(480, 481));
    }
    {
        AudioBuffer b;
        Push(b, Ramp(Start, 1));
        auto out = Pull(b, Start + 100);
        Check("runs dry into silence", out[Start - 1] == static_cast<int16_t>(Start) && out[Start] == 0 && out.back() == 0);
        Push(b, Ramp(480, 1));
        Check("buffers again after running dry", Silent(Pull(b, 480)));
    }
    {
        AudioBuffer b;
        Push(b, Ramp(Max, 1));
        Check("keeps up to the limit", b.Buffered() == Max);
        Push(b, Ramp(1, static_cast<int>(Max) + 1));
        Check("skips ahead past the limit", b.Buffered() == Start && Pull(b, 1)[0] == static_cast<int16_t>(Max + 2 - Start));
        Push(b, std::vector<int16_t>(500'000, 7));
        Check("a huge message doesn't pile up", b.Buffered() == Start);
    }
    {
        AudioBuffer b;
        std::vector<uint8_t> odd(Start * 2 + 1, 0);
        b.Push(odd.data(), odd.size());
        b.Push(odd.data(), 1);
        b.Push(nullptr, 0);
        Check("odd bytes are ignored", b.Buffered() == Start);
    }
    {
        AudioBuffer b;
        Push(b, std::vector<int16_t>(Start, -32768));
        float level = b.Level();
        Check("level of the loudest sound", level > 0.99f && level <= 1.0f);
        Check("level starts over once read", b.Level() == 0);
        b.SetMuted(true);
        Push(b, std::vector<int16_t>(480, 20000));
        Check("muted is silent", Silent(Pull(b, 480)) && b.Level() == 0);
        Check("muted sound isn't kept for later", b.Buffered() == 0);
        b.SetMuted(false);
        Push(b, std::vector<int16_t>(Start, 5));
        Check("plays again after muting", Pull(b, 1)[0] == 5);
        b.Clear();
        Check("clear", b.Buffered() == 0 && b.Level() == 0);
    }
    printf(g_failures ? "%d check(s) failed\n" : "All checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
