// press_math.hpp: pure math + data tables of the soft press and participant shape quality (agent 4, v0.47). No UE4SS here,
// so test_press.cpp can check it. Needs fit.hpp (V3, len, V3 operators) included first.
// Borrowed from Skyrim HDT-SMP / CBPC: a per-bone spring (frequency + damping, so a dent rebounds and rings out a little),
// a soft limit on the displacement (no hard plateau), collision groups with an ignore table (data, not code branches).
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <string>

namespace pm
{
// ---- 1. depth -> displacement ------------------------------------------------------------------------------------
// Linear up to knee*m (a light touch is followed 1:1, so contact stays where the colliders meet), then C1-smooth towards
// the cap m (tanh), never above it. The old clamp_len was linear then flat: a visible kink while pressing deeper.
inline float soft_cap(float d, float m, float knee = 0.5f)
{
    if (!(m > 0) || !(d > 0) || !std::isfinite(m)) return 0.0f;
    if (!std::isfinite(d)) return m;
    knee = std::fmin(std::fmax(knee, 0.0f), 0.95f); float k = knee * m;
    if (d <= k) return d;
    float room = m - k;                                          // > 0 because knee < 1
    return k + room * std::tanh((d - k) / room);
}
inline V3 soft_cap_v(V3 v, float m) { float l = len(v); return std::isfinite(l) && l > 1e-6f ? v * (soft_cap(l, m) / l) : V3{0, 0, 0}; }

// ---- 2. spring ---------------------------------------------------------------------------------------------------
struct Spring { V3 x{0, 0, 0}, v{0, 0, 0}; };
// x'' = w^2 (target - x) - 2 zeta w x', advanced EXACTLY by dt (closed form, underdamped), so any dt (a hitch frame) is stable.
// zeta is clamped to [0.1, 0.95]; hz to [0.5, 20]; dt to [0, 0.1] s.
inline void spring_step(Spring& s, V3 target, float dt, float hz, float zeta)
{
    dt = std::fmin(std::fmax(dt, 0.0f), 0.1f); hz = std::fmin(std::fmax(hz, 0.5f), 20.0f); zeta = std::fmin(std::fmax(zeta, 0.1f), 0.95f);
    if (dt <= 0) return;
    float w = 6.2831853f * hz, a = zeta * w, wd = w * std::sqrt(1.0f - zeta * zeta);
    float e = std::exp(-a * dt), c = std::cos(wd * dt), sn = std::sin(wd * dt);
    auto one = [&](float x0, float v0, float tg, float& xo, float& vo) {
        float e0 = x0 - tg;
        xo = tg + e * (e0 * c + (v0 + a * e0) / wd * sn);
        vo = e * (v0 * c - (a * v0 + w * w * e0) / wd * sn);
    };
    one(s.x.x, s.v.x, target.x, s.x.x, s.v.x); one(s.x.y, s.v.y, target.y, s.x.y, s.v.y); one(s.x.z, s.v.z, target.z, s.x.z, s.v.z);
}
// settled: close to the target and (almost) not moving: the press hands the bone back to the engine's own spring
inline bool spring_rest(const Spring& s, V3 target, float xEps = 0.05f, float vEps = 2.0f) { return len(s.x - target) < xEps && len(s.v) < vEps; }

struct Tuning { float hz, zeta; };
// per soft area (SMP: per-bone stiffness / damping): breasts ring a little, hips less, thighs hardly. Overshoot ~ exp(-pi zeta / sqrt(1-zeta^2)).
inline Tuning soft_tuning(const std::wstring& bone)
{
    if (bone.find(L"Breast") != std::wstring::npos) return {5.0f, 0.45f};     // ~20 % rebound
    if (bone.find(L"Hip") != std::wstring::npos) return {6.0f, 0.65f};        // ~7 %
    return {7.0f, 0.8f};                                                      // thigh: ~1.5 %
}

// ---- 3. collision groups + ignore table (data) -----------------------------------------------------------------------
enum Grp : uint8_t { G_NONE = 0, G_TORSO = 1, G_HAND = 2, G_PELVIS = 4, G_HEAD = 8, G_ARM = 16, G_LEG = 32 };
// collider bone name -> group (first match wins; hands first so "Hand"/"Finger" never count as arm)
inline uint8_t grp_of(const wchar_t* bone)
{
    struct E { const wchar_t* key; uint8_t g; };
    static const E t[] = {{L"Hand", G_HAND}, {L"Finger", G_HAND}, {L"Forearm", G_ARM}, {L"UpperArm", G_ARM}, {L"Head", G_HEAD}, {L"Pelvis", G_PELVIS},
                          {L"Thigh", G_LEG}, {L"Calf", G_LEG}, {L"Foot", G_LEG}, {L"Spine", G_TORSO}};
    if (!bone) return G_NONE;
    for (auto& e : t) if (std::wcsstr(bone, e.key)) return e.g;
    return G_NONE;
}
// Which collider groups a soft area ignores. Shipped table = nothing ignored: today's behaviour (hands intend to touch, the
// pelvis dents hips / thighs, genital contact is held by the contact bones which the press never moves). A pair that should stop
// pushing is one line here, e.g. {L"Ab-L-Breast", G_PELVIS}. Prefix match on the soft bone name.
struct Ignore { const wchar_t* soft; uint8_t groups; };
static constexpr Ignore kPressIgnore[1] = {{nullptr, 0}};
template <size_t N> inline uint8_t ignore_mask(const Ignore (&tab)[N], const wchar_t* soft)
{
    uint8_t m = 0;
    for (auto& e : tab) if (e.soft && std::wcsncmp(soft, e.soft, std::wcslen(e.soft)) == 0) m |= e.groups;
    return m;
}
inline uint8_t ignore_mask(const wchar_t* soft) { return ignore_mask(kPressIgnore, soft); }

// ---- 4. participant shape fit (bone length ratios) ---------------------------------------------------------------------
// Adam is spawned wearing Eve's physics asset: Eve-sized shapes on his skeleton. Child bone of each body bone = the end of
// its capsule; the ratio of that bone-to-child distance (his live pose / Eve's live pose) stretches the shape along the bone.
struct Seg { const wchar_t* bone; const wchar_t* child; };
inline const Seg* seg_table(int& n)
{
    static const Seg t[] = {
        {L"Bip001-Spine", L"Bip001-Spine1"}, {L"Bip001-Spine1", L"Bip001-Spine2"}, {L"Bip001-Spine2", L"Bip001-Neck"}, {L"Bip001-Neck", L"Bip001-Head"},
        {L"Bip001-L-Clavicle", L"Bip001-L-UpperArm"}, {L"Bip001-L-UpperArm", L"Bip001-L-Forearm"}, {L"Bip001-L-Forearm", L"Bip001-L-Hand"},
        {L"Bip001-R-Clavicle", L"Bip001-R-UpperArm"}, {L"Bip001-R-UpperArm", L"Bip001-R-Forearm"}, {L"Bip001-R-Forearm", L"Bip001-R-Hand"},
        {L"Bip001-L-Thigh", L"Bip001-L-Calf"}, {L"Bip001-L-Calf", L"Bip001-L-Foot"}, {L"Bip001-R-Thigh", L"Bip001-R-Calf"}, {L"Bip001-R-Calf", L"Bip001-R-Foot"}};
    n = int(sizeof t / sizeof t[0]); return t;
}
// his length / Eve's length, clamped; 1 (= leave the shape) when either length is unusable
inline float seg_ratio(float his, float eve, float lo = 0.7f, float hi = 2.0f)
{
    if (!(his > 1.0f) || !(eve > 1.0f) || !std::isfinite(his) || !std::isfinite(eve)) return 1.0f;
    return std::fmin(std::fmax(his / eve, lo), hi);
}
// stretch a shape (bone-local centre c, capsule axis dir `ax` (unit, bone-local), half length) by s along the unit bone axis u.
// The centre moves along u only; the capsule half-length follows by how much its axis lies along u. Radius is not touched.
inline void stretch_along(V3& c, float& half, V3 ax, V3 u, float s)
{
    float cu = c.x * u.x + c.y * u.y + c.z * u.z;
    c = c + u * (cu * (s - 1.0f));
    float au = std::fabs(ax.x * u.x + ax.y * u.y + ax.z * u.z);
    half *= 1.0f + (s - 1.0f) * au;
}
// isotropic version for a creature proxy (shapes borrowed from Eve's asset): length, girth and offset all follow the bone ratio
inline void scale_iso(V3& c, float& r, float& half, V3& ext, float s) { c = c * s; r *= s; half *= s; ext = ext * s; }

// ---- 5. creature profile -----------------------------------------------------------------------------------------------
// What differs for a non-humanoid-actor participant (Naytiba CH_M_NA_*, CREATURE_SPIKE.md): it is a plain skeletal mesh on a
// SkeletalMeshActor, no AnimBP / Ab- soft springs, its proportions are not Eve's. It collides and presses Eve, but nothing of it is
// pose-edited, and it has no soft areas of its own. Without a physics asset, Eve's shapes scaled by bone ratios stand in.
struct Profile { bool poseEdit, softPress, proxyShapes; const wchar_t* name; };
inline Profile profile_for(const std::wstring& mesh, bool creatureProfile)
{
    static const Profile biped{true, true, false, L"biped"}, creature{false, false, true, L"creature"};
    if (creatureProfile && mesh.rfind(L"CH_M_", 0) == 0) return creature;       // Art/Character/Monster/CH_M_NA_*
    return biped;
}
}   // namespace pm
