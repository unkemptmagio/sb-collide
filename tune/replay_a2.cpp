// replay_a2.cpp (agent 2): multi-actor replay (as replay2.cpp) PLUS the offline metrics computed in C++, one JSON line out.
//   replay_a2 <in.bin> <body.bin> [key=value ...]
// in.bin: i32 nActors; per actor {i32 movable, i32 nBones, per bone {i32 parent, i32 len, name}, i32 nShapes, per shape
//   {i32 len, bone name, i32 type, f32 c[3], q[4] xyzw, r, half, ext[3]}}; i32 nFrames, f32 dt; then per frame, per actor:
//   bones {q xyzw, t xyz} (7 f32, a shared world frame).   (same as replay2)
// body.bin: the offline skin model per actor {i32 nParts, per part {i32 bone, i32 nU, f32 c[3], f32 U[nU*3], f32 r[nU],
//   i32 nPts, f32 loc[nPts*3]}}  (harness.py write_body; the C++ port of tools/body.py _skin_n + tune.metrics).
// Metrics (stdout, one JSON line):
//   ov0/ov1     mean over every stepm-th frame of skin depth past TOL, both directions: animation / after the solver
//   jerk0/1     mean |second difference| of the key bones (hands, feet, calves, forearms, head, spine2), animation / solver
//   max_step_cm / max_step_deg / mean_frame_max_step_cm / snap_bone_frames
//               frame-to-frame change of the solver's own correction (edited minus animated pose): the snap / jitter measure
//   ms_*        wall ms per frame of the whole solver block (shapeCaps + every movable actor's step)
// Unknown keys are reported on stderr and ignored (plugin-only settings do not matter offline).
#include "../solver.hpp"
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <chrono>
#include <algorithm>
#include <map>

static bool g_bad = false;   // set by any short read / absurd size while loading; main() then exits 1 instead of caching garbage
static bool rd(FILE* f, void* p, size_t n) { bool ok = fread(p, 1, n, f) == n; if (!ok) g_bad = true; return ok; }
static std::wstring rdName(FILE* f) { int32_t l = 0; rd(f, &l, 4); if (l < 0 || l > 4096) { g_bad = true; return L""; } std::string s(l, '\0'); rd(f, s.data(), l); return std::wstring(s.begin(), s.end()); }

struct Actor
{
    bool movable = false; int nB = 0; std::vector<int> par; std::vector<std::wstring> names; std::vector<ShapeDef> shapes;
    SepSolver S; std::vector<Xf> cs, anim; int pelvis = -1; std::vector<ShapeDef> hands;
};

static const double TOL = 2.5;
struct Part { int bone = 0; double c[3] = {0, 0, 0}; std::vector<float> U, r; double rmax = -1e30; std::vector<float> loc; };

static void q2m(const Q4& q, double R[9])
{
    double x = q.x, y = q.y, z = q.z, w = q.w, n = std::sqrt(x * x + y * y + z * z + w * w); if (n > 0) { x /= n; y /= n; z /= n; w /= n; }
    R[0] = 1 - 2 * (y * y + z * z); R[1] = 2 * (x * y - z * w); R[2] = 2 * (x * z + y * w);
    R[3] = 2 * (x * y + z * w); R[4] = 1 - 2 * (x * x + z * z); R[5] = 2 * (y * z - x * w);
    R[6] = 2 * (x * z - y * w); R[7] = 2 * (y * z + x * w); R[8] = 1 - 2 * (x * x + y * y);
}

