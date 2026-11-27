#include <algorithm>
// check: cl /EHsc /std:c++20 test_fit.cpp && test_fit.exe   (rigid fit + collision helpers)
#include "fit.hpp"
#include "solver.hpp"
#include <cassert>
#include <cstdio>
static bool near(V3 a, V3 b, float e = 1e-3f) { return len(a - b) < e; }
int main()
{
    std::vector<V3> a = {{0, 0, 0}, {10, 0, 0}, {0, 20, 0}, {0, 0, 30}, {5, 7, 9}};
    double th = 0.7; Rigid T0{}; double R[3][3] = {{std::cos(th), -std::sin(th), 0}, {std::sin(th), std::cos(th), 0}, {0, 0, 1}};
    std::memcpy(T0.R, R, sizeof R); T0.t = {100, -50, 132};
    std::vector<V3> b; for (auto p : a) b.push_back(apply(T0, p));
    Rigid T{}; assert(fit(a, b, T));
    assert(T.rms < 1e-3 && std::fabs(T.scale - 1) < 1e-3 && near(apply(T, {3, 4, 5}), apply(T0, {3, 4, 5})));
    // robust: one point 40 cm off is dropped, the rest still fit exactly
    { auto b2 = b; b2[4].x += 40; Rigid T2{}; assert(!fit(a, b2, T2) || T2.rms > 3); assert(fit_robust(a, b2, T2, 3) && T2.rms < 1e-3); }
    // quaternion: 90 deg about Z maps X to Y
    float s = std::sqrt(0.5f); assert(near(rot({0, 0, s, s}, {1, 0, 0}), {0, 1, 0}));
    // push_out: apart -> 0; overlapping by 2 along X -> +2 X
    assert(near(push_out({0, 0, 0}, 5, {10, 0, 0}, 4), {0, 0, 0}));
    assert(near(push_out({0, 0, 0}, 5, {7, 0, 0}, 4), {-2, 0, 0}));
    // combine: same-side pushes keep the max, opposite sides cancel
    assert(near(combine({{-2, 0, 0}, {-1, 0, 0}}), {-2, 0, 0}));
    assert(near(combine({{-2, 0, 0}, {2, 0, 0}}), {0, 0, 0}));
    assert(near(clamp_len({6, 8, 0}, 5), {3, 4, 0}));
    // phase 2: from_to maps X to Y (90 deg), capped at 30 deg; rot_about keeps the pivot fixed
    { Q4 q = qfrom_to({1, 0, 0}, {0, 1, 0}, 10); assert(near(rot(q, {1, 0, 0}), {0, 1, 0}));
      Q4 c = qfrom_to({1, 0, 0}, {0, 1, 0}, 0.5236f); assert(std::fabs(qangle(c) - 0.5236f) < 1e-3f);
      Q4 r{0, 0, 0, 1}; V3 t{10, 0, 0}; rot_about(q, {5, 0, 0}, r, t); assert(near(t, {5, 5, 0}) && near(rot(r, {1, 0, 0}), {0, 1, 0}));
      assert(near(rot(qmul(q, qconj(q)), {3, 4, 5}), {3, 4, 5})); }
    // capsules: crossing segments meet mid-way; parallel offset; point vs segment end
    { V3 a, b; seg_closest({-1, 0, 0}, {1, 0, 0}, {0, -1, 3}, {0, 1, 3}, a, b); assert(near(a, {0, 0, 0}) && near(b, {0, 0, 3}));
      seg_closest({0, 0, 0}, {4, 0, 0}, {6, 2, 0}, {9, 2, 0}, a, b); assert(near(a, {4, 0, 0}) && near(b, {6, 2, 0}));
      seg_closest({5, 5, 5}, {5, 5, 5}, {0, 0, 0}, {10, 0, 0}, a, b); assert(near(a, {5, 5, 5}) && near(b, {5, 0, 0})); }
    // nlerp: endpoints exact, half-way between identity and 90 deg is 45 deg, short arc taken for a negated target
    { Q4 q = qfrom_to({1, 0, 0}, {0, 1, 0}, 10), I{0, 0, 0, 1}, n{-q.x, -q.y, -q.z, -q.w};
      assert(near(rot(qnlerp(I, q, 1), {1, 0, 0}), {0, 1, 0})); assert(std::fabs(qangle(qnlerp(I, q, 0.5f)) - 0.7854f) < 1e-3f);
      assert(std::fabs(qangle(qnlerp(I, n, 0.5f)) - 0.7854f) < 1e-3f); }
    // two-bone IK: lengths kept, end on target, elbow on the pole side; unreachable target clamps to full reach
    { V3 R{0, 0, 0}, M{10, 0, 0}, E{20, 0, 0}, M2, E2;
      two_bone(R, M, E, {14.142f, 0, 0}, {0, 1, 0}, M2, E2);
      assert(near(E2, {14.142f, 0, 0}, 1e-2f) && std::fabs(len(M2 - R) - 10) < 1e-2f && std::fabs(len(E2 - M2) - 10) < 1e-2f && M2.y > 0);
      two_bone(R, M, E, {0, 50, 0}, {1, 0, 0}, M2, E2); assert(std::fabs(len(E2 - R) - 20) < 1e-2f);
      assert(near(rot(qaxis({0, 0, 1}, 1.5708f), {1, 0, 0}), {0, 1, 0})); }
    // straight limb (no pole): the elbow still bends, bone lengths stay exact
    { V3 R{0, 0, 0}, M{10, 0, 0}, E{20, 0, 0}, M2, E2; two_bone(R, M, E, {14, 0, 0}, {0, 0, 0}, M2, E2);
      assert(std::fabs(len(M2 - R) - 10) < 1e-2f && std::fabs(len(E2 - M2) - 10) < 1e-2f && near(E2, {14, 0, 0}, 1e-2f) && len(M2 - M) > 1.0f); }
    // solver: a bent leg whose knee sits inside a capsule swings the knee out; the pinned foot keeps its animated place
    { std::vector<std::wstring> nm = {L"Bip001-Pelvis", L"Bip001-L-Thigh", L"Bip001-L-Calf", L"Bip001-L-Foot"};
      std::vector<int> par = {-1, 0, 1, 2};
      Xf I{{0, 0, 0, 1}, {0, 0, 0}, 0, {1, 1, 1}, 0};
      std::vector<Xf> cs(4, I); cs[1].t = {0, 0, 100}; cs[2].t = {10, 0, 55}; cs[3].t = {0, 0, 10};   // hip, knee forward, foot
      std::vector<Xf> anim = cs;
      SepSolver S; S.bind(nm, par); SepParams P; P.sep_rate = 1000;            // fast smoothing: settle within a few steps
      std::vector<Cap> cols = {{{10, 5, 45}, {10, 5, 65}, 6.0f}};             // a rod beside the knee (a push toward the hip-foot line
                                                                              // cannot be met by swinging: lengths and foot are fixed)
      for (int k = 0; k < 30; ++k) { cs = anim; S.step(cs.data(), anim.data(), cols, {}, 1.0f / 30, P); }
      assert(len(cs[3].t - anim[3].t) < 0.01f);                               // foot pinned
      assert(len(cs[2].t - anim[2].t) > 1.0f);                                // knee moved
      assert(std::fabs(len(cs[2].t - cs[1].t) - len(anim[2].t - anim[1].t)) < 0.01f);   // thigh length kept
      // do no harm: with a big hand (guard) where the knee would swing to, the leg's total overlap never rises above animated
      V3 K1 = cs[2].t + (cs[2].t - anim[2].t) * 2.0f; SepSolver G; G.bind(nm, par); std::vector<Cap> gd = {{K1, K1, 9.0f}};
      auto cost = [&](const std::vector<Xf>& c) { float s = 0;
          for (auto* L : {&cols, &gd}) for (auto& k : *L) for (auto [a, b, r] : {std::tuple{c[1].t, c[2].t, 7.5f}, std::tuple{c[2].t, c[3].t, 5.5f}})
          { V3 ca, cb; seg_closest(a, b, k.p, k.q, ca, cb); s += std::max(0.0f, r + k.r - len(ca - cb)); } return s; };
      for (int k = 0; k < 30; ++k) { cs = anim; G.step(cs.data(), anim.data(), cols, {}, 1.0f / 30, P, gd); assert(cost(cs) <= cost(anim) + 0.01f); }
    }
    // a copied solver must not read the original (v0.31 crash: chain judge held pointers into the source's chains)
    { std::vector<std::wstring> nm = {L"Bip001-Spine1", L"Bip001-Spine2", L"Bip001-Neck", L"Bip001-Head"}; std::vector<int> par = {-1, 0, 1, 2};
      Xf I{{0, 0, 0, 1}, {0, 0, 0}, 0, {1, 1, 1}, 0}; std::vector<Xf> anim(4, I); anim[1].t = {0, 0, 10}; anim[2].t = {0, 0, 25}; anim[3].t = {0, 0, 35};
      std::vector<Cap> cols = {{{12, -10, 25}, {12, 10, 25}, 6.0f},            // a rod pressing the chest from the front, and one
                               {{-12, -10, 35}, {-12, 10, 35}, 6.0f}};         // behind the head: bending back would add overlap
      SepSolver G; G.bind(nm, par); SepParams P; P.sep_rate = 1000;
      SepSolver C = G, D = G; std::vector<Xf> c1 = anim, c2 = anim;
      D.step(c2.data(), anim.data(), cols, {}, 1.0f / 30, P);                  // reference result
      for (auto& ch : G.chains) for (auto& sp : ch.sph) sp.r = 0;               // wreck the source (no overlap cost -> full bend);
                                                                                // the copy must not see it
      C.step(c1.data(), anim.data(), cols, {}, 1.0f / 30, P);
      for (int i = 0; i < 4; ++i) assert(near(c1[i].t, c2[i].t));
      // ops too: a copy's mirror must not follow the source's bone lists (review 1, R4)
      assert(!D.ops.empty()); std::vector<Xf> m1 = anim, m2 = anim; D.mirror(m2.data()); SepSolver E = D;
      for (auto& ch : D.chains) ch.sub.assign(ch.sub.size(), 0); for (auto& L : D.limbs) { L.subR.clear(); L.subM.clear(); L.subE.clear(); }
      E.mirror(m1.data()); for (int i = 0; i < 4; ++i) assert(near(m1[i].t, m2[i].t)); }
    // soft press by pose edit: a breast sphere 2 cm inside a rod is pushed out (clamped), its child follows, others stay
    { std::vector<std::wstring> nm = {L"Bip001-Spine2", L"Ab-L-Breast", L"Ab-L-Nipple"}; std::vector<int> par = {-1, 0, 1};
      Xf I{{0, 0, 0, 1}, {0, 0, 0}, 0, {1, 1, 1}, 0}; std::vector<Xf> cs(3, I); cs[1].t = {10, 0, 0}; cs[2].t = {14, 0, 0};
      SepSolver S; S.bind(nm, par); ShapeDef d; d.bone = L"Ab-L-Breast"; d.type = 1; d.c = {0, 0, 0}; d.q = {0, 0, 0, 1}; d.r = 5; d.half = 0; d.ext = {0, 0, 0};
      S.bindSoft({d}); assert(S.softs.size() == 1 && S.softs[0].sub.size() == 2);
      SepParams P; P.soft_rate = 1000; P.soft_max_cm = 1.5f;
      std::vector<Cap> cols = {{{18, -10, 0}, {18, 10, 0}, 5.0f}};          // rod 8 cm from the breast centre: 2 cm overlap
      std::vector<Xf> base = cs;
      for (int k = 0; k < 20; ++k) { cs = base; S.ops.clear(); S.stepSoft(cs.data(), cols, 1.0f / 30, P); }
      assert(std::fabs((base[1].t.x - cs[1].t.x) - 1.5f) < 0.01f);           // pushed away from the rod, clamped to 1.5 cm
      assert(near(cs[2].t - cs[1].t, base[2].t - base[1].t) && near(cs[0].t, base[0].t)); }
    // fingers join a hand's push (here a pinned one) (v0.47 solver): the hand clears his body by its fingertips, never more than finger_max extra,
    // (any hand), and a touching (pinned) hand is thrown at most pin_reach_cm
    { std::vector<std::wstring> nm = {L"Bip001-Spine1", L"Bip001-L-UpperArm", L"Bip001-L-Forearm", L"Bip001-L-Hand", L"Bip001-L-Finger0"};
      std::vector<int> par = {-1, 0, 1, 2, 3};
      Xf I{{0, 0, 0, 1}, {0, 0, 0}, 0, {1, 1, 1}, 0}; std::vector<Xf> an(5, I);
      an[1].t = {0, 0, 0}; an[2].t = {0, 20, 0}; an[3].t = {0, 40, 0}; an[4].t = {0, 46, 0};       // arm along +Y, finger 6 cm beyond the hand
      std::vector<Cap> cols = {{{0, 49, -30}, {0, 49, 30}, 4.0f}};                                 // a rod across the finger tip, 9 cm past the hand
      auto run = [&](SepParams P, V3* hand) { SepSolver S; S.bind(nm, par); std::vector<Xf> cs = an; assert(S.limbs[0].fing.size() == 1);
          for (int k = 0; k < 90; ++k) { cs = an; S.step(cs.data(), an.data(), cols, {}, 1.0f / 30, P, {}); } *hand = cs[3].t; return S.limbs[0].pinned; };
      SepParams P; P.sep_rate = 1000; P.max_reach_cm = 30; P.pin_dist = 50; P.sep_strength = 1.0f;     // pin_dist 50: the hand counts as touching
      V3 h0, h1, h2; P.finger_w = 0; run(P, &h0); assert(near(h0, an[3].t));
      P.finger_w = 1; P.finger_max = 99; P.pin_reach_cm = 99; bool pn1 = run(P, &h1); assert(pn1); assert(len(h1 - an[3].t) > len(h0 - an[3].t) + 0.5f);   // the fingertip alone pushes the hand
      P.finger_max = 0.5f; V3 h3; run(P, &h3); assert(len(h3 - h0) < 0.6f && len(h3 - h0) > 0.3f);                              // ... but only finger_max extra
      { auto far = cols; cols = {{{0, 80, -30}, {0, 80, 30}, 4.0f}}; V3 h4; P.finger_max = 99; P.pin_reach_cm = 99; run(P, &h4); cols = far; assert(near(h4, an[3].t, 1e-2f)); }   // he far away: nothing happens
      P.finger_max = 99; P.pin_reach_cm = 1.0f; run(P, &h2); assert(len(h2 - an[3].t) < 1.01f && len(h2 - an[3].t) > 0.9f); }       // pinned hand capped
    {   // subtreeOf: a bone and every descendant, nothing else (Eve's breast press moves a breast with its children)
      std::vector<std::wstring> nm = {L"Root", L"Chest", L"Ab-L-Breast", L"Ab-L-Tip", L"Ab-R-Breast"}; std::vector<int> par = {-1, 0, 1, 2, 1};
      SepSolver S; S.bind(nm, par); auto sub = S.subtreeOf(2); std::sort(sub.begin(), sub.end());
      assert(sub.size() == 2 && sub[0] == 2 && sub[1] == 3); assert(S.subtreeOf(1).size() == 4); assert(S.subtreeOf(-1).empty() && S.subtreeOf(99).empty()); }
    std::puts("ok");
}
