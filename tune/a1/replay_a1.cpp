// replay2.cpp: multi-actor version of replay.cpp. Every actor collides as its physics-asset shapes (../solver.hpp
// shapeCaps); every movable actor runs the separation solver against all the others, the correction split evenly.
//   replay2 <in.bin> <out.bin> [key=value ...]
// in.bin: i32 nActors; per actor {i32 movable, i32 nBones, per bone {i32 parent, i32 len, name}, i32 nShapes, per shape
//   {i32 len, bone name, i32 type, f32 c[3], q[4] xyzw, r, half, ext[3]}}; i32 nFrames, f32 dt; then per frame, per actor:
//   bones {q xyzw, t xyz} (7 f32, a shared world frame).
// out.bin: per frame, per actor: bones {q, t} (7 f32) after the edit, then stats: gap, headPinned, chain deg x nChains,
//   per limb {pinned, reach cm, swivel deg, capHit}.
#include "../../solver.hpp"
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <map>

static bool rd(FILE* f, void* p, size_t n) { return fread(p, 1, n, f) == n; }
static std::wstring rdName(FILE* f) { int32_t l = 0; rd(f, &l, 4); std::string s(l, '\0'); rd(f, s.data(), l); return std::wstring(s.begin(), s.end()); }

// offline skin model (a1/dumpbody.py): the tuner's metric of record, in C++
struct SkinPart { int bi; V3 c; std::vector<V3> U; std::vector<float> r; float rmax = 0; };
static std::vector<SkinPart> loadSkin(const char* path, const std::vector<std::wstring>& names)
{
    std::vector<SkinPart> out; FILE* f = std::fopen(path, "rb"); if (!f) return out;
    int32_t n = 0; rd(f, &n, 4);
    for (int p = 0; p < n; ++p)
    {
        std::wstring nm = rdName(f); float c[3]; rd(f, c, 12); int32_t m = 0; rd(f, &m, 4);
        std::vector<float> U(m * 3), r(m); rd(f, U.data(), 12 * m); rd(f, r.data(), 4 * m);
        SkinPart sp; sp.bi = -1; for (int i = 0; i < (int)names.size(); ++i) if (names[i] == nm) { sp.bi = i; break; }
        if (sp.bi < 0) continue;
        sp.c = {c[0], c[1], c[2]}; for (int i = 0; i < m; ++i) { sp.U.push_back({U[3 * i], U[3 * i + 1], U[3 * i + 2]}); sp.r.push_back(r[i]); sp.rmax = std::max(sp.rmax, r[i]); }
        out.push_back(std::move(sp));
    }
    std::fclose(f); return out;
}
// sum of skin depth past TOL of A's sample points inside B's body (body.py _skin_n / tune.metrics)
static std::map<std::pair<std::string,std::string>, double> g_pair; static bool g_pairOn = false; static const std::vector<std::wstring>* g_nA = nullptr; static const std::vector<std::wstring>* g_nB = nullptr;
static double skinOv(const std::vector<SkinPart>& A, const Xf* ca, const std::vector<SkinPart>& B, const Xf* cb, std::vector<double>* acc = nullptr)
{
    double tot = 0;
    for (size_t ip = 0; ip < A.size(); ++ip)
    {
        auto& pa = A[ip]; double t0 = tot;
        int k = std::max(1, (int)pa.r.size() / 40);
        for (size_t j = 0; j < pa.r.size(); j += k)
        {
            V3 loc = pa.c + pa.U[j] * pa.r[j]; V3 w = ca[pa.bi].t + rot(ca[pa.bi].q, loc); float best = 1e9f;
            int bestB = -1; float bestD = 1e9f;
            for (auto& pb : B)
            {
                V3 l = rot(qconj(cb[pb.bi].q), w - cb[pb.bi].t) - pb.c; float d = len(l);
                if (d - pb.rmax > -2.5f) continue;
                V3 u = l * (1.0f / std::max(d, 1e-6f)); float rr = -1e9f;
                for (size_t m = 0; m < pb.U.size(); ++m) if (dot(u, pb.U[m]) > 0.97f) rr = std::max(rr, pb.r[m]);
                if (rr > -1e8f && d - rr < best) { best = d - rr; bestB = pb.bi; }
            }
            if (best < 1e8f) { float o = std::max(0.0f, -best - 2.5f); tot += o; if (g_pairOn && o > 0 && g_nA) { auto w1 = (*g_nA)[pa.bi], w2 = (*g_nB)[bestB]; g_pair[{std::string(w1.begin(), w1.end()), std::string(w2.begin(), w2.end())}] += o; } }
        }
        if (acc) (*acc)[ip] += tot - t0;
    }
    return tot;
}

