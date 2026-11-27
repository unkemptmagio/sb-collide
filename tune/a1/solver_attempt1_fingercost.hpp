// solver.hpp: phase-2 hard separation (G6), shared by the game plugin (dllmain.cpp) and the offline tuner (tune/replay.cpp),
// so what gets tuned offline is exactly what runs in game. No Unreal types: bones are an array of transforms in Eve's
// component space plus parent indices; the partner is a list of capsules in the same space.
//   spine / neck: rigid rotation of the chain about its root, toward the push of its deepest capsule
//   arms / legs:  two-bone IK. Pinned ends (feet; hands the animation has touching him) keep their animated place and
//                 orientation while the elbow / knee swivels about the root-end line out of his body; free hands move
//                 out with the arm; a hand or foot inside his body is pushed to his surface.
#pragma once
#include "fit.hpp"
#include <string>
#include <vector>
#include <algorithm>
#include <tuple>

struct Xf { Q4 q; V3 t; float pad; V3 s; float pad2; };      // FTransform (UE 4.26, float, 48 bytes)
static_assert(sizeof(Xf) == 48);

struct SepParams
{
    float sep_strength = 1.5f, sep_rate = 6.0f;                  // push scale; 1/s smoothing
    float max_spine_deg = 8.0f, max_head_deg = 10.0f;           // rigid chain caps
    float head_pin_cm = 30.0f;                                   // head within this of his pelvis = oral, head left alone
    bool pin_feet = true;                                        // feet stay where the animation puts them
    float pin_dist = 5.0f;                                       // cm: a hand this close to him is a touch, pinned
    float max_reach_cm = 8.0f;                                   // cm: most a hand / foot target may move
    float arm_swivel_deg = 80.0f, leg_swivel_deg = 15.0f;        // most an elbow / knee swings about the root-end line
    float swivel_speed_deg = 45.0f;                              // deg/s: most an elbow / knee swing changes per second
    float soft_max_cm = 4.0f, soft_rate = 20.0f;                 // soft press by pose edit: most a soft bone gives way; 1/s follow
};

struct Cap { V3 p, q; float r; float pad = 0; };            // capsule (p == q: sphere); r = true size (do-no-harm checks), pad = extra margin only the push uses
struct ShapeDef { std::wstring bone; int type; V3 c; Q4 q; float r, half; V3 ext; int bi = -1; };   // type 0 capsule (local Z), 1 sphere, 2 box

static bool a1t(const char* n) { return getenv(n) != nullptr; }
static float KP(const Cap& c) { static bool on = a1t("A1_T1"); return on ? c.pad : 0.0f; }
struct SepSolver
{
    struct HardDef { const wchar_t* a; const wchar_t* b; float r; };   // partner capsule a-b (b null: sphere at a)
    static const std::vector<HardDef>& hardDefs()
    {   // his hard body. Hands are left out (meant to touch: the soft press handles them) and so is his pelvis (genital
        // contact must hold).
        static const std::vector<HardDef> d = {
            {L"Bip001-Spine", L"Bip001-Neck", 12.0f}, {L"Bip001-Neck", L"Bip001-Head", 6.0f}, {L"Bip001-Head", nullptr, 10.0f},
            {L"Bip001-L-UpperArm", L"Bip001-L-Forearm", 5.0f}, {L"Bip001-R-UpperArm", L"Bip001-R-Forearm", 5.0f},
            {L"Bip001-L-Forearm", L"Bip001-L-Hand", 4.0f}, {L"Bip001-R-Forearm", L"Bip001-R-Hand", 4.0f},
            {L"Bip001-L-Thigh", L"Bip001-L-Calf", 8.0f}, {L"Bip001-R-Thigh", L"Bip001-R-Calf", 8.0f},
            {L"Bip001-L-Calf", L"Bip001-L-Foot", 6.0f}, {L"Bip001-R-Calf", L"Bip001-R-Foot", 6.0f},
        };
        return d;
    }

