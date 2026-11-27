// replay.cpp: run the in-game separation solver (../solver.hpp) over a whole scene offline.
//   replay <in.bin> <out.bin> [key=value ...]     (keys = SepParams fields)
// in.bin (little endian): i32 nBones, per bone {i32 parent, i32 len, char name[len]}, i32 nPartner, per bone {i32 len, name},
//   i32 nFrames, f32 dt, then per frame: Eve bones {q xyzw, t xyz} (7 f32, world = her component space) and partner bone
//   positions (3 f32 each).
// out.bin: per frame: Eve bones {q, t} (7 f32) after the edit, then stats: gap, headPinned, chain deg x nChains,
//   per limb {pinned, reach cm, swivel deg, capHit} (all f32).
#include "../solver.hpp"
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <map>

static bool rd(FILE* f, void* p, size_t n) { return fread(p, 1, n, f) == n; }
static std::wstring rdName(FILE* f) { int32_t l = 0; rd(f, &l, 4); std::string s(l, '\0'); rd(f, s.data(), l); return std::wstring(s.begin(), s.end()); }

int main(int argc, char** argv)
{
    if (argc < 3) { std::puts("usage: replay in.bin out.bin [key=value ...]"); return 2; }
    SepParams P;
    std::map<std::string, float*> keys = {{"sep_strength", &P.sep_strength}, {"sep_rate", &P.sep_rate}, {"max_spine_deg", &P.max_spine_deg},
        {"max_head_deg", &P.max_head_deg}, {"head_pin_cm", &P.head_pin_cm}, {"pin_dist", &P.pin_dist}, {"max_reach_cm", &P.max_reach_cm},
        {"arm_swivel_deg", &P.arm_swivel_deg}, {"leg_swivel_deg", &P.leg_swivel_deg}, {"swivel_speed_deg", &P.swivel_speed_deg}};
    for (int i = 3; i < argc; ++i)
    {
        const char* eq = std::strchr(argv[i], '='); if (!eq) continue;
        std::string k(argv[i], size_t(eq - argv[i])); float v = (float)std::atof(eq + 1);
        if (k == "pin_feet") P.pin_feet = v != 0; else if (keys.count(k)) *keys[k] = v; else { std::fprintf(stderr, "unknown key %s\n", k.c_str()); return 2; }
    }
    FILE* f = std::fopen(argv[1], "rb"); if (!f) return 1;
    int32_t nB = 0; rd(f, &nB, 4);
    std::vector<int> par(nB); std::vector<std::wstring> names(nB);
    for (int i = 0; i < nB; ++i) { int32_t p; rd(f, &p, 4); par[i] = p; names[i] = rdName(f); }
    int32_t nP = 0; rd(f, &nP, 4);
    std::vector<std::wstring> pn(nP); for (auto& s : pn) s = rdName(f);
    int32_t nF = 0; float dt = 1.0f / 30; rd(f, &nF, 4); rd(f, &dt, 4);

    SepSolver S; S.bind(names, par);
    std::map<std::wstring, int> pidx; for (int i = 0; i < nP; ++i) pidx[pn[i]] = i;
    struct D { int a, b; float r; }; std::vector<D> defs;
    for (auto& h : SepSolver::hardDefs())
    {
        int a = pidx.count(h.a) ? pidx[h.a] : -1, b = h.b ? (pidx.count(h.b) ? pidx[h.b] : -1) : a;
        if (a >= 0 && b >= 0) defs.push_back({a, b, h.r});
    }
    int pel = pidx.count(L"Bip001-Pelvis") ? pidx[L"Bip001-Pelvis"] : -1;

    FILE* o = std::fopen(argv[2], "wb"); if (!o) return 1;
    std::vector<Xf> cs(nB), anim(nB); std::vector<float> fr(7), pp(3 * nP), outv;
    for (int k = 0; k < nF; ++k)
    {
        for (int i = 0; i < nB; ++i)
        {
            rd(f, fr.data(), 28); cs[i] = {{fr[0], fr[1], fr[2], fr[3]}, {fr[4], fr[5], fr[6]}, 0, {1, 1, 1}, 0};
        }
        rd(f, pp.data(), 12 * nP);
        auto pos = [&](int i) { return V3{pp[3 * i], pp[3 * i + 1], pp[3 * i + 2]}; };
        std::vector<Cap> cols; for (auto& d : defs) cols.push_back({pos(d.a), pos(d.b), d.r});
        std::vector<V3> pelvis; if (pel >= 0) pelvis.push_back(pos(pel));
        anim = cs;
        S.step(cs.data(), anim.data(), cols, pelvis, dt, P);
        outv.clear();
        for (auto& x : cs) { outv.insert(outv.end(), {x.q.x, x.q.y, x.q.z, x.q.w, x.t.x, x.t.y, x.t.z}); }
        outv.push_back(S.gap > 1e8f ? 99.0f : S.gap); outv.push_back(S.headPinned ? 1.0f : 0.0f);
        for (auto& ch : S.chains) outv.push_back(ch.deg);
        for (auto& L : S.limbs) outv.insert(outv.end(), {L.pinned ? 1.0f : 0.0f, L.logReach, L.logSwivel, L.capHit ? 1.0f : 0.0f});
        std::fwrite(outv.data(), 4, outv.size(), o);
    }
    std::fclose(f); std::fclose(o);
    std::printf("%d %d %zu %zu\n", nB, nF, S.chains.size(), S.limbs.size());
    return 0;
}
