#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <utility>

inline uint64_t NextOverlayId()
{
    static std::atomic<uint64_t> last{ 0 };
    return ++last;
}

// What the app lays over the finished picture: text, logos, a "Be right back" cover. Always covers the
// whole output, so if its size is another one (the format just changed) it is stretched.
struct OverlayImage
{
    uint64_t id = NextOverlayId(); // never 0; another one for every picture, also when the memory is used again
    uint32_t width = 0, height = 0;
    std::unique_ptr<uint32_t[]> bgra; // premultiplied alpha, no gaps between rows
    // Compared with the picture that has the id "after", only these rows are different (0 = compared with none).
    // A clock changes a few rows of a 4K picture, and sending all of it to the graphics card takes a while.
    uint64_t after = 0;
    uint32_t firstRow = 0, endRow = 0;
};

// Hands the newest overlay from the app to the frame thread. Any thread may call any function.
class OverlaySlot
{
public:
    static constexpr int32_t MaxWidth = 3840, MaxHeight = 2160;

    // Copies the picture; null or 0x0 = none. Returns false and changes nothing if the arguments make no
    // sense or there isn't enough memory.
    bool Set(const uint8_t* bgra, int32_t width, int32_t height, int32_t stride)
    {
        const bool clear = !bgra || (width == 0 && height == 0);
        if (!clear && (width < 1 || height < 1 || width > MaxWidth || height > MaxHeight || stride < width * 4)) return false;

        std::lock_guard writing(m_writeLock);
        std::shared_ptr<OverlayImage> image;
        if (!clear)
        {
            // Getting and freeing up to 33 MB takes far longer than the copy, so moving overlays take turns
            // with two pictures. Nobody can get hold of the spare one any more, so 1 can't become 2 again.
            if (m_spare && m_spare.use_count() == 1 && m_spare->width == uint32_t(width) && m_spare->height == uint32_t(height))
            {
                std::atomic_thread_fence(std::memory_order_acquire); // the frame thread is really done reading
                image = std::move(m_spare);
                image->id = NextOverlayId();
            }
            else
            {
                m_spare.reset();
                try
                {
                    image = std::make_shared<OverlayImage>();
                    image->bgra = std::make_unique_for_overwrite<uint32_t[]>(size_t(width) * height);
                }
                catch (const std::bad_alloc&) { return false; }
                image->width = width;
                image->height = height;
            }
            const size_t row = size_t(width) * 4;
            if (size_t(stride) == row) memcpy(image->bgra.get(), bgra, row * height);
            else for (int32_t y = 0; y < height; ++y) memcpy(&image->bgra[size_t(y) * width], bgra + size_t(y) * stride, row);
            image->after = 0;
            const std::shared_ptr<const OverlayImage> before = Get(); // only this function changes it
            if (before && before->width == image->width && before->height == image->height)
            {
                auto same = [&](uint32_t y) { return memcmp(&image->bgra[size_t(y) * width], &before->bgra[size_t(y) * width], row) == 0; };
                uint32_t first = 0, end = image->height;
                while (first < end && same(first)) ++first;
                while (end > first && same(end - 1)) --end;
                if (first == end) // nothing new
                {
                    m_spare = std::move(image);
                    return true;
                }
                image->after = before->id;
                image->firstRow = first;
                image->endRow = end;
            }
        }
        {
            std::lock_guard lock(m_lock);
            m_current.swap(image);
        }
        m_spare = clear ? nullptr : std::move(image);
        return true;
    }

    std::shared_ptr<const OverlayImage> Get()
    {
        std::lock_guard lock(m_lock);
        return m_current;
    }

private:
    std::mutex m_writeLock; // held while copying; the frame thread never waits for it
    std::shared_ptr<OverlayImage> m_spare; // the one before m_current
    std::mutex m_lock;
    std::shared_ptr<OverlayImage> m_current;
};