    struct Sph { const wchar_t* a; const wchar_t* b; float r; int ia = -1, ib = -1; };
    struct Chain { const wchar_t* root; float SepParams::*maxDeg; std::vector<Sph> sph; bool head = false;
                   int ri = -1; std::vector<int> sub, limbs; std::vector<std::pair<int, int>> judge; /* (chain, sphere) indices, not pointers: the solver is copied */ V3 smooth{0, 0, 0}; int si = -1; float deg = 0, ct = 0.5f; Q4 qs{0, 0, 0, 1}; V3 prevWant{0, 0, 0}; };
    struct Limb { const wchar_t *root, *mid, *end; float ru, rl, re; bool leg; float SepParams::*maxSwivel;
                  int ri = -1, mi = -1, ei = -1; std::vector<int> subR, subM, subE, fing; float swivel = 0, logReach = 0, logSwivel = 0; V3 reach{0, 0, 0}; bool pinned = false;
                  bool capHit = false; float hold = 0; };
    struct Op { int pivot; std::vector<int> bones; Q4 q; V3 tr{0, 0, 0}; };   // bones by value: the solver is copied (judge lesson)   // rotate about pivot, then translate
    struct Soft { int bi = -1; V3 c{0, 0, 0}; float r = 0; std::vector<int> sub; V3 off{0, 0, 0}; };   // a soft bone (breast, butt pad)
    std::vector<Soft> softs;

    std::vector<Chain> chains;
    std::vector<Limb> limbs;
    std::vector<Op> ops;                                         // this frame's rotations (the plugin mirrors them)
    std::vector<int> parent; std::vector<std::wstring> nNames;
    int iHead = -1;
    float gap = 1e9f; bool headPinned = false;                   // stats of the last step

    SepSolver()
    {
        chains = {
            {L"Bip001-Spine1", &SepParams::max_spine_deg, {{L"Bip001-Spine2", L"Bip001-Neck", 11.0f}, {L"Bip001-Spine1", L"Bip001-Spine2", 10.0f}}},
            {L"Bip001-Neck", &SepParams::max_head_deg, {{L"Bip001-Head", nullptr, 9.0f}}, true},
        };
        limbs = {
            {L"Bip001-L-UpperArm", L"Bip001-L-Forearm", L"Bip001-L-Hand", 4.5f, 3.5f, 4.0f, false, &SepParams::arm_swivel_deg},
            {L"Bip001-R-UpperArm", L"Bip001-R-Forearm", L"Bip001-R-Hand", 4.5f, 3.5f, 4.0f, false, &SepParams::arm_swivel_deg},
            {L"Bip001-L-Thigh", L"Bip001-L-Calf", L"Bip001-L-Foot", 7.5f, 5.5f, 5.0f, true, &SepParams::leg_swivel_deg},
            {L"Bip001-R-Thigh", L"Bip001-R-Calf", L"Bip001-R-Foot", 7.5f, 5.5f, 5.0f, true, &SepParams::leg_swivel_deg},
        };
    }

    // resolve bone names for a skeleton (names[i], parents[i]); also resets the smoothing state
    void bind(const std::vector<std::wstring>& names, const std::vector<int>& parents)
    {
        parent = parents; int n = (int)names.size(); nNames = names;
        auto idx = [&](const wchar_t* s) { if (!s) return -1; for (int i = 0; i < n; ++i) if (names[i] == s) return i; return -1; };
        std::vector<std::vector<int>> kids(n);
        for (int i = 0; i < n; ++i) if (parents[i] >= 0 && parents[i] != i) kids[parents[i]].push_back(i);
        auto subtree = [&](int r) { std::vector<int> out, st{r}; while (!st.empty()) { int b = st.back(); st.pop_back(); out.push_back(b); for (int k : kids[b]) st.push_back(k); } return out; };
        iHead = idx(L"Bip001-Head");
        for (auto& ch : chains)
        {
            ch.ri = idx(ch.root); ch.sub.clear(); ch.smooth = {0, 0, 0}; ch.si = -1; ch.qs = {0, 0, 0, 1}; ch.prevWant = {0, 0, 0};
            for (auto& sp : ch.sph) { sp.ia = idx(sp.a); sp.ib = idx(sp.b); }
            if (ch.ri >= 0) ch.sub = subtree(ch.ri);
        }
        for (auto& ch : chains)
        {   // spheres a chain's bend moves (its own + chains below it, e.g. the head for the spine): the do-no-harm check
            ch.judge.clear(); if (ch.ri < 0) continue;
            for (int oi = 0; oi < (int)chains.size(); ++oi) for (int k = 0; k < (int)chains[oi].sph.size(); ++k)
            { auto& sp = chains[oi].sph[k]; if (sp.ia >= 0 && std::find(ch.sub.begin(), ch.sub.end(), sp.ia) != ch.sub.end()) ch.judge.push_back({oi, k}); }
        }
        for (auto& L : limbs)
        {
            L.ri = idx(L.root); L.mi = idx(L.mid); L.ei = idx(L.end); L.swivel = 0; L.reach = {0, 0, 0}; L.pinned = false; L.hold = 0;
            L.fing.clear();
            if (L.ri >= 0 && L.mi >= 0 && L.ei >= 0) { L.subR = subtree(L.ri); L.subM = subtree(L.mi); L.subE = subtree(L.ei); } else L.ri = -1;
            if (L.ri >= 0) for (int b : L.subE) if (b != L.ei && names[b].find(L"Finger") != std::wstring::npos) L.fing.push_back(b);   // fingers ride the hand: judged, never pushed
        }
        for (auto& ch : chains)
        {   // limbs a chain's bend carries (the spine carries both arms, hands and fingers): the do-no-harm check judges them too
            ch.limbs.clear();
            for (int li = 0; li < (int)limbs.size(); ++li) if (limbs[li].ri >= 0 && ch.ri >= 0 && std::find(ch.sub.begin(), ch.sub.end(), limbs[li].ri) != ch.sub.end()) ch.limbs.push_back(li);
        }
    }