// overlap of actor A's skin points inside actor B's body (tools/body.py _skin_n), poses csA / csB in the shared world frame
static double overlapOf(const std::vector<Part>& ptsA, const std::vector<Xf>& csA, const std::vector<Part>& bodyB, const std::vector<Xf>& csB)
{
    std::vector<double> RB(bodyB.size() * 9); for (size_t j = 0; j < bodyB.size(); ++j) q2m(csB[bodyB[j].bone].q, &RB[j * 9]);
    double tot = 0;
    for (const auto& pa : ptsA)
    {
        double R[9]; q2m(csA[pa.bone].q, R); const V3 T = csA[pa.bone].t;
        for (size_t k = 0; k + 2 < pa.loc.size(); k += 3)
        {
            double lx = pa.loc[k], ly = pa.loc[k + 1], lz = pa.loc[k + 2];
            double p[3] = {T.x + R[0] * lx + R[1] * ly + R[2] * lz, T.y + R[3] * lx + R[4] * ly + R[5] * lz, T.z + R[6] * lx + R[7] * ly + R[8] * lz};
            double best = -TOL;                                            // only a depth beyond TOL counts, so nothing shallower can matter (exact)
            for (size_t j = 0; j < bodyB.size(); ++j)
            {
                const Part& b = bodyB[j]; const Xf& x = csB[b.bone]; const double* Rb = &RB[j * 9];
                double d0 = p[0] - x.t.x, d1 = p[1] - x.t.y, d2 = p[2] - x.t.z;
                double l0 = Rb[0] * d0 + Rb[3] * d1 + Rb[6] * d2 - b.c[0], l1 = Rb[1] * d0 + Rb[4] * d1 + Rb[7] * d2 - b.c[1], l2 = Rb[2] * d0 + Rb[5] * d1 + Rb[8] * d2 - b.c[2];
                double d = std::sqrt(l0 * l0 + l1 * l1 + l2 * l2);
                if (d - b.rmax >= best) continue;                          // cannot beat the best so far (exact cull)
                double s = 1.0 / std::max(d, 1e-6); l0 *= s; l1 *= s; l2 *= s;
                double rr = -1e30; const float* U = b.U.data();
                for (size_t m = 0; m < b.r.size(); ++m) if (l0 * U[3 * m] + l1 * U[3 * m + 1] + l2 * U[3 * m + 2] > 0.97 && b.r[m] > rr) rr = b.r[m];
                if (rr > -1e29 && d - rr < best) best = d - rr;
            }
            tot += std::max(0.0, -best - TOL);
        }
    }
    return tot;
}

static double angleBetween(const Q4& a, const Q4& b)
{   // degrees of the rotation taking a to b
    double na = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z + a.w * a.w), nb = std::sqrt(b.x * b.x + b.y * b.y + b.z * b.z + b.w * b.w);
    double d = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) / std::max(1e-12, na * nb); d = std::min(1.0, d);
    return 2.0 * std::acos(d) * 180.0 / 3.14159265358979;
}
static Q4 qmulc(const Q4& a, const Q4& b)   // a * conj(b)
{
    Q4 c{-b.x, -b.y, -b.z, b.w};
    return {a.w * c.x + a.x * c.w + a.y * c.z - a.z * c.y, a.w * c.y - a.x * c.z + a.y * c.w + a.z * c.x, a.w * c.z + a.x * c.y - a.y * c.x + a.z * c.w, a.w * c.w - a.x * c.x - a.y * c.y - a.z * c.z};
}
static double nowMs() { using C = std::chrono::steady_clock; return std::chrono::duration<double, std::milli>(C::now().time_since_epoch()).count(); }
static double len3(V3 v) { return std::sqrt((double)v.x * v.x + (double)v.y * v.y + (double)v.z * v.z); }

