#pragma once
// Terminal rendering of a profile (trusscli profile). Pure: a ProfileView in,
// text lines out, so it is testable without an app or a terminal. The numbers
// and row sets are the Hub's (RunProfile); only the painting differs.
#include "RunProfile.h"
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace projectOps {
enum class ProfileReportView { Callstack, Nodes, Classes };
// Phase filter for Nodes/Classes, in the Hub's order.
enum class ProfileReportPhase { All, Update, Draw, Event, Present };
struct ProfileLiveRow { std::string path, parent; bool children = false, open = false; };
struct ProfileReportOptions {
    ProfileReportView view = ProfileReportView::Callstack;
    ProfileReportPhase phase = ProfileReportPhase::All;
    bool allCode = false;   // false: the Hub's "My code" (ownCodeTree); true: every frame, chains collapsed
    int depth = 4;          // tree depth shown (1 = roots only)
    int width = 80;         // columns
    size_t maxSiblings = 8; // more siblings fold into "... N more"
    size_t maxThreads = 5;  // thread rows besides Main; the rest fold into "+N more threads"; 0 = all
    bool live = false;
    bool userExpansion = false;
    const std::map<std::string, bool>* expanded = nullptr;
    std::vector<ProfileLiveRow>* liveRows = nullptr;
    bool styled = false;    // SGR bold/dim; off when piped or NO_COLOR
};
struct ProfileReportInput {
    std::string appName;        // the project/executable name (profileSource's executable)
    std::string buildType;      // "RelWithDebInfo" etc.; may be empty
    int64_t pid = 0;
    const ProfileView* profile = nullptr;           // main-thread view (threads, classes, callTree)
    const std::vector<ProfileRow>* nodeTree = nullptr; // joined node tree (MonitorSnapshot::profileTree), Nodes view
    std::optional<double> fps;                      // mean fps over the range; ms/frame needs it
    // --thread: the thread's own view and its id; the report then shows that tree instead of main.
    const ProfileView* threadView = nullptr;
    std::string threadId;
};
std::vector<std::string> renderProfileReport(const ProfileReportInput& input, const ProfileReportOptions& options);
struct ProfileHistoryPoint { double frameMs = 0, cpuPercent = 0, budgetMs = 0; };
ProfileHistoryPoint profileHistoryPoint(const ProfileReportInput& input);
double profileGraphTop(const std::vector<double>& values, int width, double floor);
std::vector<std::string> renderProfileGraph(const std::vector<double>& values, int width, int height, double top, double threshold, bool styled, double guide = 0);
std::vector<std::string> renderProfileMeters(const ProfileReportInput& input, const ProfileReportOptions& options);
// The thread table alone (also part of renderProfileReport's main report).
std::vector<std::string> renderProfileThreads(const ProfileReportInput& input, const ProfileReportOptions& options);
// Resolves --thread <id|label> against the profile's thread list: an exact id, else the unique
// label prefix (case-insensitive). Empty when nothing or more than one thread matches.
std::string resolveProfileThread(const ProfileView& profile, const std::string& query, std::string* error = nullptr);
// "llvmpipe-3" -> "llvmpipe": numbered pool members share one thread row.
std::string threadPoolLabel(const std::string& label);
}
