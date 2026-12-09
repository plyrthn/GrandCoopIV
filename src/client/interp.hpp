#pragma once

#include <cmath>
#include <cstdint>

namespace gciv {
namespace Interp {

// remote entities are drawn this far behind the newest packet so there are almost always two samples to blend between
inline constexpr uint32_t kDelayMs = 120;
// past the newest sample we coast on its velocity, but never longer than this
inline constexpr uint32_t kMaxExtrapMs = 250;

struct Pose {
    float px = 0, py = 0, pz = 0;
    float vx = 0, vy = 0, vz = 0;
    float qx = 0, qy = 0, qz = 0, qw = 1;
    float heading = 0;
};

// Snapshot interpolation with a clock offset estimate: the sender's timestamps are mapped onto our clock using the
// lowest transit delay seen (slowly relaxed upward so clock drift is followed), then the entity is sampled at
// now - kDelayMs with cubic Hermite position (position and velocity) and shortest path rotation.
class PoseBuffer {
public:
    void Push(uint32_t hostTs, uint32_t recvMs, const Pose& pose) {
        const int64_t d = static_cast<int64_t>(static_cast<int32_t>(recvMs - hostTs));
        if (!hasOffset_) {
            offset_ = static_cast<double>(d);
            hasOffset_ = true;
        } else if (static_cast<double>(d) < offset_) {
            offset_ = static_cast<double>(d);
        } else {
            offset_ += (static_cast<double>(d) - offset_) * (1.0 / 128.0);
        }
        // the sender clock's low bits are not our clock, keep the sample time in sender time and compare in sender time
        if (n_ > 0 && static_cast<int32_t>(hostTs - buf_[n_ - 1].t) <= 0) return; // duplicate or reordered
        if (n_ == kCap) {
            for (int i = 1; i < kCap; ++i) buf_[i - 1] = buf_[i];
            --n_;
        }
        buf_[n_].t = hostTs;
        buf_[n_].p = pose;
        ++n_;
    }

    bool Empty() const { return n_ == 0; }

    bool Sample(uint32_t nowMs, Pose& out) const {
        if (n_ == 0) return false;
        // render time expressed in sender time
        const int64_t rt = static_cast<int64_t>(nowMs) - static_cast<int64_t>(offset_) - static_cast<int64_t>(kDelayMs);
        auto rel = [&](uint32_t t) { return static_cast<int64_t>(static_cast<int32_t>(t - static_cast<uint32_t>(rt))); };

        // rel() is sender sample time minus render time, so <= 0 means the sample is not newer than the render time
        if (rel(buf_[0].t) > 0) { out = buf_[0].p; return true; }
        int i = n_ - 1;
        while (i > 0 && rel(buf_[i].t) > 0) --i;

        if (i == n_ - 1) {
            const Pose& s = buf_[i].p;
            float dt = static_cast<float>(-rel(buf_[i].t));
            if (dt > static_cast<float>(kMaxExtrapMs)) dt = static_cast<float>(kMaxExtrapMs);
            dt *= 0.001f;
            out = s;
            out.px = s.px + s.vx * dt;
            out.py = s.py + s.vy * dt;
            out.pz = s.pz + s.vz * dt * 0.5f;
            return true;
        }

        const Pose& a = buf_[i].p;
        const Pose& b = buf_[i + 1].p;
        const float span = static_cast<float>(static_cast<int32_t>(buf_[i + 1].t - buf_[i].t));
        if (span <= 0.0f) { out = a; return true; }
        float u = static_cast<float>(-rel(buf_[i].t)) / span;
        if (u < 0.0f) u = 0.0f;
        if (u > 1.0f) u = 1.0f;

        const float h = span * 0.001f;
        const float u2 = u * u, u3 = u2 * u;
        const float h00 = 2 * u3 - 3 * u2 + 1, h10 = u3 - 2 * u2 + u, h01 = -2 * u3 + 3 * u2, h11 = u3 - u2;
        out.px = h00 * a.px + h10 * h * a.vx + h01 * b.px + h11 * h * b.vx;
        out.py = h00 * a.py + h10 * h * a.vy + h01 * b.py + h11 * h * b.vy;
        out.pz = h00 * a.pz + h10 * h * a.vz + h01 * b.pz + h11 * h * b.vz;
        out.vx = a.vx + (b.vx - a.vx) * u;
        out.vy = a.vy + (b.vy - a.vy) * u;
        out.vz = a.vz + (b.vz - a.vz) * u;

        float bx = b.qx, by = b.qy, bz = b.qz, bw = b.qw;
        if (a.qx * bx + a.qy * by + a.qz * bz + a.qw * bw < 0.0f) { bx = -bx; by = -by; bz = -bz; bw = -bw; }
        float qx = a.qx + (bx - a.qx) * u, qy = a.qy + (by - a.qy) * u;
        float qz = a.qz + (bz - a.qz) * u, qw = a.qw + (bw - a.qw) * u;
        const float len = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
        if (len > 1e-6f) { qx /= len; qy /= len; qz /= len; qw /= len; } else { qx = qy = qz = 0; qw = 1; }
        out.qx = qx; out.qy = qy; out.qz = qz; out.qw = qw;

        float dh = std::fmod(b.heading - a.heading + 540.0f, 360.0f) - 180.0f;
        out.heading = std::fmod(a.heading + dh * u + 360.0f, 360.0f);
        return true;
    }

    void Clear() { n_ = 0; hasOffset_ = false; }

private:
    static constexpr int kCap = 8;
    struct Sample1 { uint32_t t = 0; Pose p; };
    Sample1 buf_[kCap];
    int n_ = 0;
    double offset_ = 0;
    bool hasOffset_ = false;
};

} // namespace Interp
} // namespace gciv
