// fit.hpp: small vector math + rigid fit (Horn) for SBCollide; test: test_fit.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

struct V3 { float x, y, z; };
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
static float len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

struct Rigid { double R[3][3]; V3 t; float rms; float scale; };

// Horn's quaternion method: rotation R, translation t with b ~= R a + t (least squares); rms in cm
static bool fit(const std::vector<V3>& a, const std::vector<V3>& b, Rigid& out)
{
    size_t n = a.size(); if (n < 3) return false;
    double ca[3]{}, cb[3]{};
    for (size_t i = 0; i < n; ++i) { ca[0] += a[i].x; ca[1] += a[i].y; ca[2] += a[i].z; cb[0] += b[i].x; cb[1] += b[i].y; cb[2] += b[i].z; }
    for (int k = 0; k < 3; ++k) { ca[k] /= n; cb[k] /= n; }
    double S[3][3]{}, sa = 0, sb = 0;
    for (size_t i = 0; i < n; ++i)
    {
        double p[3] = {a[i].x - ca[0], a[i].y - ca[1], a[i].z - ca[2]}, q[3] = {b[i].x - cb[0], b[i].y - cb[1], b[i].z - cb[2]};
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) S[r][c] += p[r] * q[c];
        sa += p[0] * p[0] + p[1] * p[1] + p[2] * p[2]; sb += q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
    }
    double N[4][4] = {
        {S[0][0] + S[1][1] + S[2][2], S[1][2] - S[2][1], S[2][0] - S[0][2], S[0][1] - S[1][0]},
        {S[1][2] - S[2][1], S[0][0] - S[1][1] - S[2][2], S[0][1] + S[1][0], S[2][0] + S[0][2]},
        {S[2][0] - S[0][2], S[0][1] + S[1][0], -S[0][0] + S[1][1] - S[2][2], S[1][2] + S[2][1]},
        {S[0][1] - S[1][0], S[2][0] + S[0][2], S[1][2] + S[2][1], -S[0][0] - S[1][1] + S[2][2]}};
    double V[4][4]{}; for (int i = 0; i < 4; ++i) V[i][i] = 1;
    for (int sweep = 0; sweep < 30; ++sweep)                     // Jacobi eigen-decomposition of the symmetric 4x4
        for (int p = 0; p < 3; ++p) for (int q = p + 1; q < 4; ++q)
        {
            if (std::fabs(N[p][q]) < 1e-12) continue;
            double th = 0.5 * std::atan2(2 * N[p][q], N[q][q] - N[p][p]), c = std::cos(th), s = std::sin(th);
            for (int k = 0; k < 4; ++k) { double kp = N[k][p], kq = N[k][q]; N[k][p] = c * kp - s * kq; N[k][q] = s * kp + c * kq; }
            for (int k = 0; k < 4; ++k) { double pk = N[p][k], qk = N[q][k]; N[p][k] = c * pk - s * qk; N[q][k] = s * pk + c * qk; }
            for (int k = 0; k < 4; ++k) { double kp = V[k][p], kq = V[k][q]; V[k][p] = c * kp - s * kq; V[k][q] = s * kp + c * kq; }
        }
    int m = 0; for (int i = 1; i < 4; ++i) if (N[i][i] > N[m][m]) m = i;
    double w = V[0][m], x = V[1][m], y = V[2][m], z = V[3][m];
    double R[3][3] = {{w * w + x * x - y * y - z * z, 2 * (x * y - w * z), 2 * (x * z + w * y)},
                      {2 * (x * y + w * z), w * w - x * x + y * y - z * z, 2 * (y * z - w * x)},
                      {2 * (x * z - w * y), 2 * (y * z + w * x), w * w - x * x - y * y + z * z}};
    std::memcpy(out.R, R, sizeof R);
    out.t = {float(cb[0] - (R[0][0] * ca[0] + R[0][1] * ca[1] + R[0][2] * ca[2])),
             float(cb[1] - (R[1][0] * ca[0] + R[1][1] * ca[1] + R[1][2] * ca[2])),
             float(cb[2] - (R[2][0] * ca[0] + R[2][1] * ca[1] + R[2][2] * ca[2]))};
    double e = 0;
    for (size_t i = 0; i < n; ++i)
    {
        V3 r = {float(R[0][0] * a[i].x + R[0][1] * a[i].y + R[0][2] * a[i].z) + out.t.x, float(R[1][0] * a[i].x + R[1][1] * a[i].y + R[1][2] * a[i].z) + out.t.y,
                float(R[2][0] * a[i].x + R[2][1] * a[i].y + R[2][2] * a[i].z) + out.t.z};
        V3 d = r - b[i]; e += d.x * d.x + d.y * d.y + d.z * d.z;
    }
    out.rms = float(std::sqrt(e / n)); out.scale = float(std::sqrt(sb / std::max(sa, 1e-9)));
    return true;
}
static V3 apply(const Rigid& T, V3 p)
{
    return {float(T.R[0][0] * p.x + T.R[0][1] * p.y + T.R[0][2] * p.z) + T.t.x, float(T.R[1][0] * p.x + T.R[1][1] * p.y + T.R[1][2] * p.z) + T.t.y,
            float(T.R[2][0] * p.x + T.R[2][1] * p.y + T.R[2][2] * p.z) + T.t.z};
}

