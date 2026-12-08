#include "ProfileReport.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>

using namespace std;
namespace projectOps {
namespace {
struct Style {
    bool on = false;
    string bold(const string& text) const { return on ? "\x1b[1m" + text + "\x1b[0m" : text; }
    string reverse(const string& text) const { return on ? "\x1b[30;42m" + text + "\x1b[0m" : text; }
    string dim(const string& text) const { return on ? "\x1b[2m" + text + "\x1b[0m" : text; }
};
// Column widths of the numeric block: ms/frame, %, self.
constexpr int kMsWidth = 8, kPercentWidth = 6, kSelfWidth = 8;
constexpr int kNumericWidth = kMsWidth + kPercentWidth + kSelfWidth;

// Columns are counted in code points: names may carry "›" or "…" from shortFunctionName.
size_t columns(const string& text) {
    size_t count = 0;
    for (unsigned char c : text) if ((c & 0xc0) != 0x80) ++count;
    return count;
}
string fit(string text, size_t width) {
    const size_t shown = columns(text);
    if (shown <= width) return text + string(width - shown, ' ');
    if (width < 4) return text.substr(0, width);
    size_t end = 0, seen = 0;
    while (end < text.size() && seen < width - 3) {
        ++end;
        while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) ++end;
        ++seen;
    }
    return text.substr(0, end) + "...";
}
string right(const string& text, int width) {
    const int shown = static_cast<int>(columns(text));
    if (shown >= width) return text;
    return string(static_cast<size_t>(width - shown), ' ') + text;
}
string number(optional<double> value, const char* format) {
    if (!value) return "--";
    char buffer[64];
    snprintf(buffer, sizeof(buffer), format, *value);
    return buffer;
}
struct Scale {
    const ProfileView& profile;
    optional<double> fps;
    optional<double> basis() const {
        return profile.sampleHz && profile.seconds ? optional<double>(*profile.sampleHz * *profile.seconds) : nullopt;
    }
    string ms(optional<double> samples) const {
        return number(samples ? profileMilliseconds(*samples, profile.sampleHz, profile.seconds, fps) : nullopt, "%.2f");
    }
    string percent(optional<double> samples) const {
        if (!samples) return "-";
        return number(profilePercent(*samples, basis()), "%.1f");
    }
};
thread_local double frameBudget = 0;
// One table row: label (indented), ms/frame, %, self. Empty strings leave a column blank.
string tableRow(const string& label, const string& ms, const string& percent, const string& self, int width, bool styled = false) {
    if (styled) {
        int barWidth = (max)(0, (min)(10, width - 55));
        double value = 0; try { value = stod(percent); } catch (...) {}
        const int filled = (max)(0, (min)(barWidth, static_cast<int>(round(value * barWidth / 100.0))));
        string bar;
        if (barWidth && percent != "" && percent != "-") {
            const char* color = value < 50 ? "32" : value < 80 ? "33" : "31";
            bar = " [\x1b[" + string(color) + "m" + string(filled, '|') + "\x1b[0m" + string(barWidth - filled, ' ') + "]";
        }
        const int nameWidth = (max)(12, width - kNumericWidth - (bar.empty() ? 0 : barWidth + 3));
        double millis = 0; try { millis = stod(ms); } catch (...) {}
        const double heat = frameBudget > 0 ? millis / frameBudget : 0;
        const string pct = heat >= 0.5 ? "\x1b[" + string(heat >= 0.8 ? "31" : "33") + "m" + right(percent, kPercentWidth) + "\x1b[0m" : right(percent, kPercentWidth);
        return fit(label, nameWidth) + right(ms, kMsWidth) + bar + pct + "\x1b[2m" + right(self, kSelfWidth) + "\x1b[0m";
    }
    const int nameWidth = (max)(12, width - kNumericWidth);
    return fit(label, static_cast<size_t>(nameWidth)) + right(ms, kMsWidth) + right(percent, kPercentWidth) + right(self, kSelfWidth);
}
string tableHeader(const string& title, int width, bool withSelf = true) {
    return tableRow(title, "ms/frame", "%", withSelf ? "self" : "", width);
}
double busyTime(const ProfileRow& row) { return (max)(0.0, row.total.value_or(0) - row.idle); }

void renderCallRows(vector<string>& out, const vector<ProfileRow>& rows, int depth, bool hottestPath, double timeScale,
                    const Scale& scale, const string& executable, const ProfileReportOptions& options, const Style& style, const string& parent = "", const string& guides = "") {
    if (!options.live && depth >= options.depth) return;
    vector<const ProfileRow*> sorted;
    for (const auto& row : rows) sorted.push_back(&row);
    stable_sort(sorted.begin(), sorted.end(), [](const ProfileRow* a, const ProfileRow* b) { return busyTime(*a) > busyTime(*b); });
    // The Hub opens the hottest child; the terminal bolds that path.
    size_t best = sorted.size();
    for (size_t i = 0; i < sorted.size(); ++i) {
        const bool other = sorted[i]->name == "(other)" && sorted[i]->module.empty();
        if (!other && (best == sorted.size() || busyTime(*sorted[i]) > busyTime(*sorted[best]))) best = i;
    }
    const string indent(static_cast<size_t>(depth) * 2, ' ');
    double restSamples = 0;
    size_t rest = 0;
    for (size_t i = 0; i < sorted.size(); ++i) {
        const auto& row = *sorted[i];
        if (i >= options.maxSiblings) { restSamples += busyTime(row); ++rest; continue; }
        const bool other = row.name == "(other)" && row.module.empty();
        const double total = busyTime(row);
        const bool app = profileSource(row, executable) == ProfileSource::app;
        const bool idle = isIdleFunction(row.name);
        const bool dim = other || !app || idle || total == 0;
        const string fullTitle = row.name.empty() ? row.module.substr(row.module.find_last_of("/\\") + 1) + " + " + row.address : row.name;
        string title = other ? row.name : shortFunctionName(fullTitle);
        if (!row.collapsed.empty()) title += " +" + to_string(row.collapsed.size());
        const optional<double> shown = total > 0 && !idle ? optional<double>(total * timeScale) : nullopt;
        const string path = parent + "/" + to_string(row.name.size()) + ":" + row.name;
        const bool open = options.expanded && options.expanded->count(path) ? options.expanded->at(path) : (!options.userExpansion && hottestPath && i == best && depth + 1 < options.depth);
        if (options.liveRows) options.liveRows->push_back({path, parent, !row.children.empty(), open});
        const string prefix = options.styled && depth ? guides + (i + 1 == sorted.size() ? "└─" : "├─") : indent;
        string line = tableRow(prefix + title, scale.ms(total * timeScale), scale.percent(shown),
                               other ? "" : scale.ms(row.self ? optional<double>(*row.self * timeScale) : nullopt), options.width, options.styled);
        if (idle) line += "  idle";
        const bool hot = hottestPath && i == best;
        if (options.styled) {
            if (!prefix.empty()) line.replace(0, prefix.size(), style.dim(prefix));
            const auto pos = line.find(title);
            if (pos != string::npos) {
                const string painted = dim ? (!app && !other && !idle ? "\x1b[2;36m" + title + "\x1b[0m" : style.dim(title)) : hot ? style.bold(title) : title;
                line.replace(pos, title.size(), painted);
            }
        }
        out.push_back(line);
        if (!options.live || open) renderCallRows(out, row.children, depth + 1, hot, timeScale, scale, executable, options, style, path, guides + (depth ? (i + 1 == sorted.size() ? "  " : "│ ") : ""));
    }
    if (rest) {
        if (options.liveRows) options.liveRows->push_back({parent + "/...more", parent, false, false});
        out.push_back(style.dim(tableRow(indent + "... " + to_string(rest) + " more", scale.ms(restSamples * timeScale), "", "", options.width)));
    }
}

optional<double> phaseSamples(const ProfileRow& row, ProfileReportPhase phase) {
    if (phase == ProfileReportPhase::All)
        return row.self ? optional<double>((max)(0.0, *row.self - waitingPhaseSamples(row))) : nullopt;
    const size_t indices[] = {0, phaseUpdate, phaseDraw, phaseEvent, phasePresent};
    return row.byPhase[indices[static_cast<size_t>(phase)]];
}
double nodeTotal(const ProfileRow& row, ProfileReportPhase phase) {
    double total = phaseSamples(row, phase).value_or(0);
    for (const auto& child : row.children) total += nodeTotal(child, phase);
    return total;
}
void renderNodeRows(vector<string>& out, const vector<ProfileRow>& rows, int depth, const Scale& scale,
                    const ProfileReportOptions& options, const Style& style, const string& parent = "", const string& guides = "") {
    if (!options.live && depth >= options.depth) return;
    vector<const ProfileRow*> sorted;
    for (const auto& row : rows) sorted.push_back(&row);
    stable_sort(sorted.begin(), sorted.end(), [&](const ProfileRow* a, const ProfileRow* b) {
        return nodeTotal(*a, options.phase) > nodeTotal(*b, options.phase);
    });
    const string indent(static_cast<size_t>(depth) * 2, ' ');
    double restSamples = 0;
    size_t rest = 0;
    for (size_t i = 0; i < sorted.size(); ++i) {
        const auto& row = *sorted[i];
        const double total = nodeTotal(row, options.phase);
        if (i >= options.maxSiblings) { restSamples += total; ++rest; continue; }
        string title = row.name;
        if (!row.type.empty()) title += (title.empty() ? "" : "  .  ") + row.type;
        if (row.name.empty() && !row.id.empty()) title += " #" + row.id;
        if (row.alive && !*row.alive) title += " (gone)";
        const string path = parent + "/" + to_string(row.name.size()) + ":" + row.name;
        const bool open = options.expanded && options.expanded->count(path) ? options.expanded->at(path) : (!options.userExpansion && i == 0 && depth + 1 < options.depth);
        if (options.liveRows) options.liveRows->push_back({path, parent, !row.children.empty(), open});
        const string prefix = options.styled && depth ? guides + (i + 1 == sorted.size() ? "└─" : "├─") : indent;
        string line = tableRow(prefix + title, scale.ms(total), scale.percent(total > 0 ? optional<double>(total) : nullopt),
                                     scale.ms(phaseSamples(row, options.phase)), options.width, options.styled);
        if (options.styled) {
            if (!prefix.empty()) line.replace(0, prefix.size(), style.dim(prefix));
            const auto pos = line.find(title);
            if (pos != string::npos) line.replace(pos, title.size(), total == 0 ? style.dim(title) : i == 0 ? style.bold(title) : title);
        }
        out.push_back(line);
        if (!options.live || open) renderNodeRows(out, row.children, depth + 1, scale, options, style, path, guides + (depth ? (i + 1 == sorted.size() ? "  " : "│ ") : ""));
    }
    if (rest) {
        if (options.liveRows) options.liveRows->push_back({parent + "/...more", parent, false, false});
        out.push_back(style.dim(tableRow(indent + "... " + to_string(rest) + " more", scale.ms(restSamples), "", "", options.width)));
    }
}

string phaseName(ProfileReportPhase phase) {
    switch (phase) {
        case ProfileReportPhase::Update: return "update";
        case ProfileReportPhase::Draw: return "draw";
        case ProfileReportPhase::Event: return "event";
        case ProfileReportPhase::Present: return "present";
        default: return "all";
    }
}

// The Hub's thread grouping: same label -> one row, OS CPU time when core sends it.
struct ThreadGroup {
    string label;
    bool main = false;
    double samples = 0, sampled = 0;
    optional<double> cpuSeconds = 0.0;
    size_t exited = 0, members = 0;
};
vector<ThreadGroup> threadGroups(const ProfileView& profile, optional<double> mainBusy) {
    vector<ThreadGroup> groups;
    for (const auto& thread : profile.threads) {
        if (thread.samples <= 0 && thread.cpuSeconds.value_or(0) <= 0) continue;
        const auto label = threadPoolLabel(profileThreadLabel(thread));
        auto it = find_if(groups.begin(), groups.end(), [&](const ThreadGroup& group) { return !thread.main && !group.main && group.label == label; });
        if (it == groups.end()) { groups.push_back({label, thread.main}); it = prev(groups.end()); }
        ++it->members;
        it->sampled += thread.samples;
        it->cpuSeconds = it->cpuSeconds && thread.cpuSeconds ? optional<double>(*it->cpuSeconds + *thread.cpuSeconds) : nullopt;
        if (thread.alive && !*thread.alive) ++it->exited;
    }
    for (auto& group : groups) {
        if (group.main) group.samples = mainBusy.value_or(group.sampled);
        else group.samples = group.cpuSeconds && profile.sampleHz ? *group.cpuSeconds * *profile.sampleHz : group.sampled;
    }
    stable_sort(groups.begin(), groups.end(), [](const ThreadGroup& a, const ThreadGroup& b) { return a.samples > b.samples; });
    stable_sort(groups.begin(), groups.end(), [](const ThreadGroup& a, const ThreadGroup& b) { return a.main && !b.main; });
    return groups;
}
// Process entry frames above the app's loop: _start, libc's start, main, sokol's run loop.
// The terminal has no "expand hottest" click, so `all` starts below them (like `entry` skipping).
bool entryFrame(const ProfileRow& row) {
    const auto& name = row.name;
    static const char* const names[] = {"_start", "main", "__libc_start_main", "sapp_run", "WinMain", "wWinMain", "wmain", "start"};
    for (const auto* entry : names) if (name == entry || name.rfind(string(entry) + "(", 0) == 0) return true;
    if (name.rfind("_sapp_", 0) == 0 && name.find("run_loop") != string::npos) return true;
    const auto module = row.module.substr(row.module.find_last_of("/\\") + 1);
    if (name.rfind(module + "+0x", 0) == 0 && (module.rfind("libc.", 0) == 0 || module.rfind("libdyld", 0) == 0)) return true;
    return false;
}
vector<ProfileRow> skipEntryChain(vector<ProfileRow> rows) {
    for (;;) {
        // The chain is the one significant root; "(other)" and tiny stragglers beside it are dropped.
        const ProfileRow* chain = nullptr;
        double rest = 0, chainBusy = 0;
        for (const auto& row : rows) {
            const bool other = row.name == "(other)" && row.module.empty();
            if (!other && entryFrame(row) && (!chain || busyTime(row) > chainBusy)) { chain = &row; chainBusy = busyTime(row); }
            else rest += busyTime(row);
        }
        if (!chain || chain->children.empty() || rest > chainBusy * 0.05) return rows;
        rows = chain->children;
    }
}
double callTreeIdle(const vector<ProfileRow>& tree) {
    double idle = 0;
    for (const auto& root : tree) idle += root.idle;
    return idle;
}
} // namespace

