#include "gc.h"

#include <algorithm>

namespace dragon {

void GcHeap::collect(const std::function<void(const std::function<void(GcObject*)>&)>& traceRoots) {
    std::vector<GcObject*> grayStack;

    auto mark = [&](GcObject* obj) {
        if (!obj || obj->marked) return;
        obj->marked = true;
        grayStack.push_back(obj);
    };

    traceRoots(mark);

    while (!grayStack.empty()) {
        GcObject* obj = grayStack.back();
        grayStack.pop_back();
        obj->trace(mark);
    }

    GcObject** cur = &head_;
    while (*cur) {
        GcObject* obj = *cur;
        if (!obj->marked) {
            *cur = obj->next;
            bytesAllocated_ -= std::min(bytesAllocated_, obj->approxSize());
            if (liveObjects_ > 0) liveObjects_--;
            totalReclaimed_++;
            delete obj;
        } else {
            obj->marked = false;
            cur = &obj->next;
        }
    }

    totalCollections_++;
    nextGc_ = std::max<size_t>(65536, bytesAllocated_ * 2);
}

void GcHeap::freeAll() {
    while (head_) {
        GcObject* next = head_->next;
        delete head_;
        head_ = next;
    }
    liveObjects_ = 0;
    bytesAllocated_ = 0;
}

} // namespace dragon