// fit, then drop the worst-matching point until rms < tol (springs pinned elsewhere / stale sit far off the frame)
static bool fit_robust(std::vector<V3> a, std::vector<V3> b, Rigid& out, float tol)
{
    while (fit(a, b, out))
    {
        if (out.rms < tol || a.size() <= 3) return out.rms < tol;
        size_t worst = 0; float we = -1;
        for (size_t i = 0; i < a.size(); ++i) { float e = len(apply(out, a[i]) - b[i]); if (e > we) { we = e; worst = i; } }
        a.erase(a.begin() + worst); b.erase(b.begin() + worst);
    }
    return false;
}

// ---- collision helpers (v0.3) ----
struct Q4 { float x, y, z, w; };
static V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 rot(Q4 q, V3 v)                                       // rotate v by unit quaternion q (UE FQuat order x,y,z,w)
{
    V3 u{q.x, q.y, q.z}; V3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
// how far (and which way) a soft sphere (c, R) must move to clear a collider sphere (p, r); zero when apart
static V3 push_out(V3 c, float R, V3 p, float r)
{
    V3 d = c - p; float l = len(d), pen = R + r - l;
    if (pen <= 0) return {0, 0, 0};
    if (l < 1e-4f) return {0, 0, pen};                           // concentric: any direction, up
    return d * (pen / l);
}
// several colliders: per axis keep the largest push each way (two hands squeezing from both sides cancel, one hand
// pressing twice does not double)
static V3 combine(const std::vector<V3>& pushes)
{
    V3 pos{0, 0, 0}, neg{0, 0, 0};
    for (V3 p : pushes)
    {
        pos = {std::max(pos.x, p.x), std::max(pos.y, p.y), std::max(pos.z, p.z)};
        neg = {std::min(neg.x, p.x), std::min(neg.y, p.y), std::min(neg.z, p.z)};
    }
    return pos + neg;
}
static V3 clamp_len(V3 v, float m) { float l = len(v); return l > m && l > 0 ? v * (m / l) : v; }

// ---- phase 2 (hard separation) rotation helpers ----
static Q4 qmul(Q4 a, Q4 b)
{
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
static Q4 qconj(Q4 q) { return {-q.x, -q.y, -q.z, q.w}; }
// shortest rotation taking direction a to direction b, its angle capped at maxRad
static Q4 qfrom_to(V3 a, V3 b, float maxRad)
{
    float la = len(a), lb = len(b); if (la < 1e-4f || lb < 1e-4f) return {0, 0, 0, 1};
    a = a * (1.0f / la); b = b * (1.0f / lb);
    V3 ax = cross(a, b); float s = len(ax), c = dot(a, b);
    if (s < 1e-6f) return {0, 0, 0, 1};                         // parallel (antiparallel never happens for small pushes)
    float ang = std::min(std::atan2(s, c), maxRad) * 0.5f; ax = ax * (std::sin(ang) / s);
    return {ax.x, ax.y, ax.z, std::cos(ang)};
}
static float qangle(Q4 q) { return 2.0f * std::acos(std::clamp(std::fabs(q.w), 0.0f, 1.0f)); }
// rotate a component-space bone transform (rotation r, translation t) by q about pivot
static void rot_about(Q4 q, V3 pivot, Q4& r, V3& t) { t = pivot + rot(q, t - pivot); r = qmul(q, r); }

// closest points between segments p1-q1 and p2-q2 (Ericson, Real-Time Collision Detection 5.1.9); degenerate segments ok
static void seg_closest(V3 p1, V3 q1, V3 p2, V3 q2, V3& c1, V3& c2)
{
    V3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r), s = 0, t = 0;
    if (a <= 1e-8f && e <= 1e-8f) { c1 = p1; c2 = p2; return; }
    if (a <= 1e-8f) t = std::clamp(f / e, 0.0f, 1.0f);
    else
    {
        float c = dot(d1, r);
        if (e <= 1e-8f) s = std::clamp(-c / a, 0.0f, 1.0f);
        else
        {
            float b = dot(d1, d2), den = a * e - b * b;
            s = den > 1e-8f ? std::clamp((b * f - c * e) / den, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0) { t = 0; s = std::clamp(-c / a, 0.0f, 1.0f); }
            else if (t > 1) { t = 1; s = std::clamp((b - c) / a, 0.0f, 1.0f); }
        }
    }
    c1 = p1 + d1 * s; c2 = p2 + d2 * t;
}

// normalized lerp toward b along the short arc (t in 0..1); good enough for per-frame smoothing
static Q4 qnlerp(Q4 a, Q4 b, float t)
{
    float s = (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) < 0 ? -t : t, u = 1 - t;
    Q4 r{a.x * u + b.x * s, a.y * u + b.y * s, a.z * u + b.z * s, a.w * u + b.w * s};
    float l = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w);
    return l > 1e-8f ? Q4{r.x / l, r.y / l, r.z / l, r.w / l} : Q4{0, 0, 0, 1};
}