string threadPoolLabel(const string& label) {
    // A trailing "-<digits>" (llvmpipe-3, worker-12) is a pool index; "#4" ids and lone names stay.
    const auto dash = label.find_last_of('-');
    if (dash == string::npos || dash == 0 || dash + 1 >= label.size()) return label;
    for (size_t i = dash + 1; i < label.size(); ++i) if (!isdigit(static_cast<unsigned char>(label[i]))) return label;
    return label.substr(0, dash);
}

std::string resolveProfileThread(const ProfileView& profile, const string& query, string* error) {
    if (error) error->clear();
    for (const auto& thread : profile.threads) if (thread.id == query) return thread.id;
    auto lower = [](string text) { for (auto& c : text) c = static_cast<char>(tolower(static_cast<unsigned char>(c))); return text; };
    const auto needle = lower(query);
    vector<const ProfileThread*> matches;
    for (const auto& thread : profile.threads) {
        if (thread.main) continue;
        if (lower(profileThreadLabel(thread)).rfind(needle, 0) == 0) matches.push_back(&thread);
        else if (lower(threadPoolLabel(profileThreadLabel(thread))) == needle) matches.push_back(&thread);
    }
    if (matches.size() == 1) return matches.front()->id;
    if (error) {
        if (matches.empty()) {
            *error = "No thread matches '" + query + "'. Threads:";
            for (const auto& thread : profile.threads) *error += "\n  " + thread.id + "  " + profileThreadLabel(thread) + (thread.main ? "  (main)" : "");
        } else {
            *error = "'" + query + "' matches several threads; use the id:";
            for (const auto* thread : matches) *error += "\n  " + thread->id + "  " + profileThreadLabel(*thread);
        }
    }
    return {};
}