    // rotate `bones` about bone `pivot`; recorded in `ops`
    void applyOp(Xf* cs, int pivot, const std::vector<int>& bones, Q4 q)
    {
        V3 P = cs[pivot].t; for (int b : bones) rot_about(q, P, cs[b].q, cs[b].t);
        ops.push_back({pivot, bones, q});
    }
    // replay this frame's ops on another copy of the pose (the game's second pose buffer)
    void mirror(Xf* o) const { for (auto& op : ops) { V3 P = o[op.pivot].t; for (int b : op.bones) { rot_about(op.q, P, o[b].q, o[b].t); o[b].t = o[b].t + op.tr; } } }
    void applyMove(Xf* cs, int pivot, const std::vector<int>& bones, V3 tr)
    {
        for (int b : bones) cs[b].t = cs[b].t + tr;
        ops.push_back({pivot, bones, {0, 0, 0, 1}, tr});
    }

    // soft press by pose edit, for actors whose anim graph we do not drive (Eve's own press writes her SpringBone state
    // instead): the physics asset's spheres on soft bones (breasts, butt pads) are pushed out of the other bodies, clamped
    // and smoothed, then the soft bone (and its children) is shifted in the final pose
    void bindSoft(const std::vector<ShapeDef>& defs)
    {
        softs.clear(); int n = (int)nNames.size();
        std::vector<std::vector<int>> kids(n);
        for (int i = 0; i < n; ++i) if (parent[i] >= 0 && parent[i] != i) kids[parent[i]].push_back(i);
        for (auto& d : defs)
        {
            if (d.type != 1 || (d.bone.find(L"Breast") == std::wstring::npos && d.bone.find(L"Hip-Reg") == std::wstring::npos)) continue;
            int bi = -1; for (int i = 0; i < n; ++i) if (nNames[i] == d.bone) { bi = i; break; }
            if (bi < 0) continue;
            Soft s; s.bi = bi; s.c = d.c; s.r = d.r;
            std::vector<int> st{bi}; while (!st.empty()) { int b = st.back(); st.pop_back(); s.sub.push_back(b); for (int k : kids[b]) st.push_back(k); }
            softs.push_back(s);
        }
    }
    void stepSoft(Xf* cs, const std::vector<Cap>& cols, float dt, const SepParams& P)
    {
        float k = 1.0f - std::exp(-dt * P.soft_rate);
        for (auto& s : softs)
        {
            V3 c = cs[s.bi].t + rot(cs[s.bi].q, s.c); std::vector<V3> pushes;
            for (auto& cp : cols) { V3 a, b; seg_closest(c, c, cp.p, cp.q, a, b); pushes.push_back(push_out(c, s.r, b, cp.r + cp.pad)); }
            V3 want = clamp_len(combine(pushes), P.soft_max_cm);
            s.off = s.off + (want - s.off) * k;
            if (len(s.off) > 0.02f) applyMove(cs, s.bi, s.sub, s.off);
        }
    }

