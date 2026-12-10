/**
 * Category mapping from api-definition.yaml categories to oF comparison page categories
 *
 * YAML has 35+ fine-grained categories, but the oF comparison page uses ~23 broader categories.
 * This mapping defines how to group them.
 */

const categoryMapping = {
    // App Structure
    "lifecycle": { id: "app", name: "App Structure", name_ja: "アプリ構造", name_ko: "앱 구조", order: 1 },
    "events": { id: "app", name: "App Structure", name_ja: "アプリ構造", name_ko: "앱 구조", order: 1 },
    "window_input": { id: "app", name: "App Structure", name_ja: "アプリ構造", name_ko: "앱 구조", order: 1 },
    "window_system": { id: "app", name: "App Structure", name_ja: "アプリ構造", name_ko: "앱 구조", order: 1 },

    // Graphics
    "graphics_color": { id: "graphics", name: "Graphics", name_ja: "グラフィックス", name_ko: "그래픽스", order: 2 },
    "graphics_shapes": { id: "graphics", name: "Graphics", name_ja: "グラフィックス", name_ko: "그래픽스", order: 2 },
    "graphics_style": { id: "graphics", name: "Graphics", name_ja: "グラフィックス", name_ko: "그래픽스", order: 2 },
    "graphics_advanced": { id: "graphics", name: "Graphics", name_ja: "グラフィックス", name_ko: "그래픽스", order: 2 },

    // Transform
    "transform": { id: "transform", name: "Transform", name_ja: "変換", name_ko: "좌표변환", order: 3 },

    // Math
    "math_random": { id: "math", name: "Math", name_ja: "数学", name_ko: "수학", order: 4 },
    "math_interpolation": { id: "math", name: "Math", name_ja: "数学", name_ko: "수학", order: 4 },
    "math_trig": { id: "math", name: "Math", name_ja: "数学", name_ko: "수학", order: 4 },
    "math_general": { id: "math", name: "Math", name_ja: "数学", name_ko: "수학", order: 4 },
    "math_geometry": { id: "math", name: "Math", name_ja: "数学", name_ko: "수학", order: 4 },
    "math_3d": { id: "math", name: "Math", name_ja: "数学", name_ko: "수학", order: 4 },

    // Types (Vec, Color, Rect)
    "types_vec2": { id: "types", name: "Types", name_ja: "型", name_ko: "타입", order: 5 },
    "types_vec3": { id: "types", name: "Types", name_ja: "型", name_ko: "타입", order: 5 },
    "types_color": { id: "color", name: "Color", name_ja: "色", name_ko: "색상", order: 6 },
    "types_rect": { id: "types", name: "Types", name_ja: "型", name_ko: "타입", order: 5 },

    // Image & Texture
    "graphics_texture": { id: "image", name: "Image", name_ja: "画像", name_ko: "이미지", order: 7 },
    "graphics_pixels": { id: "image", name: "Image", name_ja: "画像", name_ko: "이미지", order: 7 },

    // Font - no direct YAML category yet, will be added

    // FBO
    "graphics_fbo": { id: "fbo", name: "FBO", name_ja: "FBO", name_ko: "FBO", order: 8 },

    // Shader
    "graphics_shader": { id: "shader", name: "Shader", name_ja: "シェーダー", name_ko: "셰이더", order: 9 },

    // Mesh
    "types_mesh": { id: "mesh", name: "Mesh", name_ja: "メッシュ", name_ko: "메쉬", order: 10 },
    "types_polyline": { id: "mesh", name: "Mesh", name_ja: "メッシュ", name_ko: "메쉬", order: 10 },
    "types_strokemesh": { id: "mesh", name: "Mesh", name_ja: "メッシュ", name_ko: "메쉬", order: 10 },

    // 3D Primitives
    "graphics_3d_setup": { id: "3d-primitives", name: "3D Primitives", name_ja: "3Dプリミティブ", name_ko: "3D Primitives", order: 11 },

    // 3D Camera
    "graphics_camera": { id: "3d-camera", name: "3D Camera", name_ja: "3Dカメラ", name_ko: "3D 카메라", order: 12 },

    // Lighting (not yet in YAML)

    // Sound
    "sound": { id: "sound", name: "Sound", name_ja: "サウンド", name_ko: "사운드", order: 13 },

    // Video (not yet in YAML)

    // GUI (not yet in YAML - uses ImGui)

    // I/O (not yet in YAML)

    // Network (free functions; socket/interface types are in the types section)
    "network": { id: "network", name: "Network", name_ja: "ネットワーク", name_ko: "네트워크", order: 20 },

    // Scene Graph
    "scene_graph": { id: "scene", name: "Scene Graph", name_ja: "シーングラフ", name_ko: "씬 그래프", order: 14 },

    // Events (already in app)

    // Log (not yet in YAML)

    // Thread (not yet in YAML)

    // Serial (not yet in YAML)

    // Timer
    "animation": { id: "timer", name: "Timer", name_ja: "タイマー", name_ko: "타이머", order: 15 },

    // Time
    "time_frame": { id: "time", name: "Time", name_ja: "時間", name_ko: "시간", order: 16 },
    "time_elapsed": { id: "time", name: "Time", name_ja: "時間", name_ko: "시간", order: 16 },
    "time_system": { id: "time", name: "Time", name_ja: "時間", name_ko: "시간", order: 16 },
    "time_current": { id: "time", name: "Time", name_ja: "時間", name_ko: "시간", order: 16 },

    // Utility
    "utility": { id: "utility", name: "Utility", name_ja: "ユーティリティ", name_ko: "유틸리티", order: 17 },

    // Addons
    "addon_tcxlut": { id: "addons", name: "Addons", name_ja: "アドオン", name_ko: "애드온", order: 99 },
};