vector<string> renderProfileThreads(const ProfileReportInput& input, const ProfileReportOptions& options) {
    vector<string> out;
    if (!input.profile) return out;
    const auto& profile = *input.profile;
    frameBudget = input.fps && *input.fps > 0 ? 1000.0 / *input.fps : 0;
    const Style style{options.styled};
    const Scale scale{profile, input.fps};
    const auto basis = scale.basis();
    vector<ProfileRow> tree = prepareCallTree(profile.callTree);
    const optional<double> callBusy = profile.samples ? optional<double>((max)(0.0, *profile.samples - callTreeIdle(tree))) : nullopt;
    const auto groups = threadGroups(profile, callBusy);
    if (groups.empty()) return out;
    auto share = [&](double samples) { return number(profilePercent(samples, basis), "%.1f%%"); };
    out.push_back(style.reverse(fit("THREADS", static_cast<size_t>(options.width) - 16) + right("CPU of one core", 16)));
    size_t quiet = 0, shown = 0, more = 0;
    double moreSamples = 0;
    for (const auto& group : groups) {
        const auto percent = profilePercent(group.samples, basis);
        if (!group.main && (!percent || *percent < 1.0)) { quiet += group.members; continue; }
        // A terminal has no scrollbar: the loudest rows, then one line for the rest.
        if (!group.main && options.maxThreads && shown >= options.maxThreads) { more += group.members; moreSamples += group.samples; continue; }
        if (!group.main) ++shown;
        string label = group.label + (group.members > 1 ? " x" + to_string(group.members) : "");
        string line = options.styled ? tableRow(label, "", number(percent, "%.1f"), "", options.width, true) : fit(label, static_cast<size_t>(options.width) - 8) + right(share(group.samples), 8);
        if (group.exited) line += "   " + to_string(group.exited) + " exited";
        const bool gone = !group.main && group.exited == group.members;
        out.push_back(gone ? style.dim(line) : line);
    }
    if (more) out.push_back(style.dim(fit("+" + to_string(more) + " more threads", static_cast<size_t>(options.width) - 8) + right(share(moreSamples), 8)));
    if (quiet) out.push_back(style.dim("+" + to_string(quiet) + " quiet threads"));
    // The whole app as a share of one core: OS CPU time when every thread has it, else the rows' sums.
    bool measured = !profile.threads.empty();
    double cpu = 0;
    for (const auto& thread : profile.threads) {
        if (!thread.cpuSeconds) { measured = false; break; }
        cpu += *thread.cpuSeconds;
    }
    double total = 0;
    if (measured && profile.sampleHz) total = cpu * *profile.sampleHz;
    else for (const auto& group : groups) total += group.samples;
    out.push_back(options.styled ? tableRow("All threads", "", number(profilePercent(total, basis), "%.1f"), "", options.width, true) : fit("All threads", static_cast<size_t>(options.width) - 8) + right(share(total), 8));
    return out;
}