    static constexpr float kFingerR = 1.6f;                      // cm: skin radius of a finger bone sphere
    // overlap (cm, summed) of a limb's two segments, hand and fingers against the others' capsules (+ guard hands). M / E / F are
    // wherever the caller wants to judge them: the current pose, a bent one, a predicted IK result.
    static float limbCost(const Limb& L, V3 R, V3 M, V3 E, const std::vector<V3>& F, const std::vector<Cap>& cols, const std::vector<Cap>& guard)
    {
        float c = 0;
        for (auto* Ls : {&cols, &guard})
            for (auto& k : *Ls)
            {
                V3 ca, cb;
                seg_closest(R, M, k.p, k.q, ca, cb); c += std::max(0.0f, L.ru + k.r + KP(k) - len(ca - cb));
                seg_closest(M, E, k.p, k.q, ca, cb); c += std::max(0.0f, L.rl + k.r + KP(k) - len(ca - cb));
                seg_closest(E, E, k.p, k.q, ca, cb); c += std::max(0.0f, L.re + k.r + KP(k) - len(ca - cb));
                if (!a1t("A1_T3")) for (V3 f : F) { seg_closest(f, f, k.p, k.q, ca, cb); c += std::max(0.0f, kFingerR + k.r + KP(k) - len(ca - cb)); }
            }
        return c;
    }

