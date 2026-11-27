// replay2.cpp: multi-actor version of replay.cpp. Every actor collides as its physics-asset shapes (../solver.hpp
// shapeCaps); every movable actor runs the separation solver against all the others, the correction split evenly.
//   replay2 <in.bin> <out.bin> [key=value ...]
// in.bin: i32 nActors; per actor {i32 movable, i32 nBones, per bone {i32 parent, i32 len, name}, i32 nShapes, per shape
//   {i32 len, bone name, i32 type, f32 c[3], q[4] xyzw, r, half, ext[3]}}; i32 nFrames, f32 dt; then per frame, per actor:
//   bones {q xyzw, t xyz} (7 f32, a shared world frame).
// out.bin: per frame, per actor: bones {q, t} (7 f32) after the edit, then stats: gap, headPinned, chain deg x nChains,
//   per limb {pinned, reach cm, swivel deg, capHit}.
#include "../solver.hpp"
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <map>

static bool rd(FILE* f, void* p, size_t n) { return fread(p, 1, n, f) == n; }
static std::wstring rdName(FILE* f) { int32_t l = 0; rd(f, &l, 4); std::string s(l, '\0'); rd(f, s.data(), l); return std::wstring(s.begin(), s.end()); }

struct Actor
{
    bool movable = false; int nB = 0; std::vector<int> par; std::vector<std::wstring> names; std::vector<ShapeDef> shapes;
    SepSolver S; std::vector<Xf> cs, anim; int pelvis = -1; std::vector<ShapeDef> hands;
};

int main(int argc, char** argv)
{
    if (argc < 3) { std::puts("usage: replay2 in.bin out.bin [key=value ...]"); return 2; }
    SepParams P;
    std::map<std::string, float*> keys = {{"sep_strength", &P.sep_strength}, {"sep_rate", &P.sep_rate}, {"max_spine_deg", &P.max_spine_deg},
        {"max_head_deg", &P.max_head_deg}, {"head_pin_cm", &P.head_pin_cm}, {"pin_dist", &P.pin_dist}, {"max_reach_cm", &P.max_reach_cm},
        {"arm_swivel_deg", &P.arm_swivel_deg}, {"leg_swivel_deg", &P.leg_swivel_deg}, {"swivel_speed_deg", &P.swivel_speed_deg}};
    float share = 0, pad = 0, guard = 1;                                   // share 0 = split evenly; pad = cm added to every shape radius
    for (int i = 3; i < argc; ++i)
    {
        const char* eq = std::strchr(argv[i], '='); if (!eq) continue;
        std::string k(argv[i], size_t(eq - argv[i])); float v = (float)std::atof(eq + 1);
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
    int32_t nF = 0; float dt = 1.0f / 30; rd(f, &nF, 4); rd(f, &dt, 4);
    SepParams Pm = P; Pm.sep_strength = P.sep_strength * (share > 0 ? share : (nMov > 0 ? 1.0f / nMov : 1.0f));
    FILE* o = std::fopen(argv[2], "wb"); if (!o) return 1;
    std::vector<float> fr(7), outv;
    auto id = [](V3 p) { return p; };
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
    std::printf("%d %d %zu %zu\n", nA, nF, A.empty() ? 0 : A[0].S.chains.size(), A.empty() ? 0 : A[0].S.limbs.size());
    return 0;
}