ProfileHistoryPoint profileHistoryPoint(const ProfileReportInput& input) {
    ProfileHistoryPoint point;
    if (!input.profile) return point;
    const auto& profile = *input.profile;
    const Scale scale{profile, input.fps};
    const double busy = (max)(0.0, profile.samples.value_or(0) - callTreeIdle(prepareCallTree(profile.callTree)));
    point.frameMs = profileMilliseconds(busy, profile.sampleHz, profile.seconds, input.fps).value_or(0);
    if (input.fps && *input.fps > 0) point.budgetMs = 1000.0 / *input.fps;
    bool measured = !profile.threads.empty(); double cpu = 0, total = 0;
    for (const auto& thread : profile.threads) { if (!thread.cpuSeconds) measured = false; else cpu += *thread.cpuSeconds; }
    if (measured && profile.sampleHz) total = cpu * *profile.sampleHz;
    else for (const auto& group : threadGroups(profile, busy)) total += group.samples;
    point.cpuPercent = profilePercent(total, scale.basis()).value_or(0);
    return point;
}

double profileGraphTop(const vector<double>& values, int width, double minimum) {
    double peak = 0;
    const size_t count = (min)(values.size(), static_cast<size_t>((max)(0, width)) * 2);
    for (size_t i = values.size() - count; i < values.size(); ++i)
        if (isfinite(values[i])) peak = (max)(peak, values[i]);
    const double target = (max)(minimum, peak * 1.2);
    if (target <= 0) return 1;
    const double magnitude = pow(10.0, floor(log10(target)));
    for (double step : {1.0, 2.0, 2.5, 5.0, 10.0})
        if (step * magnitude >= target) return step * magnitude;
    return 10 * magnitude;
}

