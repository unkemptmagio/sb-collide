// check: cl /EHsc /std:c++20 test_press.cpp /Fe:test_press.exe && test_press.exe   (soft press spring, caps, groups, shape fit, profile)
#undef NDEBUG                                                   // the checks are asserts: keep them in /O2 builds
#include "fit.hpp"
#include "press_math.hpp"
#include <cassert>
#include <cstdio>
static bool near(V3 a, V3 b, float e = 1e-3f) { return len(a - b) < e; }
int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // soft_cap: linear below the knee, monotone, C1 at the knee, never above the cap, 0 for bad input
    {
        const float m = 4.0f; assert(pm::soft_cap(1.0f, m) == 1.0f && pm::soft_cap(2.0f, m) == 2.0f);
        float prev = 0, maxSlope = 0;
        for (float d = 0; d < 40; d += 0.01f) { float y = pm::soft_cap(d, m); assert(y >= prev - 1e-6f && y <= m + 1e-5f); float sl = (y - prev) / 0.01f; if (d > 0.02f) maxSlope = std::fmax(maxSlope, sl); prev = y; }
        assert(maxSlope < 1.02f);                                      // never steeper than 1:1 (no kink up)
        float k1 = (pm::soft_cap(2.0f, m) - pm::soft_cap(1.99f, m)) / 0.01f, k2 = (pm::soft_cap(2.01f, m) - pm::soft_cap(2.0f, m)) / 0.01f;
        assert(std::fabs(k1 - k2) < 0.02f);                            // C1 at the knee (old clamp: slope 1 -> 0 at the cap)
        assert(pm::soft_cap(100.0f, m) > 3.99f && pm::soft_cap(-1, m) == 0 && pm::soft_cap(NAN, m) == 0 && pm::soft_cap(3, 0) == 0);
        V3 v = pm::soft_cap_v({3, 4, 0}, m); assert(near(v * (1.0f / len(v)), {0.6f, 0.8f, 0}) && len(v) <= m);
        assert(near(pm::soft_cap_v({0, 0, 0}, m), {0, 0, 0}) && near(pm::soft_cap_v({INFINITY, 0, 0}, m), {0, 0, 0}) && near(pm::soft_cap_v({NAN, 1, 0}, m), {0, 0, 0}));
        assert(pm::soft_cap(5, 4, 1.0f) <= 4.0f && std::isfinite(pm::soft_cap(5, 4, 1.0f)) && std::isfinite(pm::soft_cap(5, 4, 7.0f)) && pm::soft_cap(INFINITY, 4) == 4.0f);
    }
    // spring: exact step == fine integration; settles; breast rings, thigh does not cross zero; huge dt stable
    {
        pm::Spring a{{4, 0, 0}, {0, 0, 0}}, b = a; V3 tg{1, 2, 0};
        pm::spring_step(a, tg, 0.05f, 5.0f, 0.45f);
        const float w = 6.2831853f * 5.0f; float h = 1e-5f;
        for (int i = 0; i < 5000; ++i)                                  // semi-implicit Euler reference, 50 ms
        { b.v = b.v + ((tg - b.x) * (w * w) - b.v * (2 * 0.45f * w)) * h; b.x = b.x + b.v * h; }
        assert(near(a.x, b.x, 0.02f) && near(a.v, b.v, 0.3f));
        // two half steps == one step (semigroup)
        pm::Spring c{{4, 0, 0}, {0, 0, 0}}; pm::spring_step(c, tg, 0.025f, 5.0f, 0.45f); pm::spring_step(c, tg, 0.025f, 5.0f, 0.45f);
        assert(near(a.x, c.x, 1e-3f) && near(a.v, c.v, 1e-2f));
        // release from a 4 cm dent: breast overshoots (rebound), thigh stays on one side, all come to rest
        for (const wchar_t* bone : {L"Ab-L-Breast", L"Ab-L-Hip-Reg", L"Ab-L-Thigh-Tw0"})
        {
            auto t = pm::soft_tuning(bone); pm::Spring s{{4, 0, 0}, {0, 0, 0}}; float minx = 4; int rest = -1;
            for (int i = 0; i < 200; ++i) { pm::spring_step(s, {0, 0, 0}, 1.0f / 60, t.hz, t.zeta); minx = std::fmin(minx, s.x.x); if (rest < 0 && pm::spring_rest(s, {0, 0, 0})) rest = i; }
            std::printf("%ls: hz %.1f zeta %.2f undershoot %.2f cm, at rest after %d frames\n", bone, t.hz, t.zeta, -minx, rest);
            assert(rest > 0 && rest < 120 && len(s.x) < 1e-3f);
            if (std::wcsstr(bone, L"Breast")) assert(-minx > 0.4f && -minx < 1.4f);     // visible but bounded rebound
            if (std::wcsstr(bone, L"Thigh")) assert(-minx < 0.15f);
        }
        // contact start: a target that jumps 0 -> 4 cm: bounded step per frame and bounded peak (no one-frame pop)
        { auto t = pm::soft_tuning(L"Ab-L-Breast"); pm::Spring s; float prevx = 0, maxStep = 0, maxx = 0;
          for (int i = 0; i < 120; ++i) { pm::spring_step(s, {4, 0, 0}, 1.0f / 60, t.hz, t.zeta); maxStep = std::fmax(maxStep, s.x.x - prevx); prevx = s.x.x; maxx = std::fmax(maxx, s.x.x); }
          std::printf("contact start: max step %.2f cm/frame, peak %.2f cm for a 4 cm target\n", maxStep, maxx);
          assert(maxStep < 1.3f && maxx < 5.0f);   /* v0.46 exp filter: 1.57 cm first frame */ }
        // hitch frames and bad parameters never give nan / inf
        for (float dt : {0.0f, 1e-6f, 0.1f, 5.0f, -1.0f}) for (float hz : {0.0f, 7.0f, 1e6f}) for (float z : {0.0f, 0.5f, 1.0f, 50.0f})
        { pm::Spring s{{4, 1, -2}, {10, 0, 0}}; pm::spring_step(s, {0, 0, 0}, dt, hz, z); assert(std::isfinite(s.x.x) && std::isfinite(s.v.x) && len(s.x) < 100); }
    }
    // groups + ignore table
    {
        assert(pm::grp_of(L"Bip001-L-Hand") == pm::G_HAND && pm::grp_of(L"Bip001-R-Finger2") == pm::G_HAND && pm::grp_of(L"Bip001-L-Forearm") == pm::G_ARM);
        assert(pm::grp_of(L"Bip001-Pelvis") == pm::G_PELVIS && pm::grp_of(L"Bip001-Spine2") == pm::G_TORSO && pm::grp_of(L"Bip001-Head") == pm::G_HEAD);
        assert(pm::grp_of(L"Bip001-L-Thigh") == pm::G_LEG && pm::grp_of(L"Bip001-L-Calf") == pm::G_LEG && pm::grp_of(L"Zzz") == pm::G_NONE && pm::grp_of(nullptr) == pm::G_NONE);
        assert(pm::ignore_mask(L"Ab-L-Breast") == 0 && pm::ignore_mask(L"Ab-R-Thigh-Tw0") == 0);      // shipped table: nothing ignored
        static constexpr pm::Ignore tab[2] = {{L"Ab-L-Breast", pm::G_PELVIS}, {L"Ab-", pm::G_HEAD}};
        assert(pm::ignore_mask(tab, L"Ab-L-Breast") == (pm::G_PELVIS | pm::G_HEAD) && pm::ignore_mask(tab, L"Ab-R-Hip-Reg") == pm::G_HEAD && pm::ignore_mask(tab, L"Bip001-X") == 0);
    }
    // shape fit: ratios, clamp, stretch
    {
        assert(pm::seg_ratio(30, 10) == 2.0f && pm::seg_ratio(5, 10) == 0.7f && std::fabs(pm::seg_ratio(18, 10) - 1.8f) < 1e-6f && std::fabs(pm::seg_ratio(11, 10) - 1.1f) < 1e-6f);
        assert(pm::seg_ratio(0, 10) == 1 && pm::seg_ratio(10, NAN) == 1 && pm::seg_ratio(INFINITY, 10) == 1 && pm::seg_ratio(10, 0.5f) == 1);
        { int n; auto* t = pm::seg_table(n); assert(n == 14 && std::wstring(t[0].bone) == L"Bip001-Spine" && std::wstring(t[13].child) == L"Bip001-R-Foot"); }
        // capsule along u = (0,-1,0), centre 10 cm down, half 8, axis along u: s = 1.2 -> centre 12, half 9.6
        V3 c{0, -10, 0}; float half = 8; pm::stretch_along(c, half, {0, 1, 0}, {0, -1, 0}, 1.2f);
        assert(near(c, {0, -12, 0}) && std::fabs(half - 9.6f) < 1e-4f);
        // axis perpendicular to u: centre still moves along u, half unchanged; s = 1 is identity
        V3 c2{3, -10, 0}; float h2 = 5; pm::stretch_along(c2, h2, {1, 0, 0}, {0, -1, 0}, 1.2f); assert(near(c2, {3, -12, 0}) && h2 == 5);
        V3 c3{3, -10, 1}; float h3 = 5; pm::stretch_along(c3, h3, {0, 1, 0}, {0, -1, 0}, 1.0f); assert(near(c3, {3, -10, 1}) && h3 == 5);
        V3 c4{1, 2, 3}, e4{1, 1, 1}; float r4 = 4, h4 = 6; pm::scale_iso(c4, r4, h4, e4, 2.0f); assert(near(c4, {2, 4, 6}) && r4 == 8 && h4 == 12 && near(e4, {2, 2, 2}));
    }
    // profile
    {
        auto cr = pm::profile_for(L"CH_M_NA_21_Body", true);
        assert(cr.proxyShapes && !cr.poseEdit && !cr.softPress);
        assert(pm::profile_for(L"CH_M_NA_21_Body", false).poseEdit);                                   // creature_profile = 0: old behaviour
        assert(pm::profile_for(L"CH_NPC_Adam_01_Body", true).poseEdit && pm::profile_for(L"CH_NPC_TachyNPC_Body", true).softPress && !pm::profile_for(L"CH_NPC_TachyNPC_Body", true).proxyShapes);
    }
    std::puts("test_press: all checks passed");
}