// Type category mapping for of-mapping.json types section
const typeCategoryMapping = {
    "math-vector": { id: "math-vector", name: "Math / Vector", name_ja: "数学 / ベクトル", name_ko: "수학 / 벡터", order: 1 },
    "color-types": { id: "color-types", name: "Color", name_ja: "カラー", name_ko: "색상", order: 2 },
    "geometry-types": { id: "geometry-types", name: "Geometry", name_ja: "ジオメトリ", name_ko: "지오메트리", order: 3 },
    "image-texture-types": { id: "image-texture-types", name: "Image / Texture", name_ja: "画像 / テクスチャ", name_ko: "이미지 / 텍스처", order: 4 },
    "audio-types": { id: "audio-types", name: "Audio", name_ja: "オーディオ", name_ko: "오디오", order: 5 },
    "text-types": { id: "text-types", name: "Text", name_ja: "テキスト", name_ko: "텍스트", order: 6 },
    "file-io-types": { id: "file-io-types", name: "File I/O", name_ja: "ファイルI/O", name_ko: "파일 I/O", order: 7 },
    "camera-types": { id: "camera-types", name: "3D Camera", name_ja: "3Dカメラ", name_ko: "3D 카메라", order: 8 },
    "network-types": { id: "network-types", name: "Network", name_ja: "ネットワーク", name_ko: "네트워크", order: 9 },
    "serial-types": { id: "serial-types", name: "Serial", name_ja: "シリアル", name_ko: "시리얼", order: 10 },
};