struct Actor
{
    bool movable = false; int nB = 0; std::vector<int> par; std::vector<std::wstring> names; std::vector<ShapeDef> shapes;
    SepSolver S; std::vector<Xf> cs, anim; std::vector<SkinPart> skin; int pelvis = -1; std::vector<ShapeDef> hands;
};

int main(int argc, char** argv)
{
    if (argc < 3) { std::puts("usage: replay2 in.bin out.bin [key=value ...]"); return 2; }
    SepParams P;
    std::map<std::string, float*> keys = {{"sep_strength", &P.sep_strength}, {"sep_rate", &P.sep_rate}, {"max_spine_deg", &P.max_spine_deg},
        {"max_head_deg", &P.max_head_deg}, {"head_pin_cm", &P.head_pin_cm}, {"pin_dist", &P.pin_dist}, {"max_reach_cm", &P.max_reach_cm},
        {"arm_swivel_deg", &P.arm_swivel_deg}, {"leg_swivel_deg", &P.leg_swivel_deg}, {"swivel_speed_deg", &P.swivel_speed_deg}, {"finger_w", &P.finger_w}, {"finger_r", &P.finger_r}};
    bool detail = false; std::string skinPath[2]; float share = 0, pad = 0, guard = 1;                                   // share 0 = split evenly; pad = cm added to every shape radius
    for (int i = 3; i < argc; ++i)
    {
        const char* eq = std::strchr(argv[i], '='); if (!eq) continue;
        std::string k(argv[i], size_t(eq - argv[i])); float v = (float)std::atof(eq + 1);
        if (k == "detail") { detail = v != 0; continue; }
        if (k == "skin0" || k == "skin1") { skinPath[k[4] - '0'] = eq + 1; continue; }
        if (k == "pin_feet") P.pin_feet = v != 0; else if (k == "share") share = v; else if (k == "pad") pad = v; else if (k == "guard") guard = v; else if (keys.count(k)) *keys[k] = v;
        else { std::fprintf(stderr, "unknown key %s\n", k.c_str()); return 2; }
    }
    FILE* f = std::fopen(argv[1], "rb"); if (!f) return 1;
    int32_t nA = 0; rd(f, &nA, 4);
    std::vector<Actor> A(nA);
    int nMov = 0;
    for (auto& a : A)
    {
        int32_t mv = 0, nB = 0; rd(f, &mv, 4); rd(f, &nB, 4); a.movable = mv != 0; a.nB = nB; nMov += a.movable;
        a.par.resize(nB); a.names.resize(nB);
        for (int i = 0; i < nB; ++i) { int32_t p; rd(f, &p, 4); a.par[i] = p; a.names[i] = rdName(f); }
        int32_t nS = 0; rd(f, &nS, 4);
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
    for (int j = 0; j < nA && j < 2; ++j) if (!skinPath[j].empty()) A[j].skin = loadSkin(skinPath[j].c_str(), A[j].names);
    double sA = 0, sS = 0; int sN = 0; std::vector<std::vector<double>> dA(2), dS(2);
    int32_t nF = 0; float dt = 1.0f / 30; rd(f, &nF, 4); rd(f, &dt, 4);
    SepParams Pm = P; Pm.sep_strength = P.sep_strength * (share > 0 ? share : (nMov > 0 ? 1.0f / nMov : 1.0f));
    FILE* o = std::fopen(argv[2], "wb"); if (!o) return 1;
    std::vector<float> fr(7), outv;
    auto id = [](V3 p) { return p; };
    // fast capsule metric (stderr): overlap of the actors' unpadded shapes, animated vs solved, and key-bone jerk
    double mOvA = 0, mOvS = 0, mJA = 0, mJS = 0; int mN = 0, mJN = 0; std::vector<std::vector<int>> key(nA);
    for (int j = 0; j < nA; ++j) for (int i = 0; i < A[j].nB; ++i) { auto& n = A[j].names[i];
        for (const wchar_t* w : {L"Bip001-L-Hand", L"Bip001-R-Hand", L"Bip001-L-Foot", L"Bip001-R-Foot", L"Bip001-L-Calf", L"Bip001-R-Calf", L"Bip001-L-Forearm", L"Bip001-R-Forearm", L"Bip001-Head", L"Bip001-Spine2"}) if (n == w) key[j].push_back(i); }
    std::vector<std::vector<std::vector<V3>>> hA(3, std::vector<std::vector<V3>>(nA)), hS = hA;
    auto totOv = [&](const std::vector<std::vector<Cap>>& c) { double s = 0; for (int a = 0; a < nA; ++a) for (int b = a + 1; b < nA; ++b) for (auto& x : c[a]) for (auto& y : c[b]) { V3 p, q; seg_closest(x.p, x.q, y.p, y.q, p, q); s += std::max(0.0f, x.r + y.r + pad - len(p - q)); } return s; };
    for (int k = 0; k < nF; ++k)
    {
        for (auto& a : A)
            for (int i = 0; i < a.nB; ++i) { rd(f, fr.data(), 28); a.cs[i] = {{fr[0], fr[1], fr[2], fr[3]}, {fr[4], fr[5], fr[6]}, 0, {1, 1, 1}, 0}; }
        std::vector<std::vector<Cap>> caps(nA), hcaps(nA);
        for (int j = 0; j < nA; ++j) { A[j].anim = A[j].cs; shapeCaps(A[j].shapes, A[j].anim.data(), id, caps[j]); for (auto& c : caps[j]) c.r += pad; if (guard) shapeCaps(A[j].hands, A[j].anim.data(), id, hcaps[j]); }
        for (int j = 0; j < nA; ++j)
        {
            if (!A[j].movable) continue;
            std::vector<Cap> cols, gd; std::vector<V3> pel;
            for (int m = 0; m < nA; ++m) if (m != j) { cols.insert(cols.end(), caps[m].begin(), caps[m].end()); gd.insert(gd.end(), hcaps[m].begin(), hcaps[m].end()); if (A[m].pelvis >= 0) pel.push_back(A[m].anim[A[m].pelvis].t); }
            A[j].S.step(A[j].cs.data(), A[j].anim.data(), cols, pel, dt, Pm, gd);
            if (getenv("A1_SEQ")) { caps[j].clear(); shapeCaps(A[j].shapes, A[j].cs.data(), id, caps[j]); for (auto& c : caps[j]) c.r += pad; hcaps[j].clear(); if (guard) shapeCaps(A[j].hands, A[j].cs.data(), id, hcaps[j]); }
        }
        {   std::vector<std::vector<Cap>> ca(nA), cs2(nA);
            for (int j = 0; j < nA; ++j) { shapeCaps(A[j].shapes, A[j].anim.data(), id, ca[j]); shapeCaps(A[j].shapes, A[j].cs.data(), id, cs2[j]); }
            if (k % 10 == 0 && nA == 2 && !A[0].skin.empty() && !A[1].skin.empty())
            { for (int j = 0; j < 2; ++j) { dA[j].resize(A[j].skin.size()); dS[j].resize(A[j].skin.size()); }
              sA += skinOv(A[0].skin, A[0].anim.data(), A[1].skin, A[1].anim.data(), &dA[0]) + skinOv(A[1].skin, A[1].anim.data(), A[0].skin, A[0].anim.data(), &dA[1]);
              g_pairOn = detail; g_nA = &A[0].names; g_nB = &A[1].names; sS += skinOv(A[0].skin, A[0].cs.data(), A[1].skin, A[1].cs.data(), &dS[0]);
              g_nA = &A[1].names; g_nB = &A[0].names; sS += skinOv(A[1].skin, A[1].cs.data(), A[0].skin, A[0].cs.data(), &dS[1]); g_pairOn = false; ++sN; }
            if (getenv("A1_FR") && k == atoi(getenv("A1_FR")) && nA == 2)
            {   int rc = -1; for (int i = 0; i < A[1].nB; ++i) if (A[1].names[i] == L"Bip001-R-Calf") rc = i;
                for (int i = 0; i < A[0].nB; ++i) if (A[0].names[i].find(L"Finger") != std::wstring::npos || A[0].names[i] == L"Bip001-L-Hand")
                {   V3 pa = A[0].anim[i].t, ps = A[0].cs[i].t; float da = 1e9f, ds = 1e9f;
                    for (auto& c : ca[1]) { V3 x, y; seg_closest(pa, pa, c.p, c.q, x, y); da = std::min(da, len(x - y) - c.r); }
                    for (auto& c : ca[1]) { V3 x, y; seg_closest(ps, ps, c.p, c.q, x, y); ds = std::min(ds, len(x - y) - c.r); }
                    std::wstring w = A[0].names[i];
                    std::fprintf(stderr, "F %s anim(%.1f %.1f %.1f) solved(%.1f %.1f %.1f) capdist %.1f -> %.1f  calfbone dist %.1f -> %.1f\n", std::string(w.begin(), w.end()).c_str(), pa.x, pa.y, pa.z, ps.x, ps.y, ps.z, da, ds, len(pa - A[1].anim[rc].t), len(ps - A[1].anim[rc].t)); }
            }
            mOvA += totOv(ca); mOvS += totOv(cs2); ++mN;
            for (int j = 0; j < nA; ++j) { std::vector<V3> pa, ps; for (int i : key[j]) { pa.push_back(A[j].anim[i].t); ps.push_back(A[j].cs[i].t); } hA[0][j] = hA[1][j]; hA[1][j] = hA[2][j]; hA[2][j] = pa; hS[0][j] = hS[1][j]; hS[1][j] = hS[2][j]; hS[2][j] = ps; }
            if (k >= 2) { for (int j = 0; j < nA; ++j) for (size_t i = 0; i < key[j].size(); ++i) { mJA += len(hA[2][j][i] - hA[1][j][i] * 2.0f + hA[0][j][i]); mJS += len(hS[2][j][i] - hS[1][j][i] * 2.0f + hS[0][j][i]); ++mJN; } }
        }
        outv.clear();
        for (auto& a : A)
        {
            for (auto& x : a.cs) outv.insert(outv.end(), {x.q.x, x.q.y, x.q.z, x.q.w, x.t.x, x.t.y, x.t.z});
            outv.push_back(a.S.gap > 1e8f ? 99.0f : a.S.gap); outv.push_back(a.S.headPinned ? 1.0f : 0.0f);
            for (auto& ch : a.S.chains) outv.push_back(a.movable ? ch.deg : 0.0f);
            for (auto& L : a.S.limbs) outv.insert(outv.end(), {a.movable && L.pinned ? 1.0f : 0.0f, a.movable ? L.logReach : 0.0f, a.movable ? L.logSwivel : 0.0f, a.movable && L.capHit ? 1.0f : 0.0f});
        }
        std::fwrite(outv.data(), 4, outv.size(), o);
    }
    std::fclose(f); std::fclose(o);
    std::fprintf(stderr, "%.3f %.3f %.5f %.5f\n", mOvA / std::max(1, mN), mOvS / std::max(1, mN), mJA / std::max(1, mJN), mJS / std::max(1, mJN));
    std::fprintf(stderr, "%.3f %.3f\n", sA / std::max(1, sN), sS / std::max(1, sN));
    if (detail) for (int j = 0; j < 2; ++j) for (size_t i = 0; i < dA[j].size(); ++i) if (std::fabs(dS[j][i] - dA[j][i]) / std::max(1, sN) > 3) { std::wstring w = A[j].names[A[j].skin[i].bi]; std::fprintf(stderr, "D %d %s %.1f %.1f\n", j, std::string(w.begin(), w.end()).c_str(), dA[j][i] / std::max(1, sN), dS[j][i] / std::max(1, sN)); }
    if (detail) for (auto& kv : g_pair) if (kv.second / std::max(1, sN) > 8) std::fprintf(stderr, "P %s in %s %.1f\n", kv.first.first.c_str(), kv.first.second.c_str(), kv.second / std::max(1, sN));
    std::printf("%d %d %zu %zu\n", nA, nF, A.empty() ? 0 : A[0].S.chains.size(), A.empty() ? 0 : A[0].S.limbs.size());
    return 0;
}