    // one frame. cs: pose to edit (component space); anim: the same pose as animated (before any edit this frame);
    // cols: his capsules; pelvis: his pelvis position(s) for the oral head pin.
    // guard: the others' hands (they never push - hands are meant to touch - but a bend must not drive a body deeper into them)
    void step(Xf* cs, const Xf* anim, const std::vector<Cap>& cols, const std::vector<V3>& pelvis, float dt, const SepParams& P,
              const std::vector<Cap>& guard = {})
    {
        ops.clear(); gap = 1e9f; headPinned = false;
        for (V3 pv : pelvis) if (iHead >= 0 && len(pv - cs[iHead].t) < P.head_pin_cm) headPinned = true;
        auto segOf = [&](const Sph& sp, V3& A, V3& B) { A = cs[sp.ia].t; B = sp.ib >= 0 ? cs[sp.ib].t : A; };
        std::vector<V3> fb, fa;                                  // scratch: finger positions
        for (auto& ch : chains)
        {
            if (ch.ri < 0) continue;
            V3 want{0, 0, 0}; float best = 0;
            if (!(ch.head && headPinned))
                for (int i = 0; i < (int)ch.sph.size(); ++i)
                {
                    auto& sp = ch.sph[i]; if (sp.ia < 0) continue;
                    V3 A, B; segOf(sp, A, B); V3 AB = B - A; float ab2 = dot(AB, AB);
                    std::vector<V3> pushes; float deep = 0, ct = 0.5f;
                    for (auto& k : cols)
                    {
                        V3 ca, cb; seg_closest(A, B, k.p, k.q, ca, cb);
                        V3 d = ca - cb; float l = len(d), pen = sp.r + k.r + k.pad - l; gap = std::min(gap, -pen);
                        if (pen <= 0) continue;
                        pushes.push_back(l > 1e-4f ? d * (pen / l) : V3{0, 0, pen});
                        if (pen > deep) { deep = pen; ct = ab2 > 1e-6f ? std::clamp(dot(ca - A, AB) / ab2, 0.0f, 1.0f) : 0.0f; }
                    }
                    V3 v = combine(pushes); if (len(v) > best) { best = len(v); want = v; ch.si = i; ch.ct = ct; }
                }
            { V3 raw = want * P.sep_strength; want = (raw + ch.prevWant) * 0.5f; ch.prevWant = raw; }   // CBPC-style averaging
            ch.smooth = want;
            // target rotation this frame, then smooth the ROTATION (a smoothed push vector swung direction when the contact
            // point jumped between segments)
            Q4 target{0, 0, 0, 1};
            if (best > 0 && ch.si >= 0 && ch.sph[ch.si].ia >= 0)
            {
                V3 A, B; segOf(ch.sph[ch.si], A, B); V3 c = A + (B - A) * ch.ct;
                target = qfrom_to(c - cs[ch.ri].t, c + want - cs[ch.ri].t, P.*ch.maxDeg * 3.14159265f / 180.0f);
            }
            ch.qs = qnlerp(ch.qs, target, 1.0f - std::exp(-dt * P.sep_rate));
            {   // do no harm: the push is a blend of every contact, and bending toward it can drive another part deeper
                // (tuner: oral / titjob scenes, head bent into his belly). Keep only as much bend as does not raise total overlap.
                V3 R = cs[ch.ri].t;
                auto cost = [&](Q4 q) {
                    float c = 0;
                    for (auto [oi, k] : ch.judge)
                    {
                        const Sph* sp = &chains[oi].sph[k]; V3 A, B; segOf(*sp, A, B); A = R + rot(q, A - R); B = R + rot(q, B - R);
                        for (auto* L : {&cols, &guard})
                            for (auto& cap : *L) { V3 ca, cb; seg_closest(A, B, cap.p, cap.q, ca, cb); c += std::max(0.0f, sp->r + cap.r + KP(cap) - len(ca - cb)); }
                    }
                    for (int li : ch.limbs)
                    {   // the arms (and hands, fingers) this bend carries
                        const Limb& L = limbs[li]; fb.clear(); for (int b : L.fing) fb.push_back(R + rot(q, cs[b].t - R));
                        c += limbCost(L, R + rot(q, cs[L.ri].t - R), R + rot(q, cs[L.mi].t - R), R + rot(q, cs[L.ei].t - R), fb, cols, guard);
                    }
                    return c; };
                float c0 = cost({0, 0, 0, 1}), f = 1.0f;
                while (f > 0.2f && cost(qnlerp({0, 0, 0, 1}, ch.qs, f)) > c0 + 1e-3f) f *= 0.5f;   // never worse (equal is fine: easing back after contact ends)
                ch.qs = f > 0.2f ? qnlerp({0, 0, 0, 1}, ch.qs, f) : Q4{0, 0, 0, 1};
            }
            ch.deg = qangle(ch.qs) * 180.0f / 3.14159265f;
            if (ch.deg > 0.1f) applyOp(cs, ch.ri, ch.sub, ch.qs);
        }
        struct Hit { V3 push{0, 0, 0}, at{0, 0, 0}; float deep = 0, gap = 1e9f; };
        auto hitCap = [&](V3 A, V3 B, float r, bool padded = true) {
            Hit h; std::vector<V3> pushes;
            for (auto& k : cols)
            {
                V3 ca, cb; seg_closest(A, B, k.p, k.q, ca, cb);
                V3 d = ca - cb; float l = len(d), pen = r + k.r + (padded ? k.pad : 0.0f) - l; h.gap = std::min(h.gap, -pen);
                if (pen <= 0) continue;
                pushes.push_back(l > 1e-4f ? d * (pen / l) : V3{0, 0, pen});
                if (pen > h.deep) { h.deep = pen; h.at = ca; }
            }
            h.push = combine(pushes); return h;
        };
        auto minFingerGap = [&](const Limb& L, const Xf* pose) { float g = 1e9f; for (int b : L.fing) g = std::min(g, hitCap(pose[b].t, pose[b].t, kFingerR).gap); return g; };
        float kS = 1.0f - std::exp(-dt * P.sep_rate);
        for (auto& L : limbs)
        {
            L.logReach = L.logSwivel = 0; L.capHit = false;
            if (L.ri < 0 || L.mi < 0 || L.ei < 0) continue;
            V3 R = cs[L.ri].t, M = cs[L.mi].t, E = cs[L.ei].t; Q4 Eq = cs[L.ei].q;
            V3 Ea = anim[L.ei].t; Q4 Eaq = anim[L.ei].q;
            if (L.leg) L.pinned = P.pin_feet;
            else { float g = std::min(hitCap(Ea, Ea, L.re).gap, minFingerGap(L, anim)); L.pinned = g < P.pin_dist + (L.pinned ? 2.0f : 0.0f); }   // hysteresis; a touch with the fingertips counts
            // a spine / neck bend above carries the hand along; when that brings it closer to him than animated, hold it where
            // animated instead (tuner: fingers driven into his body, B_B_TBJ_573). Blended, so the hand never jumps.
            bool carried = !L.pinned && std::min(hitCap(E, E, L.re).gap, minFingerGap(L, cs)) < std::min(hitCap(Ea, Ea, L.re).gap, minFingerGap(L, anim)) - 0.5f;
            L.hold += ((carried || L.pinned ? 1.0f : 0.0f) - L.hold) * kS;
            V3 Eb = L.pinned ? Ea : E + (Ea - E) * L.hold;
            Hit hu = hitCap(R, M, L.ru), hl = hitCap(M, E, L.rl), he = hitCap(Eb, Eb, L.re, true);
            gap = std::min({gap, hu.gap, hl.gap});
            Hit& hc = hu.deep >= hl.deep ? hu : hl;
            V3 limbPush = combine({hu.push, hl.push});
            if (static float fw = getenv("A1_FP") ? (float)atof(getenv("A1_FP")) : 0.0f; fw > 0 && !L.fing.empty())
            {   // fingers count in the hand's push: the hand is placed so its fingertips clear him too
                std::vector<V3> ps{he.push}; V3 sh = Eb - E;
                for (int b : L.fing) { V3 f = cs[b].t + sh; ps.push_back(hitCap(f, f, static_cast<float>(getenv("A1_FR") ? atof(getenv("A1_FR")) : kFingerR)).push * fw); }
                he.push = combine(ps);
            }
            static float dz = getenv("A1_DZ") ? (float)atof(getenv("A1_DZ")) : 0.0f, hs = getenv("A1_HS") ? (float)atof(getenv("A1_HS")) : 1.0f;
            { float l = len(he.push); if (l > 0) he.push = he.push * (std::max(0.0f, l - dz) / l * hs); }
            V3 off = (he.push + (L.pinned ? V3{0, 0, 0} : limbPush)) * P.sep_strength;
            if (len(off) > P.max_reach_cm) L.capHit = true;
            L.reach = clamp_len(L.reach + (off - L.reach) * kS, P.max_reach_cm);
            V3 T = Eb + L.reach;
            V3 ax = T - R; float axl = len(ax); if (axl < 1e-3f) continue; ax = ax * (1.0f / axl);
            float want = 0, cap = P.*L.maxSwivel * 3.14159265f / 180.0f;
            if (hc.deep > 0)
            {   // swivel angle that moves the contact point along the push (tangent of the circle about the root-end line)
                V3 rv = hc.at - R, rp = rv - ax * dot(rv, ax); float rl = len(rp);
                if (rl > 0.5f)
                {
                    V3 tg = cross(ax, rp) * (1.0f / rl); float raw = std::atan2(dot(limbPush, tg) * P.sep_strength, rl);
                    if (std::fabs(raw) > cap) L.capHit = true;
                    want = std::clamp(raw, -cap, cap);
                }
            }
            // a knee / elbow can leave his body either way round; once it swings one way it keeps that way (the tuner caught
            // the preferred side flipping as contacts moved: -25 / +11 / +25 / -4 deg in a few frames, calf jerk x7)
            if (std::fabs(L.swivel) > 0.035f && want * L.swivel < 0) want = std::copysign(std::fabs(want), L.swivel);
            float step = (want - L.swivel) * kS, lim = P.swivel_speed_deg * 3.14159265f / 180.0f * dt;
            L.swivel += std::clamp(step, -lim, lim);
            if (len(T - E) <= 0.05f && std::fabs(L.swivel) < 0.002f) continue;
            V3 M2, E2;
            {   // do no harm (as for the chains): a swing out of one body can carry the knee / elbow into another or into a
                // hand resting on it (tuner: his knee swung into her hand on his thigh, B_B_CrabUnder / RCGSquatUp)
                Q4 qd = qmul(L.pinned || L.hold > 0.5f ? Eaq : Eq, qconj(Eq));     // the hand keeps its orientation: fingers follow it
                fa.clear(); for (int b : L.fing) fa.push_back(cs[b].t);
                auto cost = [&](V3 m, V3 e) {
                    fb.clear(); for (V3 f : fa) fb.push_back(e + rot(qd, f - E));
                    return limbCost(L, R, m, e, fb, cols, guard); };
                float c0 = limbCost(L, R, M, E, fa, cols, guard);
                for (int t = 0; ; ++t)
                {   // the target offset (reach) is scaled back with the swivel: a hand pushed out of his body takes its fingers into it
                    T = Eb + L.reach;
                    two_bone(R, M, E, T, rot(qaxis(ax, L.swivel), M - R), M2, E2);
                    if (t == 3 || (std::fabs(L.swivel) < 0.002f && len(L.reach) < 0.05f) || cost(M2, E2) <= c0 + 1e-3f) break;
                    float sc = t == 2 ? 0.0f : 0.5f; L.swivel *= sc; if (!a1t("A1_T2")) L.reach = L.reach * sc;
                }
            }
#ifdef A1DBG
            { fprintf(stderr, "L%d pin%d hold%.2f reach%.2f sw%.1f cost0 %.2f cost1 %.2f fingGapA %.1f fingGapC %.1f\n", (int)(&L - &limbs[0]), L.pinned, L.hold, len(L.reach), L.swivel * 57.3f, limbCost(L, R, M, E, fa, cols, guard), limbCost(L, R, M2, E2, fa, cols, guard), minFingerGap(L, anim), minFingerGap(L, cs)); }
#endif
            applyOp(cs, L.ri, L.subR, qfrom_to(M - R, M2 - R, 10.0f));
            V3 Mc = cs[L.mi].t, Ec = cs[L.ei].t;
            applyOp(cs, L.mi, L.subM, qfrom_to(Ec - Mc, E2 - Mc, 10.0f));
            applyOp(cs, L.ei, L.subE, qmul(L.pinned || L.hold > 0.5f ? Eaq : Eq, qconj(cs[L.ei].q)));   // keep the hand / foot orientation
            L.logReach = len(L.reach); L.logSwivel = L.swivel * 180.0f / 3.14159265f;
        }
    }
};

