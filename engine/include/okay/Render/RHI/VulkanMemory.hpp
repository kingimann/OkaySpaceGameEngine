#pragma once
// ---------------------------------------------------------------------------
// The bookkeeping of the Vulkan device's memory sub-allocator (RHI/VulkanDevice.cpp), kept free of
// Vulkan so it is tested on every machine (tests/test_rhi_vulkan.cpp runs it before it looks for a
// driver). Vulkan limits how many vkAllocateMemory calls a program may make (maxMemoryAllocationCount
// can be as low as 4096), so the device takes large blocks and hands out ranges of them:
//
//   RangeAllocator   one block: a list of free ranges sorted by offset. Alloc takes the first range
//                    that fits the size at the alignment asked (first fit; the bytes skipped for the
//                    alignment stay free); Free puts a range back and joins it with free neighbours,
//                    so a block whose ranges are all freed is one free range again.
//
// Written by us (a first-fit free list is a textbook allocator); no code from any memory allocator
// library.
// ---------------------------------------------------------------------------
#include <cstdint>
#include <vector>

namespace okay {
namespace rhi {

class RangeAllocator {
public:
    explicit RangeAllocator(std::uint64_t size = 0) { Reset(size); }
    void Reset(std::uint64_t size) {
        m_size = size; m_used = 0; m_free.clear();
        if (size) m_free.push_back(Range{0, size});
    }
    /// A range of `size` bytes whose offset is a multiple of `align` (a power of two, or 0 / 1 for none). False when no
    /// free range fits.
    bool Alloc(std::uint64_t size, std::uint64_t align, std::uint64_t& offset) {
        if (size == 0) size = 1;
        if (align < 1) align = 1;
        for (std::size_t i = 0; i < m_free.size(); ++i) {
            const Range r = m_free[i];
            const std::uint64_t at = (r.offset + align - 1) / align * align;
            if (at < r.offset || at + size < at || at + size > r.offset + r.size) continue;
            // The range splits into what lies before `at` (kept for the alignment gap) and what lies after the allocation.
            const Range before{r.offset, at - r.offset}, after{at + size, r.offset + r.size - (at + size)};
            m_free.erase(m_free.begin() + (std::ptrdiff_t)i);
            std::size_t put = i;
            if (before.size) m_free.insert(m_free.begin() + (std::ptrdiff_t)put++, before);
            if (after.size) m_free.insert(m_free.begin() + (std::ptrdiff_t)put, after);
            offset = at;
            m_used += size;
            return true;
        }
        return false;
    }
    /// Give back a range made by Alloc (the same offset and size).
    void Free(std::uint64_t offset, std::uint64_t size) {
        if (size == 0) size = 1;
        std::size_t i = 0;
        while (i < m_free.size() && m_free[i].offset < offset) ++i;
        m_free.insert(m_free.begin() + (std::ptrdiff_t)i, Range{offset, size});
        if (i + 1 < m_free.size() && m_free[i].offset + m_free[i].size == m_free[i + 1].offset) {   // join the next
            m_free[i].size += m_free[i + 1].size;
            m_free.erase(m_free.begin() + (std::ptrdiff_t)i + 1);
        }
        if (i > 0 && m_free[i - 1].offset + m_free[i - 1].size == m_free[i].offset) {             // join the previous
            m_free[i - 1].size += m_free[i].size;
            m_free.erase(m_free.begin() + (std::ptrdiff_t)i);
        }
        m_used = m_used >= size ? m_used - size : 0;
    }
    std::uint64_t Size() const { return m_size; }
    std::uint64_t Used() const { return m_used; }   ///< bytes handed out (alignment gaps not counted)
    bool Empty() const { return m_free.size() == 1 && m_free[0].offset == 0 && m_free[0].size == m_size; }
    std::size_t FreeRanges() const { return m_free.size(); }

private:
    struct Range { std::uint64_t offset, size; };
    std::uint64_t m_size = 0, m_used = 0;
    std::vector<Range> m_free;   // sorted by offset, never touching (joined)
};

} // namespace rhi
} // namespace okay
