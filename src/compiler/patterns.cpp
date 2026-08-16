#include "patterns.hpp"
#include <map>
#include <string_view>

namespace rook {
namespace {
// Each row is the conjunction of its columns. A null cell matches any value.
using Row = std::vector<const Pattern*>;
using Matrix = std::vector<Row>;

void append(Row& row, const Pattern& pattern) {
    for (const auto& field : pattern.fields)
        row.push_back(field.key.empty() ? nullptr : &field);
}

// Split only on constructors mentioned by a pattern. In particular, a
// wildcard on a recursive enum never expands the enum on its own.
Coverage covers(const Matrix& rows, size_t& budget, int depth) {
    if (rows.empty()) return Coverage::Partial;
    if (depth > 256) return Coverage::TooComplex;
    const auto width = rows.front().size();
    size_t column = width;
    for (const auto& row : rows) {
        auto cell = std::ranges::find_if(row, [](auto* p) { return p; });
        if (cell == row.end()) return Coverage::Complete;
        column = std::min(column, size_t(cell - row.begin()));
    }
    std::map<std::string_view, const Pattern*> heads;
    for (const auto& row : rows)
        if (auto* head = row[column]) heads.emplace(head->key, head);

    auto split = [&](const Pattern* choice) {
        Matrix next;
        const size_t cost = width + (choice ? choice->fields.size() : 0);
        for (const auto& row : rows) {
            if (!budget) return Coverage::TooComplex;
            --budget;
            auto* head = row[column];
            if (head && (!choice || head->key != choice->key)) continue;
            if (cost > budget) return Coverage::TooComplex;
            budget -= cost;
            auto& child = next.emplace_back();
            child.reserve(cost - 1);
            child.insert(child.end(), row.begin(), row.begin() + column);
            child.insert(child.end(), row.begin() + column + 1, row.end());
            if (head)
                append(child, *head);
            else if (choice)
                child.resize(child.size() + choice->fields.size(), nullptr);
        }
        return covers(next, budget, depth + 1);
    };
    // For an unmentioned constructor only wildcard rows apply. If they
    // cover the remaining columns, they also cover every named constructor.
    if (heads.size() != heads.begin()->second->choices) return split(nullptr);
    for (auto& [_, choice] : heads) {
        auto result = split(choice);
        if (result != Coverage::Complete) return result;
    }
    return Coverage::Complete;
}
} // namespace

Coverage payloadCoverage(const std::vector<Pattern>& rows) {
    Matrix matrix;
    for (const auto& pattern : rows)
        append(matrix.emplace_back(), pattern);
    // Overlapping patterns can require exponentially many splits. Stay
    // conservative on very complex matches and require a fallback arm.
    size_t budget = 1'000'000;
    return covers(matrix, budget, 0);
}
} // namespace rook
