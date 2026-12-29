// Optional measurement, never a timing assertion. Warm uploads/pipelines first.
class PointBenchmarkApp : public App {
    Mesh cloud_;
    Fbo target_;
    Pixels pixels_;
    int frame_ = 0;
    std::vector<double> submission_, completed_;
    using Clock = std::chrono::steady_clock;
public:
    void setup() override {
        target_.allocate(256,192);
        cloud_.setMode(PrimitiveMode::Points);
        for (int i=0; i<1000000; ++i) {
            cloud_.addVertex(float(i%256)+0.5f,float((i/256)%192)+0.5f,0);
            cloud_.addColor(0.2f,0.1f,0.05f,0.1f);
        }
        pixels_.allocate(256,192,4);
    }
    void draw() override {
        const bool additive = frame_ >= 35;
        target_.begin(0.5f,0.5f,0.5f,1);
        setPointStyle(PointStyle::Square); setPointSize(1);
        setColor(1,1,1); setBlendMode(additive ? BlendMode::Add : BlendMode::Alpha);
        const auto start = Clock::now();
        cloud_.draw();
        const auto submitted = Clock::now();
        target_.end();
        // Readback waits for the GPU, so this includes execution rather than
        // merely counting queued draws. Same attachment/readback before/after.
        if (!target_.readPixels(pixels_.getData())) { exitApp(1); return; }
        const auto finished = Clock::now();
        if (frame_%35 >= 5) {
            submission_.push_back(std::chrono::duration<double,std::micro>(submitted-start).count());
            completed_.push_back(std::chrono::duration<double,std::milli>(finished-start).count());
        }
        if (++frame_%35 == 0) {
            std::sort(submission_.begin(),submission_.end());
            std::sort(completed_.begin(),completed_.end());
            std::printf("POINT_BENCH mode=%s points=1000000 samples=30 submission_median_us=%.3f complete_median_ms=%.3f\n",
                additive ? "Add" : "Alpha", submission_[15],completed_[15]);
            submission_.clear(); completed_.clear();
        }
        if (frame_ == 70) exitApp();
    }
};