vector<string> renderProfileGraph(const vector<double>& values, int width, int height, double top, double threshold, bool styled, double guide) {
    vector<string> lines((max)(0, height));
    if (width <= 0 || height <= 0 || top <= 0) return lines;
    const size_t count = (min)(values.size(), static_cast<size_t>(width * 2));
    const size_t first = values.size() - count;
    const int padding = width * 2 - static_cast<int>(count);
    const int bits[2][4] = {{1, 2, 4, 64}, {8, 16, 32, 128}};
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        int mask = 0; double peak = 0;
        for (int side = 0; side < 2; ++side) {
            int index = x * 2 + side - padding;
            double value = index >= 0 ? values[first + static_cast<size_t>(index)] : 0;
            peak = (max)(peak, value);
            int dots = (max)(0, (min)(height * 4, static_cast<int>(round(value / top * height * 4))));
            for (int dot = 0; dot < 4; ++dot)
                if ((height - 1 - y) * 4 + (3 - dot) < dots) mask |= bits[side][dot];
        }
        const unsigned code = 0x2800 + mask;
        string glyph; glyph += static_cast<char>(0xe0 | (code >> 12)); glyph += static_cast<char>(0x80 | ((code >> 6) & 63)); glyph += static_cast<char>(0x80 | (code & 63));
        const bool guideRow = guide > 0 && guide <= top && static_cast<int>((height * 4 - 1) - round(guide / top * (height * 4 - 1))) / 4 == y;
        if (guideRow && !mask) glyph = "·";
        if (styled) {
            const char* color = mask ? (threshold > 0 && peak / threshold >= .8 ? "31" : threshold > 0 && peak / threshold >= .5 ? "33" : "32") : guideRow ? "2" : "0";
            glyph = "\x1b[" + string(color) + "m" + glyph + "\x1b[0m";
        }
        lines[y] += glyph;
    }
    return lines;
}

