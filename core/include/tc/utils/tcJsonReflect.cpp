#include <TrussC.h>

// Cold JSON serialization back end.
namespace trussc {
bool JsonWriteReflector::visit(const char* name, float& v) { if (want(name)) cur()[name] = v; return false; }

bool JsonWriteReflector::visit(const char* name, int& v) { if (want(name)) cur()[name] = v; return false; }

bool JsonWriteReflector::visit(const char* name, bool& v) { if (want(name)) cur()[name] = v; return false; }

bool JsonWriteReflector::visit(const char* name, std::string& v) { if (want(name)) cur()[name] = v; return false; }

bool JsonWriteReflector::visit(const char* name, Vec2& v) { if (want(name)) cur()[name] = Json::array({v.x, v.y}); return false; }

bool JsonWriteReflector::visit(const char* name, Vec3& v) { if (want(name)) cur()[name] = Json::array({v.x, v.y, v.z}); return false; }

bool JsonWriteReflector::visit(const char* name, Color& v) { if (want(name)) cur()[name] = Json::array({v.r, v.g, v.b, v.a}); return false; }

bool JsonWriteReflector::visit(const char* name, int& v, const EnumLabelSpan& labels) {
    if (!want(name)) return false;
    if (labels.labels && v >= 0 && v < labels.count) {
        cur()[name] = labels.labels[v];
    } else {
        cur()[name] = v;
    }
    return false;
}

void JsonWriteReflector::beginGroup(const char* name) {
    Json& child = (cur()[name] = Json::object());
    stack_.push_back(&child);
    names_.push_back(name);
}

void JsonWriteReflector::endGroup() {
    if (!stack_.empty()) stack_.pop_back();
    if (!names_.empty()) names_.pop_back();
}

Json& JsonWriteReflector::cur() { return stack_.empty() ? members : *stack_.back(); }

bool JsonWriteReflector::want(const char* name) {
    if (!isDerived()) return true;
    std::string path;
    for (auto& g : names_) { path += g; path += '.'; }
    derived.push_back(path + name);
    return includeDerived;
}

bool JsonWriteReflector::visit(const char* name, HasTexture& v) {
    // A save never carries images: only the live view does.
    if (!includeDerived) return false;
    const Texture& tex = v.getTexture();
    Json info = Json::object();
    info["width"] = tex.getWidth();
    info["height"] = tex.getHeight();
    info["format"] = internal::textureFormatName(tex);
    info["allocated"] = tex.isAllocated();
    cur()[name] = std::move(info);
    return false;
}
}
