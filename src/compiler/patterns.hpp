#pragma once

#include <algorithm>
#include <string>
#include <vector>

namespace rook {
// The shape of a type-checked pattern. Bindings and '_' have an empty key.
// A tuple has one constructor, a Bool has two, and Int and String are open.
struct Pattern {
    std::string key;
    size_t choices = 0;
    std::vector<Pattern> fields{};
    bool unrestricted() const {
        return std::ranges::all_of(fields, [](auto& field) { return field.key.empty(); });
    }
};

// The rows all match the same outer variant or tuple. Together, do their
// nested patterns cover every possible combination of fields?
enum class Coverage { Partial, Complete, TooComplex };
Coverage payloadCoverage(const std::vector<Pattern>& rows);
} // namespace rook