vector<string> renderProfileMeters(const ProfileReportInput& input, const ProfileReportOptions& options) {
    vector<string> out;
    if (!input.profile) return out;
    const auto& profile = *input.profile;
    const Scale scale{profile, input.fps};
    double idle = callTreeIdle(prepareCallTree(profile.callTree));
    double busy = (max)(0.0, profile.samples.value_or(0) - idle);
    const auto groups = threadGroups(profile, busy);
    size_t labelWidth = 5, shownGroups = 0;
    for (const auto& group : groups) {
        if (!group.main && shownGroups++ >= 3) continue;
        const string label = group.main ? "Main" : group.label + (group.members > 1 ? " ×" + to_string(group.members) : "");
        labelWidth = (max)(labelWidth, columns(label));
    }
    labelWidth = (min)(size_t(24), labelWidth);
    auto meter = [&](const string& label, double percent, const string& value, const string& suffix = "") {
        int width = (max)(0, options.width - static_cast<int>(labelWidth) - 3 - static_cast<int>(columns(value) + columns(suffix)));
        int filled = (max)(0, (min)(width, static_cast<int>(round(width * percent / 100.0))));
        string bars(filled, '|');
        if (options.styled) bars = "\x1b[" + string(percent < 50 ? "32" : percent < 80 ? "33" : "31") + "m" + bars + "\x1b[0m";
        out.push_back(fit(label, labelWidth) + "[" + bars + string(width - filled, ' ') + " " + value + "]" + suffix);
    };
    if (input.fps && *input.fps > 0) {
        auto ms = profileMilliseconds(busy, profile.sampleHz, profile.seconds, input.fps);
        double budget = 1000.0 / *input.fps;
        meter("Frame", ms.value_or(0) / budget * 100, number(ms, "%.1f") + "/" + number(budget, "%.1f") + " ms", " fps " + number(input.fps, "%.0f"));
    }
    size_t others = 0;
    for (const auto& group : groups) {
        if (!group.main && others++ >= 3) continue;
        const double pct = profilePercent(group.samples, scale.basis()).value_or(0);
        meter(group.main ? "Main" : group.label + (group.members > 1 ? " ×" + to_string(group.members) : ""), pct, number(pct, "%.1f%%"));
    }
    bool measured = !profile.threads.empty(); double cpu = 0, total = 0;
    for (const auto& thread : profile.threads) { if (!thread.cpuSeconds) measured = false; else cpu += *thread.cpuSeconds; }
    if (measured && profile.sampleHz) total = cpu * *profile.sampleHz;
    else for (const auto& group : groups) total += group.samples;
    const double pct = profilePercent(total, scale.basis()).value_or(0);
    meter("All", pct, number(pct, "%.1f%%"));
    return out;
}

