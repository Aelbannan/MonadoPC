// Frame heaps (mem_frameHeap.h) and allocators (mem_allocator.h).
//
// A frame heap hands out memory from both of its ends and frees it all at once,
// or back to a recorded state. Its header is at the start of its memory.

// Before the SDK, which includes it inside of extern "C"
#include <types.h>

#include <revolution/MEM.h>
#include <revolution/OS.h>

#include <cstring>

namespace {

constexpr u32 FRAME_HEAP_MAGIC = FOURCC('F', 'R', 'M', 'H');

struct FrameHeap {
    MEMiHeapHead common;
    MEMiFrmHeapHead frame;
};
static_assert(sizeof(FrameHeap) == MEM_FRM_HEAP_MIN_SIZE,
              "the header must match the sizes that the game computes");

class HeapLock {
public:
    explicit HeapLock(MEMiHeapHead* heap) : mHeap(heap) { LockHeap(mHeap); }
    ~HeapLock() { UnlockHeap(mHeap); }

    HeapLock(const HeapLock&) = delete;
    HeapLock& operator=(const HeapLock&) = delete;

private:
    MEMiHeapHead* mHeap;
};

MEMiFrmHeapHead& frameOf(MEMiHeapHead* heap) {
    return reinterpret_cast<FrameHeap*>(heap)->frame;
}

// Space left between two pointers, or 0 if they have passed each other.
u32 spaceBetween(const u8* start, const u8* end) {
    return start < end ? static_cast<u32>(end - start) : 0;
}

void* allocFromHead(MEMiHeapHead* heap, u32 size, u32 align) {
    MEMiFrmHeapHead& frame = frameOf(heap);
    u8* start = static_cast<u8*>(ROUND_UP_PTR(frame.head, align));
    if (start > frame.tail || size > spaceBetween(start, frame.tail)) {
        return nullptr;
    }

    u8* end = start + size;
    FillAllocMemory(heap, frame.head, spaceBetween(frame.head, end));
    frame.head = end;
    return start;
}

void* allocFromTail(MEMiHeapHead* heap, u32 size, u32 align) {
    MEMiFrmHeapHead& frame = frameOf(heap);
    if (size > spaceBetween(frame.head, frame.tail)) {
        return nullptr;
    }

    u8* start = static_cast<u8*>(ROUND_DOWN_PTR(frame.tail - size, align));
    if (start < frame.head) {
        return nullptr;
    }

    FillAllocMemory(heap, start, spaceBetween(start, frame.tail));
    frame.tail = start;
    return start;
}

} // namespace

extern "C" {

// The SDK also keeps a list of all heaps, for MEMFindContainHeap. The game does
// not use that function, so there is no list here.
MEMiHeapHead* MEMCreateFrmHeapEx(void* start, u32 size, u16 opt) {
    // The header has pointers, which the PC wants aligned to 8
    u8* heapStart =
        static_cast<u8*>(ROUND_UP_PTR(start, alignof(FrameHeap)));
    u8* heapEnd =
        static_cast<u8*>(ROUND_DOWN_PTR(static_cast<u8*>(start) + size, 4));
    if (spaceBetween(heapStart, heapEnd) < sizeof(FrameHeap)) {
        return nullptr;
    }

    FrameHeap* heap = reinterpret_cast<FrameHeap*>(heapStart);
    std::memset(heap, 0, sizeof(FrameHeap));
    heap->common.magic = FRAME_HEAP_MAGIC;
    heap->common.start = heapStart + sizeof(FrameHeap);
    heap->common.end = heapEnd;
    heap->common.list.offset = offsetof(MEMiHeapHead, link);
    SetOptForHeap(&heap->common, opt);
    OSInitMutex(&heap->common.mutex);
    heap->frame.head = heap->common.start;
    heap->frame.tail = heap->common.end;
    return &heap->common;
}

MEMiHeapHead* MEMDestroyFrmHeap(MEMiHeapHead* heap) {
    heap->magic = 0;
    return heap;
}

// A negative alignment allocates from the end.
void* MEMAllocFromFrmHeapEx(MEMiHeapHead* heap, u32 size, s32 align) {
    size = ROUND_UP(size != 0 ? size : 1, 4);
    // The sizes are rounded to 4, so keep blocks usable for pointers
    const u32 hostAlign = MAX(static_cast<u32>(__abs(align)),
                              static_cast<u32>(alignof(void*)));

    HeapLock lock(heap);
    return align >= 0 ? allocFromHead(heap, size, hostAlign)
                      : allocFromTail(heap, size, hostAlign);
}

void MEMFreeToFrmHeap(MEMiHeapHead* heap, u32 flags) {
    HeapLock lock(heap);
    MEMiFrmHeapHead& frame = frameOf(heap);

    if (flags & MEM_FRM_HEAP_FREE_TO_HEAD) {
        frame.head = heap->start;
        frame.states = nullptr;
    }
    if (flags & MEM_FRM_HEAP_FREE_TO_TAIL) {
        // The recorded states must not bring the freed blocks back
        for (MEMiFrmHeapState* state = frame.states; state != nullptr;
             state = state->next) {
            state->tail = heap->end;
        }
        frame.tail = heap->end;
    }
}

u32 MEMGetAllocatableSizeForFrmHeapEx(MEMiHeapHead* heap, s32 align) {
    const u32 hostAlign = MAX(static_cast<u32>(__abs(align)),
                              static_cast<u32>(alignof(void*)));

    HeapLock lock(heap);
    const MEMiFrmHeapHead& frame = frameOf(heap);
    return spaceBetween(static_cast<u8*>(ROUND_UP_PTR(frame.head, hostAlign)),
                        frame.tail);
}

// The state is stored in the heap itself, and freeing to it frees it as well.
BOOL MEMRecordStateForFrmHeap(MEMiHeapHead* heap, u32 id) {
    HeapLock lock(heap);
    MEMiFrmHeapHead& frame = frameOf(heap);
    u8* const head = frame.head;

    auto* state = static_cast<MEMiFrmHeapState*>(allocFromHead(
        heap, sizeof(MEMiFrmHeapState), alignof(MEMiFrmHeapState)));
    if (state == nullptr) {
        return FALSE;
    }

    state->id = id;
    state->head = head;
    state->tail = frame.tail;
    state->next = frame.states;
    frame.states = state;
    return TRUE;
}

// ID 0 stands for the last state that was recorded.
BOOL MEMFreeByStateToFrmHeap(MEMiHeapHead* heap, u32 id) {
    HeapLock lock(heap);
    MEMiFrmHeapHead& frame = frameOf(heap);

    MEMiFrmHeapState* state = frame.states;
    if (id != 0) {
        while (state != nullptr && state->id != id) {
            state = state->next;
        }
    }
    if (state == nullptr) {
        return FALSE;
    }

    frame.head = state->head;
    frame.tail = state->tail;
    frame.states = state->next;
    return TRUE;
}

void* MEMAllocFromAllocator(MEMAllocator* allocator, u32 size) {
    return allocator->funcs->allocFunc(allocator, size);
}

void MEMFreeToAllocator(MEMAllocator* allocator, void* block) {
    allocator->funcs->freeFunc(allocator, block);
}

} // extern "C"
