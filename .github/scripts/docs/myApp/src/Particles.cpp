#include "Particles.h"

void Particles::setup(int count, Vec2 size) {
    size_ = size;
    particles_.resize(count);
    for (auto& p : particles_) p = {Vec2(random(size.x), random(size.y)), Vec2(random(-20, 20), random(-20, 20))};
}

Vec2 Particles::attraction(Vec2 p) const {
    // Deliberately O(n) per particle so the profiler has something to show.
    Vec2 force;
    for (size_t i = 0; i < particles_.size(); i += 4) {
        Vec2 d = particles_[i].pos - p;
        float len2 = d.x * d.x + d.y * d.y + 400.0f;
        force += d / (len2 * sqrt(len2)) * 800.0f;
    }
    return force;
}

void Particles::step(float dt) {
    for (auto& p : particles_) {
        p.vel += attraction(p.pos) * dt;
        p.vel *= 0.99f;
        p.pos += p.vel * dt;
        if (p.pos.x < 0 || p.pos.x > size_.x) p.vel.x = -p.vel.x;
        if (p.pos.y < 0 || p.pos.y > size_.y) p.vel.y = -p.vel.y;
    }
}

void Particles::draw() const {
    setColor(0.55f, 0.75f, 1.0f, 0.6f);
    for (const auto& p : particles_) drawCircle(p.pos, 1.5f);
}