vector<string> renderProfileReport(const ProfileReportInput& input, const ProfileReportOptions& options) {
    vector<string> out;
    if (!input.profile) return out;
    const auto& profile = *input.profile;
    frameBudget = input.fps && *input.fps > 0 ? 1000.0 / *input.fps : 0;
    const Style style{options.styled};
    const Scale scale{profile, input.fps};
    const string& executable = input.appName;
    const bool threaded = input.threadView != nullptr;
    const ProfileView& view = threaded ? *input.threadView : profile;

    // Call tree of the shown thread, in the Hub's two shapes.
    vector<ProfileRow> tree = prepareCallTree(view.callTree);
    const double treeIdle = callTreeIdle(tree);
    const optional<double> callBusy = profile.samples ? optional<double>((max)(0.0, *profile.samples - callTreeIdle(prepareCallTree(profile.callTree)))) : nullopt;
    vector<ProfileRow> rows = options.allCode ? skipEntryChain(collapseCallChains(tree, executable)) : ownCodeTree(tree, executable);
    // Other threads: tree samples map onto the thread's OS-measured CPU time (1 on Main).
    double timeScale = 1.0;
    string threadLabel = "main thread";
    if (threaded) {
        for (const auto& thread : profile.threads) {
            if (thread.id != input.threadId) continue;
            threadLabel = "thread " + profileThreadLabel(thread);
            const double samples = thread.cpuSeconds && profile.sampleHz ? *thread.cpuSeconds * *profile.sampleHz : thread.samples;
            double treeBusy = 0;
            for (const auto& root : tree) treeBusy += busyTime(root);
            if (thread.cpuSeconds && treeBusy > 0) timeScale = samples / treeBusy;
        }
    }

    // Header: who, how long, and the frame budget the ms/frame column is measured against.
    if (!options.live) {
        string line = input.appName;
        if (!input.buildType.empty()) line += "  " + input.buildType;
        line += "  " + threadLabel;
        if (profile.seconds) line += "  " + number(profile.seconds, "%.1f") + " s";
        if (profile.samples) line += "  " + number(profile.samples, "%.0f") + " samples";
        if (input.fps && *input.fps > 0) line += "  " + number(input.fps, "%.0f") + " fps = " + number(1000.0 / *input.fps, "%.1f") + " ms/frame";
        else line += "  (no fps yet: ms/frame unavailable)";
        out.push_back(style.bold(line));
        if (!threaded) {
            double roots = 0;
            for (const auto& row : ownCodeTree(tree, executable)) roots += busyTime(row);
            const double notYours = (max)(0.0, callBusy.value_or(0) - roots);
            string busy = "busy " + scale.ms(callBusy) + " ms/frame";
            if (callBusy) busy += " (" + scale.percent(callBusy) + "%)";
            out.push_back(busy + "   my code " + scale.ms(roots) + "   not your code " + scale.ms(notYours) + "   idle " + scale.ms(treeIdle));
        }
        out.push_back("");
    }

    if (options.view == ProfileReportView::Callstack) {
        out.push_back(style.reverse(tableHeader(string("CALLSTACK  ") + (options.allCode ? "all" : "my code"), options.width)));
        if (!view.hasCallTree) out.push_back(style.dim(view.samples.value_or(0) > 0 ? "(call tree needs a newer TrussC)" : "(collecting ...)"));
        else if (rows.empty()) {
            // Other threads often show CPU time (OS-measured) without a single stack sample: short bursts between sleeps.
            string empty = options.allCode ? "(no stack samples on this thread in the window)" : "(none of your code was sampled; --all shows the rest)";
            if (threaded && view.samples) empty = "(no stack samples on this thread in the window; " + number(view.samples, "%.0f") + " sampled, CPU time is OS-measured)";
            out.push_back(style.dim(empty));
        }
        else renderCallRows(out, rows, 0, true, timeScale, scale, executable, options, style);
        if (!options.allCode && !threaded && view.hasCallTree) {
            double roots = 0;
            for (const auto& row : rows) roots += busyTime(row);
            const double remainder = callBusy.value_or(0) - roots;
            if (remainder > 0) { if (options.liveRows) options.liveRows->push_back({"/(not your code)", "", false, false}); out.push_back(style.dim(tableRow("(not your code)", scale.ms(remainder), scale.percent(remainder), "", options.width))); }
            if (options.liveRows) options.liveRows->push_back({"/(idle)", "", false, false});
            out.push_back(style.dim(tableRow("(idle)", scale.ms(treeIdle), "-", "", options.width)));
        }
    } else if (options.view == ProfileReportView::Nodes) {
        out.push_back(style.reverse(tableHeader("NODES  phase: " + phaseName(options.phase), options.width)));
        if (!input.nodeTree || input.nodeTree->empty()) out.push_back(style.dim("(no node tree)"));
        else renderNodeRows(out, *input.nodeTree, 0, scale, options, style);
        if (options.phase == ProfileReportPhase::All) {
            double present = 0;
            for (const auto& row : profile.classes) present += row.byPhase[phasePresent].value_or(0);
            if (options.liveRows) options.liveRows->push_back({"/(present)", "", false, false});
            out.push_back(style.dim(tableRow("(present)", scale.ms(present), "-", "", options.width)));
            if (profile.unattributed) {
                const double idle = idleSamples(profile);
                const double outside = (max)(0.0, *profile.unattributed - (idle - phaseIdleSamples(profile)));
                if (options.liveRows) options.liveRows->push_back({"/(outside nodes)", "", false, false});
                out.push_back(style.dim(tableRow("(outside nodes)", scale.ms(outside), scale.percent(outside), "", options.width)));
                if (options.liveRows) options.liveRows->push_back({"/(idle)", "", false, false});
                out.push_back(style.dim(tableRow("(idle)", scale.ms(idle), "-", "", options.width)));
            }
        }
    } else {
        // Classes: count, ms/frame, % — sorted by time in the chosen phase.
        const int nameWidth = (max)(12, options.width - kNumericWidth);
        auto classRow = [&](const string& name, const string& count, const string& ms, const string& percent) {
            return fit(name, static_cast<size_t>(nameWidth - 1)) + right(count, kMsWidth) + right(ms, kMsWidth + 1) + right(percent, kPercentWidth);
        };
        out.push_back(style.reverse(options.styled
            ? tableHeader("CLASSES  phase: " + phaseName(options.phase) + "  count", options.width, false)
            : classRow("CLASSES  phase: " + phaseName(options.phase), "count", "ms/frame", "%")));
        vector<const ProfileRow*> sorted;
        for (const auto& row : profile.classes) sorted.push_back(&row);
        stable_sort(sorted.begin(), sorted.end(), [&](const ProfileRow* a, const ProfileRow* b) {
            return phaseSamples(*a, options.phase).value_or(0) > phaseSamples(*b, options.phase).value_or(0);
        });
        if (sorted.empty()) out.push_back(style.dim("(no classes sampled)"));
        for (const auto* row : sorted) {
            const auto samples = phaseSamples(*row, options.phase);
            if (samples.value_or(0) <= 0) continue;
            if (options.liveRows) options.liveRows->push_back({"/" + row->name + row->type, "", false, false});
            const string name = row->name.empty() ? row->type : row->name;
            out.push_back(options.styled ? tableRow(name + "  " + number(row->instances, "%.0f"), scale.ms(samples), scale.percent(samples), "", options.width, true) : classRow(name, number(row->instances, "%.0f"), scale.ms(samples), scale.percent(samples)));
        }
    }

    if (!threaded && !options.live) {
        out.push_back("");
        for (auto& line : renderProfileThreads(input, options)) out.push_back(std::move(line));
    }
    if (options.styled) {
        auto barPercent = [](const string& line, size_t end) {
            string tail = line.substr(end + 1);
            if (tail.compare(0, 2, "\x1b[") == 0) { auto m = tail.find('m'); if (m != string::npos) tail.erase(0, m + 1); }
            try { return stod(tail); } catch (...) { return 0.0; }
        };
        double hottest = 0;
        for (const auto& line : out) {
            auto end = line.find(']');
            if (end == string::npos || line.find("[\x1b[") == string::npos) continue;
            hottest = (max)(hottest, barPercent(line, end));
        }
        for (auto& line : out) {
            auto start = line.find("[\x1b["); auto end = line.find(']', start);
            if (start == string::npos || end == string::npos || hottest <= 0) continue;
            const double value = barPercent(line, end);
            auto colorEnd = line.find('m', start); auto reset = line.find("\x1b[0m", colorEnd);
            if (colorEnd == string::npos || reset == string::npos || reset > end) continue;
            const size_t width = reset - colorEnd - 1 + end - (reset + 4);
            const size_t filled = (min)(width, static_cast<size_t>(round(value / hottest * width)));
            line.replace(colorEnd + 1, end - colorEnd - 1, string(filled, '|') + "\x1b[0m" + string(width - filled, ' '));
        }
    }
    for (auto& line : out) line.erase(line.find_last_not_of(' ') + 1);
    return out;
}
} // namespace projectOps