// Additional entries that exist in oF but not yet in TrussC YAML
// These will be added to the mapping JSON with of_equivalent but no tc equivalent
const ofOnlyEntries = [
    // Font
    { category: "font", name: "Font", name_ja: "フォント", name_ko: "서체", order: 7.5, entries: [
        { of: "ofTrueTypeFont", tc: "Font", notes: "", notes_ja: "", notes_ko: "" },
        { of: "font.load(\"font.ttf\", size)", tc: "font.load(\"font.ttf\", size)", notes: "Same", notes_ja: "Same", notes_ko: "" },
        { of: "font.drawString(text, x, y)", tc: "font.drawString(text, x, y)", notes: "Same", notes_ja: "Same", notes_ko: "" },
    ]},
    // Video
    { category: "video", name: "Video", name_ja: "ビデオ", name_ko: "비디오", order: 13.5, entries: [
        { of: "ofVideoGrabber", tc: "VideoGrabber", notes: "", notes_ja: "", notes_ko: "" },
        { of: "grabber.setup(w, h)", tc: "grabber.setup(w, h)", notes: "", notes_ja: "", notes_ko: "" },
        { of: "grabber.update()", tc: "grabber.update()", notes: "", notes_ja: "", notes_ko: "" },
        { of: "grabber.draw(x, y)", tc: "grabber.draw(x, y)", notes: "", notes_ja: "", notes_ko: "" },
        { of: "grabber.isFrameNew()", tc: "grabber.isFrameNew()", notes: "", notes_ja: "", notes_ko: "" },
    ]},
    // GUI
    { category: "gui", name: "GUI", name_ja: "GUI", name_ko: "GUI", order: 18, entries: [
        { of: "ofxGui / ofxImGui", tc: "Dear ImGui (tcxImGui addon)", notes: "tcxImGui addon (not in core)", notes_ja: "tcxImGui アドオン（コアには含まれない）", notes_ko: "tcxImGui 애드온 (코어에는 포함되지 않음)" },
    ]},
    // I/O
    { category: "io", name: "I/O", name_ja: "I/O", name_ko: "I/O", order: 19, entries: [
        { of: "ofSystemLoadDialog()", tc: "loadDialog()", notes: "loadDialogAsync() for a non-blocking variant", notes_ja: "非同期版は loadDialogAsync()", notes_ko: "비동기 버전은 loadDialogAsync()" },
        { of: "ofSystemSaveDialog()", tc: "saveDialog()", notes: "saveDialogAsync() for a non-blocking variant", notes_ja: "非同期版は saveDialogAsync()", notes_ko: "비동기 버전은 saveDialogAsync()" },
        { of: "ofLoadJson(path)", tc: "loadJson(path)", notes: "nlohmann/json", notes_ja: "nlohmann/json", notes_ko: "" },
        { of: "-", tc: "loadXml(path)", notes: "pugixml", notes_ja: "pugixml", notes_ko: "" },
    ]},
    // Network — TcpClient/TcpServer/UdpSocket are real types now (see types section);
    // only the OSC addon mapping remains here.
    { category: "network", name: "Network", name_ja: "ネットワーク", name_ko: "네트워크", order: 20, entries: [
        { of: "ofxOsc", tc: "tcx::osc::Receiver / tcx::osc::Sender", notes: "tcxOsc addon", notes_ja: "tcxOsc アドオン", notes_ko: "tcxOsc 애드온" },
    ]},
    // Log
    { category: "log", name: "Log", name_ja: "ログ", name_ko: "로그", order: 21, entries: [
        { of: "ofLog()", tc: "logNotice()", notes: "", notes_ja: "", notes_ko: "" },
        { of: "ofLogWarning()", tc: "logWarning()", notes: "", notes_ja: "", notes_ko: "" },
        { of: "ofLogError()", tc: "logError()", notes: "", notes_ja: "", notes_ko: "" },
    ]},
    // Thread
    { category: "thread", name: "Thread", name_ja: "スレッド", name_ko: "스레드", order: 22, entries: [
        { of: "ofThread", tc: "Thread", notes: "Subclass and override threadedFunction(); startThread() / waitForThread()", notes_ja: "サブクラスで threadedFunction() をオーバーライド。startThread() / waitForThread()", notes_ko: "서브클래스에서 threadedFunction()을 오버라이드. startThread() / waitForThread()" },
        { of: "-", tc: "runOnMainThread(func)", notes: "Execute on the main thread", notes_ja: "メインスレッドで実行", notes_ko: "메인 스레드에서 실행" },
        { of: "ofMutex", tc: "std::mutex", notes: "TrussC has no wrapper; use std::mutex", notes_ja: "TrussC にラッパーは無い。std::mutex を使う", notes_ko: "TrussC에는 래퍼가 없음. std::mutex를 사용" },
        { of: "ofScopedLock", tc: "std::lock_guard / std::scoped_lock", notes: "", notes_ja: "", notes_ko: "" },
    ]},
    // Serial — now a real type (see types section: Serial / SerialDeviceInfo)
];

module.exports = { categoryMapping, typeCategoryMapping, ofOnlyEntries };
