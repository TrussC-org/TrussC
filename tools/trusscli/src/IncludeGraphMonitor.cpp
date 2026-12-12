#include "IncludeGraphMonitor.h"

namespace projectOps {
IncludeGraphMonitor::IncludeGraphMonitor() : worker_([this] { poll(); }) {}
IncludeGraphMonitor::~IncludeGraphMonitor() {
    {
        std::lock_guard lock(mutex_);
        done_ = true;
    }
    wake_.notify_all();
    worker_.join();
}
void IncludeGraphMonitor::request(const std::filesystem::path& projectDir,
    const std::filesystem::path& buildDir, const std::string& appTarget) {
    if (project_ != projectDir || build_ != buildDir || target_ != appTarget) {
        data_.graph = {};
        data_.classes.clear();
        data_.lifecycle.clear();
        data_.projectDir = projectDir;
        ++data_.revision;
    }
    project_ = projectDir;
    build_ = buildDir;
    target_ = appTarget;
    ++generation_;
    pending_ = true;
    data_.loading = true;
    wake_.notify_all();
}
void IncludeGraphMonitor::filesVisible(bool visible, const std::filesystem::path& projectDir,
    const std::filesystem::path& buildDir, const std::string& appTarget) {
    std::lock_guard lock(mutex_);
    if (visible && (!visible_ || project_ != projectDir || build_ != buildDir || target_ != appTarget))
        request(projectDir, buildDir, appTarget);
    visible_ = visible;
}
void IncludeGraphMonitor::buildFinished(const std::filesystem::path& projectDir,
    const std::filesystem::path& buildDir, const std::string& appTarget) {
    std::lock_guard lock(mutex_);
    request(projectDir, buildDir, appTarget);
}
IncludeGraphSnapshot IncludeGraphMonitor::snapshot() const {
    std::lock_guard lock(mutex_);
    return data_;
}
void IncludeGraphMonitor::poll() {
    std::unique_lock lock(mutex_);
    while (!done_) {
        wake_.wait(lock, [this] { return done_ || pending_; });
        if (done_) break;
        const auto project = project_;
        const auto build = build_;
        const auto target = target_;
        const auto generation = generation_;
        pending_ = false;
        lock.unlock();
        IncludeGraph graph;
        std::map<std::string, std::vector<std::string>> classes;
        ClassLifecycle lifecycle;
        try { classes = classFiles(project, &lifecycle); graph = buildIncludeGraph(project, build, target); }
        catch (const std::filesystem::filesystem_error&) { graph.possiblyStale = true; }
        lock.lock();
        if (generation != generation_) continue;
        data_.graph = std::move(graph);
        data_.classes = std::move(classes);
        data_.lifecycle = std::move(lifecycle);
        data_.loading = false;
        ++data_.revision;
    }
}
}