// ---- actor-agnostic collision shapes: a mesh's physics-asset bodies (bone space), turned into capsules each frame.
// Kept: Bip001 body bones. Left out: pelvis (genital contact must hold), hands / fingers / toes (meant to touch), hair, soft
// parts and twist helpers (not Bip001). A box becomes the capsule along its longest axis.

static bool hardBone(const std::wstring& n)
{
    if (n.rfind(L"Bip001-", 0) != 0) return false;
    for (const wchar_t* k : {L"Pelvis", L"Hand", L"Finger", L"Toe"}) if (n.find(k) != std::wstring::npos) return false;
    return true;
}

static void bindShapes(std::vector<ShapeDef>& defs, const std::vector<std::wstring>& names)
{
    for (auto& d : defs) { d.bi = -1; if (!hardBone(d.bone)) continue; for (int i = 0; i < (int)names.size(); ++i) if (names[i] == d.bone) { d.bi = i; break; } }
}

// an actor's hand shapes (the guard set): bound like bindShapes but for the hand bones hardBone leaves out
static std::vector<ShapeDef> handShapes(const std::vector<ShapeDef>& defs, const std::vector<std::wstring>& names)
{
    std::vector<ShapeDef> out;
    for (auto d : defs)
    {
        if (d.bone.rfind(L"Bip001-", 0) != 0 || d.bone.find(L"Hand") == std::wstring::npos) continue;
        d.bi = -1; for (int i = 0; i < (int)names.size(); ++i) if (names[i] == d.bone) { d.bi = i; break; }
        if (d.bi >= 0) out.push_back(d);
    }
    return out;
}

