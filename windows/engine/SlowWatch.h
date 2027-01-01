#pragma once

// Says when an effect makes the picture jerky: less than 20 pictures a second for 10 seconds in a row.
class SlowWatch
{
public:
    // seconds: since the last call; fps: in that time; busy: the effect is on and takes most of the time.
    bool Update(double seconds, double fps, bool busy)
    {
        m_slow = busy && fps < 20 ? m_slow + seconds : 0;
        return m_slow >= 10 - 1e-6;
    }

private:
    double m_slow = 0;
};