int main(int argc, char** argv)
{
    SepParams P;
    std::map<std::string, float*> keys = {{"sep_strength", &P.sep_strength}, {"sep_rate", &P.sep_rate}, {"max_spine_deg", &P.max_spine_deg},
        {"max_head_deg", &P.max_head_deg}, {"head_pin_cm", &P.head_pin_cm}, {"pin_dist", &P.pin_dist}, {"max_reach_cm", &P.max_reach_cm},
        {"arm_swivel_deg", &P.arm_swivel_deg}, {"leg_swivel_deg", &P.leg_swivel_deg}, {"swivel_speed_deg", &P.swivel_speed_deg},
        {"finger_w", &P.finger_w}, {"finger_r", &P.finger_r}, {"finger_max", &P.finger_max}, {"pin_reach_cm", &P.pin_reach_cm}};
    if (argc == 2 && !std::strcmp(argv[1], "--keys"))      // the settings this replay simulates (harness.py caches / passes only these)
    {
        for (auto& kv : keys) std::printf("%s=%g ", kv.first.c_str(), *kv.second);   // key=default (the solver.hpp SepParams value)
        std::printf("pin_feet=%d share=0 shape_pad_cm=0 guard=1 stepm=10\n", P.pin_feet ? 1 : 0); return 0;
    }
    if (argc < 3) { std::puts("usage: replay_a2 in.bin body.bin [key=value ...] | replay_a2 --keys"); return 2; }
    float share = 0, pad = 0, guard = 1; int stepm = 10;
    for (int i = 3; i < argc; ++i)
    {
        const char* eq = std::strchr(argv[i], '='); if (!eq) continue;
        std::string k(argv[i], size_t(eq - argv[i])); char* endp = nullptr; float v = (float)std::strtod(eq + 1, &endp);
        if (endp == eq + 1 || *endp) { std::fprintf(stderr, "bad value in %s\n", argv[i]); return 2; }
        if (k == "pin_feet") P.pin_feet = v != 0; else if (k == "share") share = v; else if (k == "pad" || k == "shape_pad_cm") pad = v; else if (k == "guard") guard = v;
        else if (k == "stepm") stepm = std::max(1, (int)v); else if (keys.count(k)) *keys[k] = v;
        else std::fprintf(stderr, "ignored key %s\n", k.c_str());
    }
    FILE* f = std::fopen(argv[1], "rb"); if (!f) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
    int32_t nA = 0; rd(f, &nA, 4);
    if (g_bad || nA < 1 || nA > 8) { std::fprintf(stderr, "bad input header in %s\n", argv[1]); return 1; }
    std::vector<Actor> A(nA); int nMov = 0;
    for (auto& a : A)
    {
        int32_t mv = 0, nB = 0; rd(f, &mv, 4); rd(f, &nB, 4); if (g_bad || nB < 1 || nB > 5000) { std::fprintf(stderr, "bad bone count in %s\n", argv[1]); return 1; } a.movable = mv != 0; a.nB = nB; nMov += a.movable;
        a.par.resize(nB); a.names.resize(nB);
        for (int i = 0; i < nB; ++i) { int32_t p; rd(f, &p, 4); a.par[i] = p; a.names[i] = rdName(f); }
        int32_t nS = 0; rd(f, &nS, 4); if (g_bad || nS < 0 || nS > 5000) { std::fprintf(stderr, "bad shape count in %s\n", argv[1]); return 1; }
        for (int i = 0; i < nS; ++i)
        {
            ShapeDef d; d.bone = rdName(f); int32_t t; rd(f, &t, 4); d.type = t; float v[12]; rd(f, v, 48);
            d.c = {v[0], v[1], v[2]}; d.q = {v[3], v[4], v[5], v[6]}; d.r = v[7]; d.half = v[8]; d.ext = {v[9], v[10], v[11]};
            a.shapes.push_back(d);
        }
        a.hands = handShapes(a.shapes, a.names); bindShapes(a.shapes, a.names); a.S.bind(a.names, a.par);
        for (int i = 0; i < nB; ++i) if (a.names[i] == L"Bip001-Pelvis") a.pelvis = i;
        a.cs.resize(nB);
    }
    int32_t nF = 0; float dt = 1.0f / 30; rd(f, &nF, 4); rd(f, &dt, 4);
    if (g_bad || nF < 1 || nF > 100000) { std::fprintf(stderr, "bad frame count in %s\n", argv[1]); return 1; }
    std::vector<std::vector<Part>> body(nA);
    {
        FILE* b = std::fopen(argv[2], "rb"); if (!b) { std::fprintf(stderr, "cannot open %s\n", argv[2]); return 1; }
        for (int j = 0; j < nA; ++j)
        {
            int32_t nP = 0; rd(b, &nP, 4); if (g_bad || nP < 0 || nP > 5000) { std::fprintf(stderr, "bad body file %s\n", argv[2]); return 1; } body[j].resize(nP);
            for (auto& p : body[j])
            {
                int32_t bi = -1, nU = 0, nPt = 0; rd(b, &bi, 4); p.bone = bi; rd(b, &nU, 4);
                if (g_bad || bi < 0 || bi >= A[j].nB || nU < 0 || nU > 100000) { std::fprintf(stderr, "bad body part in %s\n", argv[2]); return 1; } float c[3]; rd(b, c, 12); p.c[0] = c[0]; p.c[1] = c[1]; p.c[2] = c[2];
                p.U.resize(size_t(nU) * 3); p.r.resize(nU); rd(b, p.U.data(), size_t(nU) * 12); rd(b, p.r.data(), size_t(nU) * 4);
                for (float x : p.r) p.rmax = std::max(p.rmax, (double)x);
                rd(b, &nPt, 4); if (g_bad || nPt < 0 || nPt > 100000) { std::fprintf(stderr, "bad body points in %s\n", argv[2]); return 1; } p.loc.resize(size_t(nPt) * 3); rd(b, p.loc.data(), size_t(nPt) * 12);
            }
        }
        std::fclose(b); if (g_bad) { std::fprintf(stderr, "truncated body file %s\n", argv[2]); return 1; }
    }
    static const wchar_t* KEYN[] = {L"Bip001-L-Hand", L"Bip001-R-Hand", L"Bip001-L-Foot", L"Bip001-R-Foot", L"Bip001-L-Calf", L"Bip001-R-Calf",
                                    L"Bip001-L-Forearm", L"Bip001-R-Forearm", L"Bip001-Head", L"Bip001-Spine2"};   // tune.py KEY
    std::vector<std::vector<int>> keyIdx(nA);
    for (int j = 0; j < nA; ++j) for (auto n : KEYN) for (int i = 0; i < A[j].nB; ++i) if (A[j].names[i] == n) keyIdx[j].push_back(i);

    SepParams Pm = P; Pm.sep_strength = P.sep_strength * (share > 0 ? share : (nMov > 0 ? 1.0f / nMov : 1.0f));
    std::vector<float> fr(7);
    auto id = [](V3 p) { return p; };
    std::vector<std::vector<Xf>> prevEd(nA), prevAn(nA), prevPrevEd(nA), prevPrevAn(nA);
    std::vector<std::vector<V3>> dPrev(nA); std::vector<std::vector<Q4>> qPrev(nA);
    double ov0 = 0, ov1 = 0, jerk0 = 0, jerk1 = 0, maxStepCm = 0, sumFrameMax = 0, maxStepDeg = 0, maxCorrCm = 0;
    long nOv = 0, nJ = 0, nSnap = 0, nSteps = 0;
    std::vector<double> ms;
    for (int k = 0; k < nF; ++k)
    {
        for (auto& a : A)
            for (int i = 0; i < a.nB; ++i) { if (!rd(f, fr.data(), 28)) { std::fprintf(stderr, "short input at frame %d\n", k); return 1; } a.cs[i] = {{fr[0], fr[1], fr[2], fr[3]}, {fr[4], fr[5], fr[6]}, 0, {1, 1, 1}, 0}; }
        std::vector<std::vector<Xf>> animF(nA); for (int j = 0; j < nA; ++j) animF[j] = A[j].cs;
        if (k % stepm == 0 && nA >= 2) ov0 += overlapOf(body[0], animF[0], body[1], animF[1]) + overlapOf(body[1], animF[1], body[0], animF[0]);
        double t0 = nowMs();
        std::vector<std::vector<Cap>> caps(nA), hcaps(nA);
        for (int j = 0; j < nA; ++j) { A[j].anim = A[j].cs; shapeCaps(A[j].shapes, A[j].anim.data(), id, caps[j]); for (auto& c : caps[j]) c.r += pad; if (guard) shapeCaps(A[j].hands, A[j].anim.data(), id, hcaps[j]); }
        for (int j = 0; j < nA; ++j)
        {
            if (!A[j].movable) continue;
            std::vector<Cap> cols, gd; std::vector<V3> pel;
            for (int m = 0; m < nA; ++m) if (m != j) { cols.insert(cols.end(), caps[m].begin(), caps[m].end()); gd.insert(gd.end(), hcaps[m].begin(), hcaps[m].end()); if (A[m].pelvis >= 0) pel.push_back(A[m].anim[A[m].pelvis].t); }
            A[j].S.step(A[j].cs.data(), A[j].anim.data(), cols, pel, dt, Pm, gd);
        }
        ms.push_back(nowMs() - t0);
        if (k % stepm == 0 && nA >= 2) { ov1 += overlapOf(body[0], A[0].cs, body[1], A[1].cs) + overlapOf(body[1], A[1].cs, body[0], A[0].cs); ++nOv; }
        for (int j = 0; j < nA; ++j)
        {
            if (k >= 2) for (int i : keyIdx[j])
            {
                auto acc = [&](const Xf& c, const Xf& b, const Xf& a2) { return len3({c.t.x - 2 * b.t.x + a2.t.x, c.t.y - 2 * b.t.y + a2.t.y, c.t.z - 2 * b.t.z + a2.t.z}); };
                jerk1 += acc(A[j].cs[i], prevEd[j][i], prevPrevEd[j][i]); jerk0 += acc(animF[j][i], prevAn[j][i], prevPrevAn[j][i]); ++nJ;
            }
            // snap: frame-to-frame change of the solver's own correction (edited minus animated), per bone
            double fmax = 0; std::vector<V3> d(A[j].nB); std::vector<Q4> qd(A[j].nB);
            for (int i = 0; i < A[j].nB; ++i)
            {
                d[i] = {A[j].cs[i].t.x - animF[j][i].t.x, A[j].cs[i].t.y - animF[j][i].t.y, A[j].cs[i].t.z - animF[j][i].t.z};
                qd[i] = qmulc(A[j].cs[i].q, animF[j][i].q);
                maxCorrCm = std::max(maxCorrCm, len3(d[i]));
                if (k > 0 && A[j].movable)
                {
                    double s = len3({d[i].x - dPrev[j][i].x, d[i].y - dPrev[j][i].y, d[i].z - dPrev[j][i].z});
                    double ang = angleBetween(qd[i], qPrev[j][i]);
                    fmax = std::max(fmax, s); maxStepCm = std::max(maxStepCm, s); maxStepDeg = std::max(maxStepDeg, ang);
                    if (s > 3.0 || ang > 10.0) ++nSnap;
                }
            }
            if (k > 0 && A[j].movable) { sumFrameMax += fmax; ++nSteps; }
            dPrev[j] = d; qPrev[j] = qd;
            prevPrevEd[j] = prevEd[j]; prevPrevAn[j] = prevAn[j]; prevEd[j] = A[j].cs; prevAn[j] = animF[j];
        }
    }
    std::fclose(f);
    std::sort(ms.begin(), ms.end()); double sum = 0; for (double x : ms) sum += x;
    double mean = nF ? sum / nF : 0, p95 = ms.empty() ? 0 : ms[size_t(0.95 * (ms.size() - 1))], mx = ms.empty() ? 0 : ms.back();
    std::printf("{\"frames\":%d,\"actors\":%d,\"ov0\":%.4f,\"ov1\":%.4f,\"jerk0\":%.6f,\"jerk1\":%.6f,\"max_step_cm\":%.4f,\"mean_frame_max_step_cm\":%.4f,"
                "\"max_step_deg\":%.4f,\"snap_bone_frames\":%ld,\"max_corr_cm\":%.3f,\"ms_mean\":%.4f,\"ms_p95\":%.4f,\"ms_max\":%.4f}\n",
                nF, nA, nOv ? ov0 / nOv : 0.0, nOv ? ov1 / nOv : 0.0, nJ ? jerk0 / nJ : 0.0, nJ ? jerk1 / nJ : 0.0, maxStepCm, nSteps ? sumFrameMax / nSteps : 0.0,
                maxStepDeg, nSnap, maxCorrCm, mean, p95, mx);
    return 0;
}
