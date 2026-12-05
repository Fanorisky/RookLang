#include "compiler.hpp"
#include "rook/vm.hpp"
#include <algorithm>
#include <set>

namespace rook {
namespace {
using namespace ast;
constexpr auto report = reportName, blocked = "$blocked";

// The library that reads a file may use these besides the pure computations.
bool harmless(int64_t op) {
    return pureBuiltin(op) || op == CV_StdHash || op == CV_StdBytesFromRawString ||
           (op >= CV_StdPathJoin && op <= CV_StdPathExtension) ||
           (op >= CV_StdJsonTokens && op <= CV_StdDecodeUtf8) ||
           (op >= CV_StdTextFind && op <= CV_StdFmod) || op == CV_StdSha256 ||
           op == CV_StdHmacSha256 || (op >= CV_StdBase64Encode && op <= CV_StdHexDecode);
}
CvValue collect(CvContext* ctx, const CvValue* args, int, void* data) {
    auto& reports = *static_cast<std::vector<std::vector<std::string>>*>(data);
    auto& texts = reports.emplace_back();
    for (int64_t i = 0; i < cv_length(args[0]).i; ++i)
        texts.push_back(display(*ctx, cv_get(args[0], i)));
    return cv_void();
}
CvValue refuse(CvContext*, const CvValue*, int, void* message) {
    throw std::runtime_error(static_cast<const char*>(message));
}
} // namespace

void Compilation::addContents(const std::vector<AssetUse>& uses,
                              const std::vector<std::string>& texts) {
    std::string code = "extern fn report(found: [String])\nfn main() {\n";
    std::map<std::string, std::string> names{{"report", report}};
    for (size_t i = 0; i < uses.size(); ++i) {
        const auto n = std::to_string(i);
        const auto base = baseName(uses[i].check);
        names.emplace("C" + n + "_", base);
        code += "report(C" + n + "_";
        auto arguments = typeArguments(uses[i].check);
        for (size_t j = 0; j < arguments.size(); ++j) {
            const auto type = "T" + n + "_" + std::to_string(j) + "_";
            names.emplace(type, arguments[j]);
            code += (j ? ", " : "<") + type;
        }
        code += std::string(arguments.empty() ? "" : ">") + "(\"\", \"\"))\n";
    }
    auto module = ast::parse(p.files.at(0), 0, code + "}", false);
    for (auto& fn : module.functions) {
        if (fn.external) fn.name.text = report;
        substitute(fn, names);
    }
    auto& body = module.functions.back().body;
    for (size_t i = 0; i < uses.size(); ++i) {
        auto& call = body[i].exprs[0].children[1];
        auto arguments = typeArguments(uses[i].check);
        call.children[1].token.text = arguments.empty() ? "" : arguments[0];
        call.children[2].token.text = texts.at(i);
        call.token.loc = body[i].token.loc = call.children[0].token.loc = uses[i].loc;
    }
    modules.push_back(std::move(module));
}
void Compilation::isolate() {
    for (auto& external : p.externals)
        if (external.name != report) external.name = blocked;
    const int index = int(p.externals.size());
    p.externals.push_back({blocked, "Void", 0, {}, {}, {}});
    for (auto& fn : p.functions) {
        const bool allowed = std::ranges::all_of(fn.code, [](auto& ins) {
            return ins.op != Op::Builtin || harmless(ins.imm);
        });
        if (allowed) continue;
        fn.code = {{Op::External, fn.loc, -1, -1, -1, index, {}}, {Op::Jump, fn.loc, -1, -1, -1, 0, {}}};
    }
}

Reports runIsolated(const fs::path& input, CompileOptions opts, const Extend& extend, size_t bytes,
                    const char* refusal) {
    opts.symbol = {};
    opts.outline = {};
    opts.name = {};
    opts.asset = {};
    opts.warning = {};
    opts.identity = nullptr;
    Options limits;
    limits.headless = true;
    limits.limit = 50000000 + 2000 * uint64_t(bytes);
    limits.stringBudget = 64 * 1024 * 1024 + 64 * bytes;
    auto program = compile(input, opts, [&](Compilation& c) {
        for (auto& m : c.modules)
            for (auto& fn : m.functions)
                if (fn.name.text == "main") fn.name.text = "$main";
        extend(c);
    });
    VM vm(std::move(program), limits);
    Reports reports;
    vm.bind(report, collect, &reports.all);
    vm.bind(blocked, refuse, const_cast<char*>(refusal));
    try {
        vm.run();
    } catch (const std::exception& error) {
        reports.failure = error.what();
    }
    return reports;
}

std::string nearest(const std::string& name, const std::vector<std::string>& candidates) {
    auto lower = [](std::string text) {
        for (auto& c : text)
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        return text;
    };
    const auto wanted = lower(name);
    std::string best;
    size_t least = std::max<size_t>(2, name.size() / 4) + 1;
    for (auto& candidate : candidates) {
        const auto text = lower(candidate);
        std::vector<size_t> row(text.size() + 1);
        for (size_t j = 0; j <= text.size(); ++j)
            row[j] = j;
        for (size_t i = 1; i <= wanted.size(); ++i) {
            size_t corner = row[0];
            row[0] = i;
            for (size_t j = 1; j <= text.size(); ++j) {
                const auto above = row[j];
                row[j] = std::min({above + 1, row[j - 1] + 1, corner + (wanted[i - 1] != text[j - 1])});
                corner = above;
            }
        }
        if (row.back() < least && row.back() < std::max(wanted.size(), text.size()))
            least = row.back(), best = candidate;
    }
    return best;
}

std::vector<ContentProblem> checkContents(const fs::path& input, CompileOptions opts,
                                          const std::vector<AssetUse>& uses,
                                          const std::vector<std::string>& texts) {
    if (uses.empty()) return {};
    if (opts.test) opts.test = [](const TestCase&) {};
    size_t bytes = 0;
    for (auto& text : texts)
        bytes += text.size();
    const auto [reports, failure] = runIsolated(
        input, opts, [&](Compilation& c) { c.addContents(uses, texts); }, bytes,
        "an initial value uses a function that is not available while checking files");
    // Each report is a list of kind, path or message, type, and id.
    std::map<std::string, std::set<std::string>> ids;
    auto each = [&](std::string_view kind, auto&& visit) {
        for (size_t i = 0; i < reports.size(); ++i)
            for (size_t j = 0; j + 3 < reports[i].size(); j += 4)
                if (reports[i][j] == kind)
                    visit(i, reports[i][j + 1], reports[i][j + 2], reports[i][j + 3]);
    };
    each("id", [&](size_t, auto&, auto& type, auto& id) { ids[type].insert(id); });
    std::vector<ContentProblem> problems;
    each("error", [&](size_t use, auto& message, auto&, auto&) { problems.push_back({use, message}); });
    each("link", [&](size_t use, auto& path, auto& type, auto& id) {
        // A type without a checked file may get its values elsewhere.
        auto known = ids.find(type);
        if (known == ids.end() || known->second.contains(id)) return;
        auto message = path + ": no " + displayType(type) + " has the id \"" + id + "\"";
        auto close = nearest(id, {known->second.begin(), known->second.end()});
        if (!close.empty()) message += ". Did you mean \"" + close + "\"?";
        problems.push_back({use, message});
    });
    if (!failure.empty()) problems.push_back({std::min(reports.size(), uses.size() - 1), failure});
    std::ranges::stable_sort(problems, {}, &ContentProblem::use);
    return problems;
}
} // namespace rook
