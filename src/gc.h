#ifndef DRAGON_GC_H
#define DRAGON_GC_H

#include <cstddef>
#include <functional>
#include <vector>

namespace dragon {

class GcObject {
public:
    virtual ~GcObject() = default;
    virtual size_t approxSize() const { return sizeof(*this); }
    virtual void trace(const std::function<void(GcObject*)>& markFn) = 0;

    bool marked = false;
    GcObject* next = nullptr;
};

struct GcStats {
    size_t liveObjects = 0;
    size_t bytesAllocated = 0;
    size_t peakBytesAllocated = 0;
    size_t nextGcThreshold = 4096;
    size_t totalAllocations = 0;
    size_t totalCollections = 0;
    size_t totalReclaimedObjects = 0;
};

class GcHeap {
public:
    explicit GcHeap(size_t initialThreshold = 65536)
        : nextGc_(initialThreshold) {}

    ~GcHeap() {
        freeAll();
    }

    GcHeap(const GcHeap&) = delete;
    GcHeap& operator=(const GcHeap&) = delete;

    template <typename T, typename... Args>
    T* allocate(Args&&... args) {
        T* obj = new T(std::forward<Args>(args)...);
        obj->next = head_;
        head_ = obj;
        liveObjects_++;
        totalAllocations_++;
        bytesAllocated_ += obj->approxSize();
        if (bytesAllocated_ > peakBytesAllocated_) {
            peakBytesAllocated_ = bytesAllocated_;
        }
        return obj;
    }

    bool shouldCollect() const {
        return bytesAllocated_ >= nextGc_;
    }

    void collect(const std::function<void(const std::function<void(GcObject*)>&)>& traceRoots);
    void freeAll();

    GcStats stats() const {
        return GcStats{liveObjects_, bytesAllocated_, peakBytesAllocated_, nextGc_,
                       totalAllocations_, totalCollections_, totalReclaimed_};
    }

private:
    GcObject* head_ = nullptr;
    size_t liveObjects_ = 0;
    size_t bytesAllocated_ = 0;
    size_t peakBytesAllocated_ = 0;
    size_t nextGc_;
    size_t totalAllocations_ = 0;
    size_t totalCollections_ = 0;
    size_t totalReclaimed_ = 0;
};

} // namespace dragon

#endif // DRAGON_GC_H