// two-bone IK: root R stays, end goes to target T (clamped to reach), the mid joint lies in the plane of R-T and `pole`
// (a direction from R toward where the elbow/knee should point). Bone lengths come from the current R, M, E.
static void two_bone(V3 R, V3 M, V3 E, V3 T, V3 pole, V3& M2, V3& E2)
{
    float a = len(M - R), b = len(E - M);
    V3 d = T - R; float dl = len(d);
    if (a < 1e-4f || b < 1e-4f || dl < 1e-4f) { M2 = M; E2 = E; return; }
    V3 dn = d * (1.0f / dl);
    dl = std::clamp(dl, std::fabs(a - b) + 1e-3f, a + b - 1e-3f);
    V3 pp = pole - dn * dot(pole, dn); float pl = len(pp);
    if (pl < 1e-4f) { pp = (M - R) - dn * dot(M - R, dn); pl = len(pp); }
    if (pl < 1e-4f)
    {   // fully straight limb, no usable pole: bend about any axis perpendicular to the reach line (bone lengths stay exact)
        V3 w = std::fabs(dn.z) < 0.9f ? V3{0, 0, 1} : V3{1, 0, 0};
        pp = w - dn * dot(w, dn); pl = len(pp);
    }
    pp = pp * (1.0f / pl);
    float ca = std::clamp((a * a + dl * dl - b * b) / (2 * a * dl), -1.0f, 1.0f), sa = std::sqrt(1 - ca * ca);
    M2 = R + dn * (a * ca) + pp * (a * sa); E2 = R + dn * dl;
}
// rotation by `ang` radians about unit axis `ax`
static Q4 qaxis(V3 ax, float ang) { float s = std::sin(ang * 0.5f); return {ax.x * s, ax.y * s, ax.z * s, std::cos(ang * 0.5f)}; }
