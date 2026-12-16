#pragma once
#include "agg_basics.h"
#include <vector>

// Private subset used by the curve and stroke generators.
namespace nui_agg23 { namespace agg {
template<class T, unsigned BlockShift = 6>
class pod_deque {
public:
    using value_type = T;
    unsigned size() const { return static_cast<unsigned>(values_.size()); }
    void remove_all() { values_.clear(); }
    void remove_last() { if (!values_.empty()) values_.pop_back(); }
    void add(const T& value) { values_.push_back(value); }
    T& operator[](unsigned i) { return values_[i]; }
    const T& operator[](unsigned i) const { return values_[i]; }
    const T& prev(unsigned i) const { return values_[i ? i - 1 : size() - 1]; }
    const T& curr(unsigned i) const { return values_[i]; }
    const T& next(unsigned i) const { return values_[i + 1 == size() ? 0 : i + 1]; }
private:
    std::vector<T> values_;
};
}}