// capsules of one actor (pose cs, its component space) mapped into another frame by `to` (point in cs-space -> target)
template <class F> static void shapeCaps(const std::vector<ShapeDef>& defs, const Xf* cs, F to, std::vector<Cap>& out)
{
    for (auto& d : defs)
    {
        if (d.bi < 0) continue;
        const Xf& b = cs[d.bi];
        auto P = [&](V3 l) { return to(b.t + rot(b.q, l)); };
        if (d.type == 1) { V3 p = P(d.c); out.push_back({p, p, d.r}); continue; }
        if (d.type == 0) { V3 ax = rot(d.q, {0, 0, d.half}); out.push_back({P(d.c - ax), P(d.c + ax), d.r}); continue; }
        float e[3] = {d.ext.x, d.ext.y, d.ext.z}; int k = e[0] >= e[1] && e[0] >= e[2] ? 0 : (e[1] >= e[2] ? 1 : 2);
        float r = std::min(e[(k + 1) % 3], e[(k + 2) % 3]), h = std::max(0.0f, e[k] - r);
        V3 u = {k == 0 ? 1.0f : 0.0f, k == 1 ? 1.0f : 0.0f, k == 2 ? 1.0f : 0.0f}; V3 ax = rot(d.q, u * h);
        out.push_back({P(d.c - ax), P(d.c + ax), r});
    }
}
