// SBCollide v0.49: live soft press (G4) + hard separation in the final pose (G5/G6) for Stellar Blade (UE4SS C++ mod).
// Every frame (Eve's actor tick): the partner's hands, forearms, head, chest, pelvis and legs, plus Eve's own hands, are
// spheres; where one overlaps one of Eve's soft areas (breasts, butt pads, thighs), that area's SpringBone is pushed out of
// it (clamped per area, smoothed in time, stiffness lowered only while pressed). Works for any scene and any spawner: the
// partner is found by the skeletal mesh he wears (Adam / Tachy), not by actor class.
// Keys: Ctrl+Shift+F7 everything on/off (master switch), F8 test press (left breast 4 cm in), F9 reload config.txt, F10 spine bend test,
// F11 hard separation on/off.
// Hard separation (phase 2): solver.hpp (shared with the offline auto-tuner in tune/) rotates Eve's spine / neck and runs
// two-bone IK on her limbs, once per rendered frame from our own spawned actor ticking in TG_PostUpdateWork (after the
// physics blend, before the bones are sent to the renderer), on BOTH double-buffered pose arrays; the animated pose is put
// back in EngineTick post, so the next frame never starts from the edit. Attached hair / accessories are re-attached.
// Facts from in-game runs (2026-11-23):
//  - the live SpringBone nodes are in CharacterMesh0's MAIN AnimInstance (CH_P_EVE_01_AnimBP_New_C); the per-outfit
//    post-process instances hold KawaiiPhysics nodes for accessories / cloth only
//  - node layout is stock UE 4.26 (BoneLocation right after ErrorResetThresh, SpringStiffness right after MaxDisplacement),
//    but BoneLocation lives in a body frame, not world space: the world->spring transform is fitted each frame (Horn) from
//    springs we are not writing; writes are refused while that fit is off by more than FIT_OK_CM
//  - writing BoneLocation every frame shows in game (left breast moved, 2026-11-23); a stiff spring pulled it back between
//    writes (in-out loop), hence the lowered stiffness while pressed
#include <Mod/CppUserModBase.hpp>
#include <UE4SSProgram.hpp>
#include <DynamicOutput/DynamicOutput.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/UObjectArray.hpp>
#include <Unreal/UFunction.hpp>
#include <Unreal/UScriptStruct.hpp>
#include <Unreal/FProperty.hpp>
#include <Unreal/AActor.hpp>
#include <Unreal/Hooks.hpp>
#include <Unreal/Core/HAL/UnrealMemory.hpp>
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "fit.hpp"
#include "solver.hpp"
#include "press_math.hpp"
#include "obs.hpp"   // own log file, config parser, waiters, fault sites (agent 5; unit-tested by test_obs.cpp)

using namespace RC;
using namespace RC::Unreal;

// config.txt as written on first run. Keep in step with Cfg below (same values). The release ships no config.txt:
// the mod writes this, so a new user always gets the tuned defaults.
static constexpr const wchar_t* CFG_DEFAULTS =
    L"# SBCollide settings. Ctrl+Shift+F9 reloads this file in game; delete it to get the defaults back.\n"
    L"# 1 = on, 0 = off. Lengths in cm, angles in degrees, rates per second.\n"
    L"\n# general (Ctrl+Shift+F7 turns collisions on / off)\n"
    L"enabled = 1\n"
    L"# 1 = a status line every second in UE4SS.log (for bug reports and the cost per frame)\n"
    L"log = 0\n"
    L"\n# soft parts: how far chest, hips and thighs may be pushed in, and how fast they follow / spring back\n"
    L"strength = 1.0\nradius_scale = 1.0\nhand_radius = 4.5\nmax_breast = 4.0\nmax_hip = 3.0\nmax_thigh = 2.0\nrate_in = 30\nrate_out = 10\n"
    L"\n# bodies make room: leaning and bending out of each other (Ctrl+Shift+F11 turns it on / off)\n"
    L"separation = 1\nsep_strength = 1.5\nsep_rate = 6\nmax_spine_deg = 8\nmax_head_deg = 10\nhead_pin_cm = 30\n"
    L"\n# arms and legs: feet stay planted, touching hands stay put, elbows / knees swing out of the way\n"
    L"pin_feet = 1\npin_dist = 5\nmax_reach_cm = 8\narm_swivel_deg = 80\nleg_swivel_deg = 15\nswivel_speed_deg = 45\n"
    L"\n# partners: anyone this close to Eve with a body collision shape takes part\n"
    L"participant_cm = 200\npartner_moves = 1\nshape_pad_cm = 8\nsoft_press_partners = 1\nsoft_max_cm = 4\nsoft_rate = 20\n"
    L"\n# 1 = dents ring out like a spring (rebound); shapes of Adam fitted to his bones; creatures (CH_M_*) collide and press only\n"
    L"press_spring = 1\nshape_fit = 1\ncreature_profile = 1\n"
    L"\n# breast shaking tests (KI-1): spring stiffness of a pressed soft area (stock game 400; 20 = softest), how far past the dent it may travel (cm),\n"
    L"# trace = 1 writes ~30 s of per-frame press values to SBCollide.log (re-armed by Ctrl+Shift+F9)\n"
    L"press_stiff = 20\npress_travel_cm = 0.5\ntrace = 0\n"
    L"\n# 1 = Eve's breasts are dented in the final pose (after the game's own breast springs ran, like the partners): no fight with the springs, no shaking.\n"
    L"# Needs separation = 1; with separation off (Ctrl+Shift+F11) the old way (writing the spring state) is used. 0 = always the old way\n"
    L"press_pose = 1\n";
static constexpr float FIT_OK_CM = 3.0f, TEST_PUSH_CM = 4.0f, PARTNER_CM = 300.0f;

struct Cfg
{   // config.txt next to the mod's dlls folder; written with these defaults when missing
    bool enabled = true, log = false;
    float strength = 1.0f;          // scales every push
    float radius_scale = 1.0f;      // scales the soft-area spheres (the mesh p90 radius)
    float hand_radius = 4.5f;       // palm sphere
    float max_breast = 4.0f, max_hip = 3.0f, max_thigh = 2.0f;   // cm, the most an area gives way
    float rate_in = 30.0f, rate_out = 10.0f;                     // 1/s, how fast a press follows / releases
    // phase 2 (hard separation): Eve's spine / head / arms / legs rotate out of the partner's body in the final pose
    bool separation = true;                                      // Ctrl+Shift+F11 toggles
    float sep_strength = 1.5f, sep_rate = 6.0f;                  // push scale; 1/s smoothing
    float max_spine_deg = 8.0f, max_head_deg = 10.0f;
    float head_pin_cm = 30.0f;                                   // head within this of his pelvis = oral, head left alone
    // G6 limbs (two-bone IK): pinned ends keep their animated place, the elbow / knee swivels out of his body
    bool pin_feet = true;                                        // feet stay where the animation puts them
    float pin_dist = 5.0f;                                       // cm: a hand this close to him is a touch, pinned
    float max_reach_cm = 8.0f;                                   // cm: most a hand / foot target may move
    float arm_swivel_deg = 80.0f, leg_swivel_deg = 15.0f;        // most an elbow / knee swings about the shoulder-hand / hip-foot line
    float swivel_speed_deg = 45.0f;                              // deg/s: most an elbow / knee swing changes per second
    // participants (any actor near Eve with a body physics asset)
    float participant_cm = 200.0f;                               // cm: actors this close to Eve take part
    bool partner_moves = true;                                   // participants that are bipeds move too (correction split)
    float shape_pad_cm = 8.0f;                                   // cm added to every physics-asset shape radius (tuned offline)
    bool soft_press_partners = true;                             // participants' breasts / butt pads give way (pose edit)
    float soft_max_cm = 4.0f, soft_rate = 20.0f;                 // most a participant's soft bone gives way; 1/s follow
    // v0.47 press quality (press_math.hpp); each can be switched back to the v0.46 behaviour
    bool press_spring = true;                                    // dents ring out like a spring (rebound) + smooth cap; 0 = v0.46 exponential follow + hard cap
    bool shape_fit = true;                                       // participants sharing Eve's physics asset (Adam): shapes stretched by bone length ratios
    bool creature_profile = true;                                // CH_M_* creatures: collide + press only (no pose edit), Eve's shapes scaled when no physics asset
    float press_stiff = 20.0f, press_travel_cm = 0.5f;           // v0.48 (KI-1): stiffness of a fully pressed area (was the STIFF_PRESS constant), MaxDisplacement margin past the dent
    bool trace = false;                                          // v0.48: ~30 s of per-frame breast press values in SBCollide.log
    bool press_pose = true;                                      // v0.49 (KI-1): Eve's breasts dent by editing the final pose instead of writing the SpringBone state
};

struct Weak
{   // object pointer + its GUObjectArray slot: never call into an actor a scene already destroyed
    UObject* p = nullptr; int32_t idx = -1;
    void set(UObject* o) { p = o; idx = o ? o->GetInternalIndex() : -1; }
    bool ok() const
    {
        if (!p || idx < 0) return false;
        auto it = FUObjectArray::IndexToObject(idx);
        return it && it->GetUObject() == p && !it->IsPendingKill() && !it->IsUnreachable();
    }
};

struct Soft
{
    const TCHAR* bone; const TCHAR* parent;
    V3 center; float radius; float Cfg::*maxPress;   // sphere in the parent bone's space, measured on the SB body mesh
    int32_t off = -1; FName parentName{}, boneName{}; int boneIdx = -1, parentIdx = -1;
    V3 smooth{0, 0, 0}; bool saved = false; float sMax = 1, sStiff = 400;
    std::vector<int> posSub;   // v0.49: this bone + descendants in Eve's pose buffer (press_pose), filled on first use
    pm::Spring sp{}; float hz = 6.0f, zeta = 0.6f; uint8_t ignore = 0;   // press spring state, its tuning (pm::soft_tuning), collider groups this area ignores
};

inline bool isBreastSoft(const Soft& s) { return std::wstring_view(s.bone).find(L"Breast") != std::wstring_view::npos; }
struct Ref { int32_t off; FName bone; int idx = -1; };
struct Press   // one actor's spring-driven soft press (phase 1): its anim instance, soft springs and the spring-frame fit
{
    Weak comp, inst; std::vector<Soft> softs; std::vector<Ref> refs;
    Rigid lastT{}; std::chrono::steady_clock::time_point lastFitOk{}, lastDiag{}; bool mapped = false; int fitPts = 0;
};

struct Collider { const TCHAR* a; const TCHAR* b; float radius; bool hand; FName na{}, nb{}; uint8_t grp = 0; };   // sphere at a, or midway a-b; grp = pm::grp_of(a)

class SBCollide : public CppUserModBase
{
    Cfg cfg; std::wstring cfgPath;
    Weak eve, mesh;
    std::vector<Weak> partners;
    UFunction* fnLoc = nullptr; UFunction* fnXf = nullptr; UFunction* fnCompLoc = nullptr;
    int32_t locName = 0, locRet = 8, xfName = 0, xfSpace = 8, xfRet = 16;
    int32_t offMax = -1, offErr = -1, offSpring = 0;
    std::vector<Soft> softDefs; Press ep;                      // soft areas (template) + Eve's press
    std::vector<Collider> partnerCols, selfCols; std::vector<uint8_t> colGrp;   // colGrp: see gatherColliders
    struct ColCache { UObject* comp; const void* cols; std::vector<std::pair<V3, float>> pts; std::vector<uint8_t> grp; };
    std::vector<ColCache> colCache;                              // sphere positions per (comp, collider list), cleared at the start of each tick
    std::chrono::steady_clock::time_point lastFind{}, lastLog{};
    // partner candidates = GameplayStatics::GetAllActorsOfClass(Actor) (walks the world's actor lists only); replaces
    // UObjectGlobals::FindAllOf, which walks every UObject and its class chain: a 50-70 ms hitch every 2 s in scenes (v0.41 log).
    // Not the actor tick hook: PEFA partners do not tick as actors (v0.42 log: partners=0 in scenes)
    UObject* gsCDO = nullptr; UFunction* fnAllActors = nullptr; UClass *skmCls = nullptr, *actorCls = nullptr;
    int32_t offRoot = -1, offKids = -1, offRel = -1, offParent = -1, aaWorld = -1, aaCls = -1, aaOut = -1;
    bool testPress = false;
    enum : uint32_t { K_F7 = 1, K_F8 = 2, K_F9 = 4, K_F10 = 8, K_F11 = 16 };
    std::atomic<uint32_t> keyReq{0};                               // hotkey requests, set on the UE4SS thread
    std::vector<Hook::GlobalCallbackId> hookIds;
    StringType lastMapMsg, lastScanMsg;
    // cost per frame (ms): frameMs collects this frame's work, folded into the 1 s window at EngineTick post
    double frameMs = 0, winMs = 0, winMax = 0; int winN = 0; std::chrono::steady_clock::time_point lastCost{};
    struct Timed
    {
        double& acc; std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
        ~Timed() { acc += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
    };
    std::set<StringType> logged;

    // ---- v0.47 (agent 3, perf): per-phase timers + ProcessEvent counters (the "cost detail" line) and the time-sliced partner scan
    static constexpr double SCAN_SLICE_MS = 0.5, FRAME_BUDGET_MS = 2.0;   // scan work allowed per frame; frame cost above which scan slices are skipped
    static constexpr float TOL_NEW = 0.5f, TOL_KNOWN = 2.0f;               // WasRecentlyRendered window (s): new candidates / participants already set up
    double scanMs = 0, pressMs = 0, poseMs = 0, restoreMs = 0, lastFrameMs = 0;      // this frame per phase (frameMs counts all of them)
    double winScan = 0, winScanMax = 0, winPress = 0, winPose = 0, winRestore = 0;   // 1 s window sums
    struct Cnt { uint64_t peLoc = 0, peXf = 0, peOther = 0, scans = 0, actors = 0, skel = 0, near_ = 0, skipped = 0, idle = 0, ticks = 0, triggers = 0; } cnt, cntPrev;
    struct PArr { UObject** d; int32_t n, m; };
    double lastSliceMs = 0; int emptySearches = 0; bool dropLogged = false; std::chrono::steady_clock::time_point lastEveSearch{};
    struct Scan { int phase = 0, nSkel = 0, starved = 0, live = 0; double ms = 0; std::vector<Weak> actors, comps, near_; size_t pos = 0, dpos = 0; V3 me{0, 0, 0}; bool again = false; } scan;
    int lastAttachSig = -1; std::chrono::steady_clock::time_point lastTrigger{};
    uint64_t aliveFrame = ~0ull, eveTickFrame = 0; int retryLeft = 0; bool eveAlive = false, searched = false;
    std::vector<std::array<int, 2>> selfIdx;                               // bone indices of selfCols (second = -1 for a single point)

    // ---- phase 2: hard separation, edited into the FINAL pose (the component-space bone buffer) right after
    // FinalizeBoneTransform, which calls each AnimInstance's BlueprintPostEvaluateAnimation through ProcessEvent: after
    // animation and springs, before attachments update and before render. No vtable hook needed.
    struct Arr { uint8_t* d; int32_t n, m; };
    SepSolver solver;                                          // Eve's separation solver (solver.hpp, shared with tune/)
    struct ChildCache { std::vector<std::pair<Weak, int>> attached; std::chrono::steady_clock::time_point at{}; UObject* of = nullptr; };
    UFunction *fnNumBones = nullptr, *fnBoneName = nullptr, *fnParentBone = nullptr, *fnC2W = nullptr;
    FName spine2Name{}, pelvisName{};
    Weak mainInst, bonesOf; int nBones = 0, iSpine2 = -1, iHead = -1;
    std::map<StringType, int> boneIdx; std::vector<int32_t> csOffs;
    std::vector<Xf> origCS; Xf c2w{}; std::chrono::steady_clock::time_point lastPose{}, lastSepLog{};
    bool spineTest = false, sepReady = false, inHook = false; int iLUA = -1, iRUA = -1;
    int32_t csPair = -1, csPairKnown = -1;                       // offset of ComponentSpaceTransformsArray[2] (fixed per class)
    std::vector<int> parent; std::vector<StringType> boneNames;
    Xf *editBuf = nullptr, *editBuf2 = nullptr; std::vector<Xf> savedCS, savedCS2;   // this frame's edit, restored after render
    UFunction *fnRelGet = nullptr, *fnRelSet = nullptr, *fnSockBone = nullptr;
    int traceLeft = 0;   // v0.48: frames of breast press trace still to write (trace = 1 arms 1800)
    uint64_t frameNo = 0, editedFrame = ~0ull, lastFrameLog = 0; int edits = 0, childUpdates = 0;
    Weak ticker; std::chrono::steady_clock::time_point lastSpawnTry{};

    static auto now() { return std::chrono::steady_clock::now(); }

    // ------------------------------------------------------------------ observability (agent 5; obs.hpp, notes/agent-5-observability.md)
    // Every `Output::send<...>(...)` written inside this class lands HERE (a class member named Output hides RC::Output): the same
    // line goes to UE4SS.log, and the same text to SBCollide.log next to config.txt (rotated, never throws). A bad format string
    // is reported as a line instead of being thrown into the game.
    struct Output
    {
        static inline obs::FileLog* file = nullptr;
        template <auto L, class... A> static void send(StringViewType f, A... a)
        {
            StringType msg;
            try { msg = fmt::vformat(fmt::detail::to_string_view(f), RC_STD_MAKE_FORMAT_ARGS(a...)); }
            catch (...) { msg = StringType(STR("[SBCollide] (log format error in: ")) + StringType(f) + STR(")\n"); }
            try { RC::Output::send<L>(STR("{}"), msg); } catch (...) {}
            if (file) file->line(msg);
        }
    };
    static constexpr const char* TESTED_UE4SS_SHA256 = "E0CC51CE5B47D5BE82194510B0B4B4054DD15CE0322A983655A022F92D27DABE";   // RevOG SB-UE4SS 1.3 (v3.0.1 Beta, git 08a0733)
    static constexpr size_t LOG_CAP = 1024 * 1024;               // SBCollide.log; one rotated copy (.1) is kept
    obs::FileLog flog; std::wstring logPath;
    obs::Site sTick{"tick-pre"}, sPost{"engine-tick-post"}, sLate{"late-tick-edit"}, sKeys{"hotkeys"};
    obs::Site* sites[4] = {&sTick, &sPost, &sLate, &sKeys};
    // "waiting for X" lines (start, 5 / 15 / 30 / 60 s, then every minute, then "ready after N s"): driven by heartbeat()
    obs::Waiter wEve{L"Eve (player-controlled CH_P_EVE_01_Blueprint_C)", 0.0}, wSprings{L"Eve's SpringBone nodes (soft press)", 3.0},
                wPose{L"the pose buffers (separation)", 3.0}, wTicker{L"the late ticker actor (separation)", 5.0};
    bool tripped = false, sawTickPre = false;
    double hbAt = 0, hbCheck = 0, hbMs = 0, hbMax = 0; unsigned hbN = 0, hbSlow = 0; StringType hbState; std::chrono::steady_clock::time_point hbChange{};
    // filled by findPartners (agent 3) after every scan; heartbeat() prints it. at = obs::nowS() of that scan, actors < 0 = never
    struct ScanStat { int actors = -1, skel = 0, within = 0, rejected = 0; double ms = 0, at = 0; } scanStat;
    struct HookFlag { bool& f; explicit HookFlag(bool& x) : f(x) { f = true; } ~HookFlag() { f = false; } };   // inHook can never stay stuck on

    // one hook / callback boundary: C++ exceptions and SEH faults are caught, counted, logged (first 3, then one line per 10 s with
    // the number skipped) and never silent; 10 in a row (3 SEH) switch collisions off with a loud line (F7 turns them back on)
    void fault(obs::Site& s, const std::wstring& what, int weight)
    {
        auto v = s.fault(what, weight, obs::nowS());
        if (v.emit) Output::send<LogLevel::Error>(STR("[SBCollide] {} | log: {}\n"), v.text, logPath);
        if (v.trip)
        {
            tripped = true; cfg.enabled = false; testPress = false; spineTest = false;
            Output::send<LogLevel::Error>(STR("[SBCollide] DISABLED: {} failed {} times in a row, collisions are OFF now. Ctrl+Shift+F7 turns them on again. Send us {} and UE4SS.log.\n"),
                                          obs::widen(s.name), s.consec, logPath);
        }
    }
    template <class F> void guard(obs::Site& s, F&& f)
    {
        using Fn = std::remove_reference_t<F>;
        void (*thunk)(void*) = [](void* c) { (*static_cast<Fn*>(c))(); };
        std::wstring what; unsigned long code = 0; void* addr = nullptr; int rc = 0;
        try { rc = obs::sehRun(thunk, &f, &code, &addr); }
        catch (const std::exception& e) { rc = 2; what = obs::widen(e.what()); }
        catch (...) { rc = 2; what = L"unknown C++ exception"; }
        if (rc == 0) { s.ok(); return; }
        try { if (rc == 1) what = obs::sehText(code, addr); fault(s, what, rc == 1 ? 4 : 1); } catch (...) {}
    }
    void obsFrame() { hbMs += frameMs; hbMax = std::max(hbMax, frameMs); ++hbN; if (frameMs > 8.0) ++hbSlow; }   // called once per frame, before frameMs resets
    // runs every frame from EngineTick post (independent of Eve ticking): the waiters, a state line when something changes and a
    // health line every 30 s. v0.46 had partners=0 invisible for hours: now "participants 0 ... rejected N, scan ..." is in the log.
    void heartbeat()
    {
        double t = obs::nowS(); if (hbAt == 0) hbAt = t;
        bool evOk = eve.ok() && mesh.ok(), sepWanted = cfg.enabled && cfg.separation;
        for (auto m : {wEve.update(t, evOk), wSprings.update(t, !evOk || ep.mapped), wPose.update(t, !evOk || sepReady), wTicker.update(t, !evOk || !sepReady || !sepWanted || ticker.ok())})
            if (!m.empty()) Output::send<LogLevel::Verbose>(STR("[SBCollide] {}\n"), m);
        if (t - hbCheck < 0.5) return;   // the state string below is built twice a second, not every frame
        hbCheck = t;
        int moving = 0, springs = 0; for (auto& p : parts) { moving += p.movable; springs += p.press.mapped; }
        StringType faults; for (auto* s : sites) if (s->total) faults += std::format(STR("{} {}{} "), obs::widen(s->name), s->total, s->tripped ? STR("(TRIPPED)") : STR(""));
        StringType st = std::format(STR("eve {} | springs {} | pose hook {} ticker {} | participants {} (moving {}, spring press {}, humanoid {}) rejected {} | collisions {} separation {}{} | faults {}"),
            evOk ? STR("ok") : STR("MISSING"), ep.mapped ? STR("mapped") : STR("NOT mapped"), sepReady ? STR("ready") : STR("UNAVAILABLE"), ticker.ok() ? STR("ok") : STR("none"),
            parts.size(), moving, springs, partners.size(), rejected.size(), cfg.enabled ? STR("on") : STR("OFF"), cfg.separation ? STR("on") : STR("off"), tripped ? STR(" (disabled after faults)") : STR(""),
            faults.empty() ? StringType(STR("none")) : faults);
        bool changed = st != hbState && now() - hbChange > std::chrono::seconds(1);
        if (!changed && t - hbAt < 30) return;
        double age = lastFind.time_since_epoch().count() ? std::chrono::duration<double>(now() - lastFind).count() : -1;
        StringType scan = scanStat.actors < 0 ? StringType(STR("no scan result yet")) :
            std::format(STR("{} actors, {} skeletal meshes, {} within {} cm, {} rejected, {:.1f} ms, {:.0f} s ago"), scanStat.actors, scanStat.skel, scanStat.within, cfg.participant_cm, scanStat.rejected, scanStat.ms, t - scanStat.at);
        Output::send<LogLevel::Verbose>(STR("[SBCollide] {}: {} | find() ran {} s ago, scan: {} | cost avg {:.3f} max {:.2f} ms over {} frames ({} over 8 ms) | log file {}\n"),
            changed ? STR("state") : STR("health"), st, age < 0 ? StringType(STR("never")) : std::format(STR("{:.1f}"), age), scan, hbN ? hbMs / hbN : 0.0, hbMax, hbN, hbSlow,
            flog.ok() ? STR("ok") : std::format(STR("NOT WRITABLE ({} lines dropped)"), flog.dropped()));
        hbState = st; hbChange = now(); hbAt = t; hbMs = hbMax = 0; hbN = hbSlow = 0;
        if (logged.size() > 4096) { logged.clear(); Output::send<LogLevel::Verbose>(STR("[SBCollide] log-once set cleared (soak guard)\n")); }
    }

    // startup identity (AGENTS.md rule 2): opens SBCollide.log with a header, then logs the game exe and the host UE4SS.dll
    // (size + SHA-256, a warning when it is not the build this mod was made and tested for). Never throws.
    void logIdentity()
    {
        try
        {
            wchar_t exe[MAX_PATH]{}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
            StringType os = STR("Windows ?"); using RtlGetVer = LONG(WINAPI*)(OSVERSIONINFOW*);
            if (auto fn = reinterpret_cast<RtlGetVer>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))))
            { OSVERSIONINFOW v{}; v.dwOSVersionInfoSize = sizeof v; if (fn(&v) == 0) os = std::format(STR("Windows {}.{}.{}"), v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber); }
            bool okLog = flog.open(logPath, LOG_CAP, std::format(STR("=== SBCollide {} start | {} | pid {} | game exe {} | config {}"), ModVersion, os, GetCurrentProcessId(), exe, cfgPath));
            if (!okLog) RC::Output::send<LogLevel::Warning>(STR("[SBCollide] WARN cannot write {}: SBCollide.log is off (UE4SS.log still has everything)\n"), logPath);
            else Output::send<LogLevel::Verbose>(STR("[SBCollide] own log file: {} (sessions are appended, rotated at {} KB, older lines in SBCollide.log.1); the same lines are in UE4SS.log\n"), logPath, LOG_CAP / 1024);
            WIN32_FILE_ATTRIBUTE_DATA fa{}; StringType game = STR("size / date unknown");
            if (GetFileAttributesExW(exe, GetFileExInfoStandard, &fa))
            {
                SYSTEMTIME st{}; FileTimeToSystemTime(&fa.ftLastWriteTime, &st);
                game = std::format(STR("{} bytes, modified {:04}-{:02}-{:02}"), (uint64_t(fa.nFileSizeHigh) << 32) | fa.nFileSizeLow, st.wYear, st.wMonth, st.wDay);
            }
            Output::send<LogLevel::Verbose>(STR("[SBCollide] game: {} ({}) | mod {} built for SB-UE4SS 1.3\n"), exe, game, ModVersion);
            wchar_t hp[MAX_PATH]{}; HMODULE host = GetModuleHandleW(L"UE4SS.dll");
            if (host && GetModuleFileNameW(host, hp, MAX_PATH))
            {
                uint64_t sz = 0; double t0 = obs::nowS(); std::string sha = obs::sha256File(hp, &sz); double ms = (obs::nowS() - t0) * 1000;
                if (sha == TESTED_UE4SS_SHA256)
                    Output::send<LogLevel::Verbose>(STR("[SBCollide] host UE4SS: {} ({} bytes) sha256 {} - the tested build (RevOG SB-UE4SS 1.3, v3.0.1 Beta, git 08a0733); hashed in {:.0f} ms\n"), hp, sz, obs::widen(sha.c_str()), ms);
                else
                    Output::send<LogLevel::Warning>(STR("[SBCollide] WARN host UE4SS: {} ({} bytes) sha256 {} - NOT the tested build (RevOG SB-UE4SS 1.3): unsupported, struct layouts may differ, expect no effect or a crash. Send this line with any report.\n"),
                                                    hp, sz, sha.empty() ? STR("(could not be read)") : obs::widen(sha.c_str()));
            }
            else Output::send<LogLevel::Warning>(STR("[SBCollide] WARN host UE4SS: the UE4SS.dll module was not found, cannot tell which build this runs in\n"));
        }
        catch (const std::exception& e) { RC::Output::send<LogLevel::Warning>(STR("[SBCollide] WARN identity check failed: {}\n"), obs::widen(e.what())); }
        catch (...) { RC::Output::send<LogLevel::Warning>(STR("[SBCollide] WARN identity check failed (unknown error)\n")); }
    }

    // ------------------------------------------------------------------ engine calls (UFUNCTIONs via ProcessEvent)
    V3 loc(UObject* comp, FName bone)
    {
        alignas(16) uint8_t p[96]{}; std::memcpy(p + locName, &bone, sizeof(FName));
        comp->ProcessEvent(fnLoc, p); ++cnt.peLoc; V3 v; std::memcpy(&v, p + locRet, sizeof v); return v;
    }
    void xf(UObject* comp, FName bone, Q4& q, V3& t, uint8_t space = 0)                   // 0 RTS_World, 2 RTS_Component
    {
        alignas(16) uint8_t p[128]{}; std::memcpy(p + xfName, &bone, sizeof(FName)); p[xfSpace] = space;
        comp->ProcessEvent(fnXf, p); ++cnt.peXf; std::memcpy(&q, p + xfRet, sizeof q); std::memcpy(&t, p + xfRet + 16, sizeof t);
    }
    V3 compLoc(UObject* comp) { alignas(16) uint8_t p[32]{}; comp->ProcessEvent(fnCompLoc, p); ++cnt.peOther; V3 v; std::memcpy(&v, p, sizeof v); return v; }
    static int32_t offsetOf(UStruct* s, const TCHAR* n) { FProperty* p = s ? s->FindProperty(FName(n, FNAME_Add)) : nullptr; return p ? p->GetOffset_Internal() : -1; }

    template <class R> R call(UObject* o, UFunction* f, const TCHAR* argName = nullptr, const void* arg = nullptr, size_t n = 0)
    {
        alignas(16) uint8_t p[256]{}; R r{};
        if (argName) { int32_t ao = offsetOf(f, argName); if (ao < 0 || ao + n > sizeof p) return r; std::memcpy(p + ao, arg, n); }
        o->ProcessEvent(f, p); ++cnt.peOther;
        int32_t ro = offsetOf(f, STR("ReturnValue")); if (ro >= 0 && ro + sizeof r <= sizeof p) std::memcpy(&r, p + ro, sizeof r);
        return r;
    }
    // the pose as ANIMATED (before our phase-2 edit): springs simulate in it, so the soft press must work in it too
    bool poseFresh() const { return !origCS.empty() && now() - lastPose < std::chrono::milliseconds(100); }
    V3 c2wApply(V3 p) const { return c2w.t + rot(c2w.q, p * c2w.s.x); }
    V3 animLoc(FName b, int idx) { return poseFresh() && idx >= 0 && idx < (int)origCS.size() ? c2wApply(origCS[idx].t) : loc(mesh.p, b); }
    void animXf(FName b, int idx, Q4& q, V3& t)
    {
        if (poseFresh() && idx >= 0 && idx < (int)origCS.size()) { q = qmul(c2w.q, origCS[idx].q); t = c2wApply(origCS[idx].t); }
        else xf(mesh.p, b, q, t);
    }
    int bidx(const StringType& n) const { auto it = boneIdx.find(n); return it == boneIdx.end() ? -1 : it->second; }
    void resolveIdx()
    {
        for (auto& r : ep.refs) r.idx = bidx(r.bone.ToString());
        for (auto& sf : ep.softs) { sf.boneIdx = bidx(sf.bone); sf.parentIdx = bidx(sf.parent); }
    }

    // ------------------------------------------------------------------ phase 2: bones, pose buffer, separation
    bool buildBones()
    {
        eveKids.of = nullptr; sepReady = false; boneIdx.clear(); csOffs.clear(); origCS.clear();
        if (!fnNumBones)
        {
            fnNumBones = mesh.p->GetFunctionByNameInChain(STR("GetNumBones"));
            fnBoneName = mesh.p->GetFunctionByNameInChain(STR("GetBoneName"));
            fnParentBone = mesh.p->GetFunctionByNameInChain(STR("GetParentBone"));
            fnC2W = mesh.p->GetFunctionByNameInChain(STR("K2_GetComponentToWorld"));
            spine2Name = FName(STR("Bip001-Spine2"), FNAME_Add); pelvisName = FName(STR("Bip001-Pelvis"), FNAME_Add);
        }
        if (!fnNumBones || !fnBoneName || !fnParentBone || !fnC2W)
        {
            if (logged.insert(STR("p2fns")).second)
                Output::send<LogLevel::Verbose>(STR("[SBCollide] phase 2 off: bone functions missing ({} {} {} {})\n"),
                                                fnNumBones != nullptr, fnBoneName != nullptr, fnParentBone != nullptr, fnC2W != nullptr);
            return false;
        }
        nBones = call<int32_t>(mesh.p, fnNumBones);
        if (nBones <= 0 || nBones > 20000) return false;
        std::vector<FName> names(nBones);
        boneNames.assign(nBones, StringType{});
        for (int i = 0; i < nBones; ++i) { names[i] = call<FName>(mesh.p, fnBoneName, STR("BoneIndex"), &i, sizeof i); boneIdx[names[i].ToString()] = i; boneNames[i] = names[i].ToString(); }
        std::vector<std::vector<int>> kids(nBones); parent.assign(nBones, -1);
        for (int i = 0; i < nBones; ++i)
        {
            int pi = bidx(call<FName>(mesh.p, fnParentBone, STR("BoneName"), &names[i], sizeof(FName)).ToString());
            if (pi >= 0 && pi != i) { kids[pi].push_back(i); parent[i] = pi; }
        }
        iSpine2 = bidx(STR("Bip001-Spine2")); iPelvisEve = bidx(STR("Bip001-Pelvis")); iHead = bidx(STR("Bip001-Head")); iLUA = bidx(STR("Bip001-L-UpperArm")); iRUA = bidx(STR("Bip001-R-UpperArm"));
        solver.bind(boneNames, parent);
        resolveIdx();
        // the bone buffers: TArray<FTransform> members of the component with one element per bone (two component-space
        // buffers, double-buffered, plus the bone-space one); which one is current is decided per frame
        uint8_t* base = reinterpret_cast<uint8_t*>(mesh.p);
        int32_t size = mesh.p->GetClassPrivate()->GetPropertiesSize();
        Q4 q; V3 t; xf(mesh.p, spine2Name, q, t, 2);
        StringType desc;
        for (int32_t o = 0x30; iSpine2 >= 0 && o + 16 <= size; o += 8)
        {
            Arr a; std::memcpy(&a, base + o, sizeof a);
            if (a.n != nBones || a.m < a.n || a.m > a.n + 65536 || !a.d || (reinterpret_cast<uintptr_t>(a.d) & 15)) continue;
            MEMORY_BASIC_INFORMATION mi{};
            if (!VirtualQuery(a.d, &mi, sizeof mi) || mi.State != MEM_COMMIT ||
                a.d + size_t(a.n) * 48 > reinterpret_cast<uint8_t*>(mi.BaseAddress) + mi.RegionSize) continue;
            Xf x; std::memcpy(&x, a.d + size_t(iSpine2) * 48, sizeof x);
            csOffs.push_back(o); desc += std::format(STR("{:#x}:{:.2f}cm "), o, len(x.t - t));
        }
        // ComponentSpaceTransformsArray[2]: two TArray<FTransform> 16 bytes apart (X, X+16), both sized to the bone count; the
        // renderer alternates them (double buffered). The 0/1 index ints the stock layout puts at X+64/X+68 are NOT reliable in
        // this game, so they only gate the structural match; the read buffer is picked per frame by GetSocketTransform.
        // The offset is fixed for the component class: once verified it is kept, because a rebuild can run mid mesh swap,
        // before the arrays are resized (v0.12 then picked a local-space array and crashed writing into it).
        csPair = -1;
        auto rd = [&](int32_t o) { int32_t v = -1; if (o >= 0 && o + 4 <= size) std::memcpy(&v, base + o, 4); return v; };
        if (csPairKnown >= 0) csPair = csPairKnown;
        else
            for (int32_t o : csOffs)
                for (int32_t X : {o, o - 16})
                {
                    int32_t e = rd(X + 64), r = rd(X + 68); if (csPair >= 0 || X < 0 || e < 0 || e > 1 || r < 0 || r > 1) continue;
                    Arr a0, a1; std::memcpy(&a0, base + X, sizeof a0); std::memcpy(&a1, base + X + 16, sizeof a1);
                    if (a0.n != nBones || a1.n != nBones || !a0.d || !a1.d) continue;
                    if (len(reinterpret_cast<Xf*>((r ? a1 : a0).d)[iSpine2].t - t) < 0.5f) csPair = csPairKnown = X;
                }
        sepReady = !csOffs.empty() && iSpine2 >= 0;
        sepReady = sepReady && csPair >= 0;
        Output::send<LogLevel::Verbose>(STR("[SBCollide] phase 2: {} bones, pose buffers at {:#x} | {}\n"), nBones, csPair,
                                        sepReady ? STR("ready") : STR("UNAVAILABLE: pose buffers not found (game update?), separation and F10 are off"));
        return sepReady;
    }

    // v0.19: our own late tick. No actor in this game ticks after physics through AActor::Tick and the camera event is native
    // (v0.18 found neither), so spawn a bare AActor whose tick runs in TG_PostUpdateWork: after physics blend and the camera
    // update, before render. Its AActor::Tick goes through the UE4SS actor-tick hook like any other actor.
    void spawnTicker()
    {
        if (!eve.ok()) return;
        auto* actorCls = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.Actor"));
        auto* gs = UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, STR("/Script/Engine.Default__GameplayStatics"));
        auto* tf = UObjectGlobals::StaticFindObject<UScriptStruct*>(nullptr, nullptr, STR("/Script/Engine.TickFunction"));
        UFunction* fBegin = gs ? gs->GetFunctionByNameInChain(STR("BeginDeferredActorSpawnFromClass")) : nullptr;
        UFunction* fFinish = gs ? gs->GetFunctionByNameInChain(STR("FinishSpawningActor")) : nullptr;
        if (!actorCls || !gs || !tf || !fBegin || !fFinish)
        {
            Output::send<LogLevel::Verbose>(STR("[SBCollide] phase 2: cannot spawn the late ticker ({} {} {} {} {})\n"), actorCls != nullptr, gs != nullptr, tf != nullptr, fBegin != nullptr, fFinish != nullptr);
            return;
        }
        Xf id{{0, 0, 0, 1}, {0, 0, 0}, 0, {1, 1, 1}, 0};
        auto put = [&](uint8_t* p, UFunction* f, const TCHAR* n, const void* v, size_t sz) { int32_t o = offsetOf(f, n); if (o >= 0) std::memcpy(p + o, v, sz); };
        alignas(16) uint8_t pb[256]{};
        UObject* ctx = eve.p; uint8_t always = 1;
        put(pb, fBegin, STR("WorldContextObject"), &ctx, sizeof ctx); put(pb, fBegin, STR("ActorClass"), &actorCls, sizeof actorCls);
        put(pb, fBegin, STR("SpawnTransform"), &id, sizeof id); put(pb, fBegin, STR("CollisionHandlingOverride"), &always, 1);
        gs->ProcessEvent(fBegin, pb);
        UObject* a = nullptr; int32_t ro = offsetOf(fBegin, STR("ReturnValue")); if (ro >= 0) std::memcpy(&a, pb + ro, sizeof a);
        if (!a) { Output::send<LogLevel::Verbose>(STR("[SBCollide] phase 2: late ticker spawn returned null\n")); return; }
        if (auto* pat = a->GetValuePtrByPropertyNameInChain<uint8_t>(STR("PrimaryActorTick")))
        {   // must be set before FinishSpawning registers the tick function
            for (const TCHAR* b : {STR("bCanEverTick"), STR("bStartWithTickEnabled")})
                if (auto* bp = CastField<FBoolProperty>(tf->FindProperty(FName(b, FNAME_Add)))) bp->SetPropertyValueInContainer(pat, true);
            if (int32_t g = offsetOf(tf, STR("TickGroup")); g >= 0) pat[g] = 5;   // TG_PostUpdateWork
        }
        alignas(16) uint8_t pf[128]{};
        put(pf, fFinish, STR("Actor"), &a, sizeof a); put(pf, fFinish, STR("SpawnTransform"), &id, sizeof id);
        gs->ProcessEvent(fFinish, pf);
        ticker.set(a);
        Output::send<LogLevel::Verbose>(STR("[SBCollide] phase 2: late ticker spawned ({})\n"), a->GetFullName());
    }
    // v0.21: components attached to a bone we rotated (hair, hairpin, earrings, weapon) were placed by UpdateChildTransforms
    // before our late edit, so they stayed at the unbent pose. Re-run their attachment against the edited socket: set the
    // relative transform to a nudged value and back (SetRelativeTransform skips unchanged values), teleporting so physics
    // and hair sims don't see a velocity. The next frame's FinalizeAnimationUpdate re-places them from the fresh pose.
    void updateChildren() { if (editBuf && (int)savedCS.size() == nBones) updateChildrenOf(mesh.p, solver, nBones, [&](const StringType& n) { return bidx(n); }, eveKids, editBuf, savedCS.data()); }
    // edited / anim: the pose after and before the edit; only children on a bone that visibly moved are re-attached
    template <class IdxFn> void updateChildrenOf(UObject* comp, const SepSolver& S, int nB, IdxFn idxOf, ChildCache& cc, const Xf* edited, const Xf* anim)
    {
        if (S.ops.empty() || !comp) return;
        if (!fnRelGet) { fnRelGet = mesh.p->GetFunctionByNameInChain(STR("GetRelativeTransform")); fnRelSet = mesh.p->GetFunctionByNameInChain(STR("K2_SetRelativeTransform")); fnSockBone = mesh.p->GetFunctionByNameInChain(STR("GetSocketBoneName")); }
        if (!fnRelGet || !fnRelSet) return;
        auto moved = [&](int b) { return len(edited[b].t - anim[b].t) > 0.2f || qangle(qmul(edited[b].q, qconj(anim[b].q))) > 0.0087f; };   // 0.2 cm / 0.5 deg
        auto& attached = cc.attached;
        if (now() - cc.at > std::chrono::seconds(2) || cc.of != comp)
        {   // attached children and the bone each hangs on, refreshed every 2 s (not per frame: lookups by name are slow)
            cc.at = now(); cc.of = comp; attached.clear();
            auto kids = comp->GetValuePtrByPropertyNameInChain<Arr>(STR("AttachChildren"));
            for (int i = 0; kids && kids->d && kids->n > 0 && kids->n <= 256 && i < kids->n; ++i)
            {
                UObject* c = reinterpret_cast<UObject**>(kids->d)[i]; if (!c) continue;
                auto sock = c->GetValuePtrByPropertyNameInChain<FName>(STR("AttachSocketName")); if (!sock) continue;
                int bi = idxOf(sock->ToString());
                if (bi < 0 && fnSockBone) bi = idxOf(call<FName>(comp, fnSockBone, STR("InSocketName"), sock, sizeof(FName)).ToString());   // socket -> its bone
                if (bi >= 0) { Weak w; w.set(c); attached.push_back({w, bi}); }
            }
        }
        int32_t oT = offsetOf(fnRelSet, STR("NewTransform")), oTp = offsetOf(fnRelSet, STR("bTeleport"));
        if (oT < 0) return;
        for (auto& [w, bi] : attached)
        {
            if (bi >= nB || !w.ok() || !moved(bi)) continue;
            UObject* c = w.p;
            Xf rel = call<Xf>(c, fnRelGet);
            for (float nudge : {0.01f, 0.0f})
            {
                alignas(16) uint8_t p[512]{}; Xf r = rel; r.t.x += nudge;
                std::memcpy(p + oT, &r, sizeof r); if (oTp >= 0) p[oTp] = 1;
                c->ProcessEvent(fnRelSet, p);
            }
            ++childUpdates;
        }
    }
    Xf* pairBuf(int k)
    {
        if (csPair < 0 || !mesh.ok()) return nullptr;
        Arr a; std::memcpy(&a, reinterpret_cast<uint8_t*>(mesh.p) + csPair + 16 * k, sizeof a);
        return a.n == nBones && a.d ? reinterpret_cast<Xf*>(a.d) : nullptr;
    }
    // EngineTick post (UGameEngine::Tick returned: RedrawViewports already copied the bones to the renderer): put the
    // animated pose back in both buffers, so the next frame's animation, physics and IK never start from our edit
    void restorePose()
    {
        Xf* b = editBuf; editBuf = nullptr; Xf* b2 = editBuf2; editBuf2 = nullptr;
        auto inPair = [&](Xf* x) { return x && (x == pairBuf(0) || x == pairBuf(1)); };
        if (b2 && inPair(b2) && (int)savedCS2.size() == nBones) std::memcpy(b2, savedCS2.data(), nBones * sizeof(Xf));
        if (b && inPair(b) && (int)savedCS.size() == nBones) std::memcpy(b, savedCS.data(), nBones * sizeof(Xf));
        for (auto& p : parts)
        {
            Xf *e = p.edit, *e2 = p.edit2; p.edit = p.edit2 = nullptr;
            if (!e || !p.comp.ok()) continue;
            auto inP = [&](Xf* x) { return x && (x == partBuf(p, 0) || x == partBuf(p, 1)); };
            if (e2 && inP(e2) && (int)p.saved2.size() == p.nBones) std::memcpy(e2, p.saved2.data(), p.nBones * sizeof(Xf));
            if (inP(e) && (int)p.anim.size() == p.nBones) std::memcpy(e, p.anim.data(), p.nBones * sizeof(Xf));
        }
    }
    // v0.18: called once per RENDERED frame from the first actor tick in TG_PostPhysics or later. Her evaluation runs on
    // only some frames (rate control) while physics blend + render send run every frame, so editing at PostEvaluate showed
    // on alternate frames only (v0.16/17 drift). By TG_PostPhysics the blend has completed and nothing rebuilds the pose
    // before render; EngineTick post restores it, so the next frame starts clean.
    void poseEdit()
    {
        if (!((cfg.enabled && cfg.separation) || spineTest) || !sepReady) return;   // F7 off = everything off (review 4)
        // the mesh is double buffered and the renderer alternates the two arrays: edit the one GetSocketTransform reads,
        // replay the same rotations on the other; both are restored after render (EngineTick post)
        Xf *b0 = pairBuf(0), *b1 = pairBuf(1), *cs = b0, *other = b1;
        if (!b0) { cs = b1; other = nullptr; }
        if (!cs) return;
        if (other && iSpine2 >= 0)
        {
            Q4 q0; V3 t0; xf(mesh.p, spine2Name, q0, t0, 2);
            float e0 = len(b0[iSpine2].t - t0), e1 = len(b1[iSpine2].t - t0);
            if (e1 < e0) std::swap(cs, other);
        }
        savedCS.assign(cs, cs + nBones); origCS = savedCS;              // animated pose (the soft press fits against it)
        editBuf = cs; editBuf2 = other; if (other) savedCS2.assign(other, other + nBones);
        ++edits; solver.ops.clear();
        struct Save { SBCollide* m; Xf* o; ~Save() { if (o) m->solver.mirror(o); } } save{this, other};
        c2w = call<Xf>(mesh.p, fnC2W);
        if (std::fabs(c2w.s.x) < 1e-3f) c2w.s = {1, 1, 1};
        float dt = std::clamp(std::chrono::duration<float>(now() - lastPose).count(), 0.0f, 0.1f); lastPose = now();
        auto statLine = [&]() { auto r = std::format(STR("frames {} edited {} children re-attached {}"), frameNo - lastFrameLog, edits, childUpdates);
                                 lastFrameLog = frameNo; edits = childUpdates = 0; return r; };
        if (spineTest)
        {   // G5: constant 15 deg forward/back bend of the Spine1 subtree about her shoulder (left-right) axis
            auto& ch = solver.chains[0];
            if (ch.ri >= 0 && iLUA >= 0 && iRUA >= 0)
            {
                V3 ax = cs[iRUA].t - cs[iLUA].t; float l = len(ax), h = 15.0f * 3.14159265f / 360.0f;
                if (l > 1e-3f) { ax = ax * (std::sin(h) / l); solver.applyOp(cs, ch.ri, ch.sub, {ax.x, ax.y, ax.z, std::cos(h)}); }
            }
            if (now() - lastSepLog > std::chrono::seconds(2))
            {
                Output::send<LogLevel::Verbose>(STR("[SBCollide] spine bend applied ({})\n"), statLine());
                lastSepLog = now();
            }
            return;
        }
        // everyone's animated pose this frame: movers from their pose buffers, colliders from bone queries
        int movers = 1;
        for (auto& p : parts)
        {
            p.posed = false; p.edit = p.edit2 = nullptr;
            if (!p.comp.ok()) continue;
            p.c2w = call<Xf>(p.comp.p, fnC2W); if (std::fabs(p.c2w.s.x) < 1e-3f) p.c2w.s = {1, 1, 1};
            if (p.movable && cfg.partner_moves)
            {
                Xf *a0 = partBuf(p, 0), *a1 = partBuf(p, 1), *pc = a0, *po = a1;
                if (!a0) { pc = a1; po = nullptr; }
                if (pc)
                {
                    if (po) { Q4 q; V3 t; xf(p.comp.p, spine2Name, q, t, 2); if (len(po[p.iSpine2].t - t) < len(pc[p.iSpine2].t - t)) std::swap(pc, po); }
                    p.anim.assign(pc, pc + p.nBones); p.edit = pc; p.edit2 = po; if (po) p.saved2.assign(po, po + p.nBones);
                    p.posed = true; ++movers; continue;
                }
            }
            p.anim.assign(p.nBones, Xf{{0, 0, 0, 1}, {0, 0, 0}, 0, {1, 1, 1}, 0});
            for (size_t k = 0; k < p.shapes.size(); ++k) if (p.shapes[k].bi >= 0) { Q4 q; V3 t; xf(p.comp.p, p.shapeFN[k], q, t, 2); p.anim[p.shapes[k].bi].q = q; p.anim[p.shapes[k].bi].t = t; }
            for (size_t k = 0; k < p.hands.size(); ++k) { Q4 q; V3 t; xf(p.comp.p, p.handFN[k], q, t, 2); p.anim[p.hands[k].bi].q = q; p.anim[p.hands[k].bi].t = t; }
            if (p.iPelvis >= 0) { Q4 q; V3 t; xf(p.comp.p, pelvisName, q, t, 2); p.anim[p.iPelvis].t = t; }
            p.posed = true;
        }
        auto toW = [](const Xf& m) { return [m](V3 v) { return m.t + rot(m.q, v * m.s.x); }; };
        auto fromW = [](const Xf& m) { return [m](V3 w) { return rot(qconj(m.q), w - m.t) * (1.0f / m.s.x); }; };
        std::vector<std::vector<Cap>> pcaps(parts.size()), phands(parts.size()); std::vector<std::pair<bool, V3>> ppel(parts.size(), {false, V3{0, 0, 0}});
        for (size_t i = 0; i < parts.size(); ++i)
        {
            auto& p = parts[i]; if (!p.posed) continue;
            shapeCaps(p.shapes, p.anim.data(), toW(p.c2w), pcaps[i]); for (auto& c : pcaps[i]) c.r += cfg.shape_pad_cm;
            shapeCaps(p.hands, p.anim.data(), toW(p.c2w), phands[i]);
            if (p.iPelvis >= 0) ppel[i] = {true, toW(p.c2w)(p.anim[p.iPelvis].t)};
        }
        std::vector<Cap> ecaps, ehands; shapeCaps(eveShapes, savedCS.data(), toW(c2w), ecaps); for (auto& c : ecaps) c.r += cfg.shape_pad_cm;
        shapeCaps(eveHands, savedCS.data(), toW(c2w), ehands);
        SepParams P = sepParams(); P.sep_strength /= float(movers);
        size_t nCols = 0;
        {   // Eve against everyone
            auto f = fromW(c2w); std::vector<Cap> cols; std::vector<V3> pel;
            std::vector<Cap> gd;   // the others' hands: never pushed away, but no bend may drive her deeper into them
            for (size_t i = 0; i < parts.size(); ++i) { for (auto& c : pcaps[i]) cols.push_back({f(c.p), f(c.q), c.r}); for (auto& c : phands[i]) gd.push_back({f(c.p), f(c.q), c.r}); if (ppel[i].first) pel.push_back(f(ppel[i].second)); }
            solver.step(cs, savedCS.data(), cols, pel, dt, P, gd); nCols = cols.size();
            if (cfg.press_pose && ep.mapped)   // v0.49: Eve's breast dents, shifted with their child bones; recorded as ops so the second pose buffer gets them too
                for (auto& s : ep.softs)
                    if (s.boneIdx >= 0 && isBreastSoft(s) && len(s.smooth) > 0.02f)
                    {
                        if (s.posSub.empty()) s.posSub = solver.subtreeOf(s.boneIdx);
                        if (!s.posSub.empty()) solver.applyMove(cs, s.boneIdx, s.posSub, s.smooth);
                    }
        }
        for (size_t i = 0; i < parts.size(); ++i)
        {   // each mover against Eve and the others
            auto& p = parts[i]; if (!p.edit) continue;
            auto f = fromW(p.c2w); std::vector<Cap> cols; std::vector<V3> pel;
            std::vector<Cap> gd; for (auto& c : ehands) gd.push_back({f(c.p), f(c.q), c.r});
            for (auto& c : ecaps) cols.push_back({f(c.p), f(c.q), c.r});
            if (iPelvisEve >= 0) pel.push_back(f(toW(c2w)(savedCS[iPelvisEve].t)));
            for (size_t j = 0; j < parts.size(); ++j) if (j != i) { for (auto& c : pcaps[j]) cols.push_back({f(c.p), f(c.q), c.r}); for (auto& c : phands[j]) gd.push_back({f(c.p), f(c.q), c.r}); if (ppel[j].first) pel.push_back(f(ppel[j].second)); }
            p.solver.step(p.edit, p.anim.data(), cols, pel, dt, P, gd);
            if (cfg.soft_press_partners && !p.press.mapped) p.solver.stepSoft(p.edit, cols, dt, P);   // their soft areas give way too
            if (p.edit2) p.solver.mirror(p.edit2);
            updateChildrenOf(p.comp.p, p.solver, p.nBones, [&](const StringType& n) { return p.bidx(n); }, p.kids, p.edit, p.anim.data());
        }
        if (cfg.log && now() - lastSepLog > std::chrono::seconds(1))
        {
            lastSepLog = now(); StringType r;
            auto summary = [&](const SepSolver& S) {
                StringType o;
                for (auto& ch : S.chains) if (ch.deg > 0.2f) o += std::format(STR("{} {:.1f}deg  "), ch.root, ch.deg);
                for (auto& L : S.limbs) if (L.ri >= 0 && (L.logReach > 0.05f || std::fabs(L.logSwivel) > 0.2f)) o += std::format(STR("{}{} reach {:.1f}cm swivel {:.1f}deg  "), L.root, L.pinned ? STR("(pinned)") : STR(""), L.logReach, L.logSwivel);
                return o.empty() ? StringType(STR("none")) : o; };
            r = STR("Eve: ") + summary(solver);
            for (auto& p : parts) if (p.edit)
            {
                r += STR("| ") + p.mesh + STR(": ") + summary(p.solver);
                for (auto& sf : p.solver.softs) if (len(sf.off) > 0.05f) r += std::format(STR("{} soft {:.1f}cm  "), p.names[sf.bi], len(sf.off));
            }
            Output::send<LogLevel::Verbose>(STR("[SBCollide] sep: participants {} (moving {}) shapes {} head pinned {} closest gap {} {} | {}\n"), parts.size(), movers - 1, nCols,
                                            solver.headPinned, nCols ? std::format(STR("{:.1f}cm"), solver.gap) : StringType(STR("-")), statLine(), r);
        }
    }
    SepParams sepParams() const
    {
        SepParams p; p.sep_strength = cfg.sep_strength; p.sep_rate = cfg.sep_rate; p.max_spine_deg = cfg.max_spine_deg; p.max_head_deg = cfg.max_head_deg;
        p.head_pin_cm = cfg.head_pin_cm; p.pin_feet = cfg.pin_feet; p.pin_dist = cfg.pin_dist; p.max_reach_cm = cfg.max_reach_cm;
        p.arm_swivel_deg = cfg.arm_swivel_deg; p.leg_swivel_deg = cfg.leg_swivel_deg; p.swivel_speed_deg = cfg.swivel_speed_deg; p.soft_max_cm = cfg.soft_max_cm; p.soft_rate = cfg.soft_rate; return p;
    }

    // ------------------------------------------------------------------ config
    void loadCfg()
    {
        // v0.47 (agent 5): parsing and reporting live in obs.hpp (test_obs.cpp): nan / inf / overflow / text / negative / huge values,
        // a UTF-8 BOM and unknown keys are all REPORTED (SBCollide.log + UE4SS.log), never silently skipped. The chain below is the
        // setter: a key is known when CFG_DEFAULTS has it (add new keys THERE first, then one else-if here).
        cfg = Cfg{};
        std::wstring text; bool have = obs::readFileWide(cfgPath, text), wrote = false;
        if (!have) { std::wofstream o(cfgPath); o << CFG_DEFAULTS; wrote = bool(o); text = CFG_DEFAULTS; }   // the file we write is what we read back
        auto uni = obs::parseConfig(CFG_DEFAULTS, [](const std::wstring&, float) { return true; });
        std::set<std::wstring> known; for (auto& kv : uni.applied) known.insert(kv.first);
        auto setter = [&](const std::wstring& k, float x) {
            if (!known.count(k)) return false;
            if (k == L"enabled") cfg.enabled = x != 0; else if (k == L"log") cfg.log = x != 0;
            else if (k == L"strength") cfg.strength = x; else if (k == L"radius_scale") cfg.radius_scale = x;
            else if (k == L"hand_radius") cfg.hand_radius = x;
            else if (k == L"max_breast") cfg.max_breast = x; else if (k == L"max_hip") cfg.max_hip = x; else if (k == L"max_thigh") cfg.max_thigh = x;
            else if (k == L"rate_in") cfg.rate_in = x; else if (k == L"rate_out") cfg.rate_out = x;
            else if (k == L"separation") cfg.separation = x != 0;
            else if (k == L"sep_strength") cfg.sep_strength = x; else if (k == L"sep_rate") cfg.sep_rate = x;
            else if (k == L"max_spine_deg") cfg.max_spine_deg = x; else if (k == L"max_head_deg") cfg.max_head_deg = x;
            else if (k == L"head_pin_cm") cfg.head_pin_cm = x;
            else if (k == L"pin_feet") cfg.pin_feet = x != 0; else if (k == L"pin_dist") cfg.pin_dist = x;
            else if (k == L"max_reach_cm") cfg.max_reach_cm = x;
            else if (k == L"arm_swivel_deg") cfg.arm_swivel_deg = x; else if (k == L"leg_swivel_deg") cfg.leg_swivel_deg = x;
            else if (k == L"swivel_speed_deg") cfg.swivel_speed_deg = x;
            else if (k == L"participant_cm") cfg.participant_cm = x; else if (k == L"partner_moves") cfg.partner_moves = x != 0;
            else if (k == L"shape_pad_cm") cfg.shape_pad_cm = x;
            else if (k == L"soft_press_partners") cfg.soft_press_partners = x != 0; else if (k == L"soft_max_cm") cfg.soft_max_cm = x;
            else if (k == L"soft_rate") cfg.soft_rate = x;
            else if (k == L"press_spring") cfg.press_spring = x != 0; else if (k == L"shape_fit") cfg.shape_fit = x != 0;
            else if (k == L"creature_profile") cfg.creature_profile = x != 0;
            else if (k == L"press_stiff") cfg.press_stiff = x; else if (k == L"press_travel_cm") cfg.press_travel_cm = x;
            else if (k == L"trace") { cfg.trace = x != 0; traceLeft = cfg.trace ? 1800 : 0; }
            else if (k == L"press_pose") cfg.press_pose = x != 0;
            return true;
        };
        // sanity limits (far above every tuned value): a typo like strength = 1000 is clamped AND reported instead of wrecking the pose
        static const std::map<std::wstring, float> LIM = {{L"strength", 10}, {L"radius_scale", 5}, {L"hand_radius", 20}, {L"max_breast", 20}, {L"max_hip", 20}, {L"max_thigh", 20},
            {L"rate_in", 200}, {L"rate_out", 200}, {L"sep_strength", 10}, {L"sep_rate", 100}, {L"max_spine_deg", 45}, {L"max_head_deg", 60}, {L"head_pin_cm", 200}, {L"pin_dist", 50},
            {L"max_reach_cm", 50}, {L"arm_swivel_deg", 180}, {L"leg_swivel_deg", 180}, {L"swivel_speed_deg", 720}, {L"participant_cm", 2000}, {L"shape_pad_cm", 30}, {L"soft_max_cm", 20}, {L"soft_rate", 200}, {L"press_stiff", 1000}, {L"press_travel_cm", 10}};
        auto rep = obs::parseConfig(text, setter, 10000.0f, [](const std::wstring& k) { auto it = LIM.find(k); return it == LIM.end() ? 0.0f : it->second; });
        // keys missing from an older config keep their Cfg{} defaults (no appending: the file stays the user's)
        for (auto& c : partnerCols) if (c.hand) c.radius = cfg.hand_radius;
        for (auto& c : selfCols) if (c.hand) c.radius = cfg.hand_radius;
        for (auto& l : rep.lines) Output::send<LogLevel::Warning>(STR("[SBCollide] WARN {}\n"), l);
        Output::send<LogLevel::Verbose>(STR("[SBCollide] config {} ({}): {} settings read, {} rejected, {} unknown, {} clamped | values: {}| not in the file (defaults used): {}\n"), cfgPath,
            have ? STR("read") : wrote ? STR("not found, defaults written") : STR("not found and NOT writable: built-in defaults"),
            rep.applied.size(), rep.rejected, rep.unknown, rep.clamped, obs::appliedList(rep), obs::missingKeys(rep, uni));
        if (!have && !wrote) Output::send<LogLevel::Warning>(STR("[SBCollide] WARN cannot write {}: the config folder is read-only; settings cannot be changed until it is writable\n"), cfgPath);
    }

    // ------------------------------------------------------------------ discovery
    void mapNodes(Press& P, UObject* ai)
    {
        auto& softs = P.softs; auto& refs = P.refs;
        for (auto& s : softs) s.off = -1;
        refs.clear(); StringType seen;
        for (FProperty* p : ai->GetClassPrivate()->ForEachPropertyInChain())
        {
            if (p->GetName().find(STR("SpringBone")) == StringType::npos) continue;
            uint8_t* node = reinterpret_cast<uint8_t*>(ai) + p->GetOffset_Internal();
            FName bone; std::memcpy(&bone, node + offSpring, sizeof(FName));
            StringType bn = bone.ToString(); if (bn.empty() || bn == STR("None")) continue;
            seen += bn + STR(" ");
            bool soft = false;
            for (auto& s : softs) if (bn == s.bone) { s.off = p->GetOffset_Internal(); soft = true; }
            float maxd; std::memcpy(&maxd, node + offMax, 4);
            if (!soft && maxd <= 5.0f) refs.push_back({p->GetOffset_Internal(), bone});   // small springs sit near their bone
        }
        int found = 0; for (auto& s : softs) found += s.off >= 0;
        if (&P == &ep) resolveIdx(); else for (auto& r : refs) r.idx = -1;
        P.mapped = found > 0 && refs.size() >= 3;
        if (logged.insert(STR("nodes:") + ai->GetClassPrivate()->GetName()).second)
        {   // phase-2 scouting: which node types does Eve's main graph have (ModifyBone / TwoBoneIK / ... = reflected inputs
            // we could drive without a pose hook)? "AnimGraphNode_ModifyBone_3" -> "ModifyBone"
            std::map<StringType, int> types;
            for (FProperty* p : ai->GetClassPrivate()->ForEachPropertyInChain())
            {
                StringType n = p->GetName();
                if (n.rfind(STR("AnimGraphNode_"), 0) != 0) continue;
                n = n.substr(14); auto u = n.find_last_of(STR('_'));
                if (u != StringType::npos && u + 1 < n.size() && std::iswdigit(n[u + 1])) n = n.substr(0, u);
                ++types[n];
            }
            StringType s; for (auto& [k, v] : types) s += std::format(STR("{} x{}  "), k, v);
            Output::send<LogLevel::Verbose>(STR("[SBCollide] {} node types: {}\n"), ai->GetClassPrivate()->GetName(), s);
        }
        StringType msg = std::format(STR("{}: {} of {} soft springs, {} reference springs | {}"), ai->GetClassPrivate()->GetName(), found, softs.size(), refs.size(), seen);
        if (cfg.log || msg != lastMapMsg) { lastMapMsg = msg; Output::send<LogLevel::Verbose>(STR("[SBCollide] {}\n"), msg); }
    }

    // ---- actor-agnostic collision shapes: every skeletal mesh's physics asset (the engine's own per-bone capsules / spheres /
    // boxes for ragdolls and hits). Read once per mesh by reflection; logged and dumped to shapes/<mesh>.json for the tuner.
    struct BodyShape { StringType bone; int type; V3 c; Q4 q; float r, half; V3 ext; };   // type 0 capsule (local Z), 1 sphere, 2 box
    std::map<StringType, std::vector<BodyShape>> shapeCache;
    std::map<StringType, StringType> shapePA;                    // mesh name -> physics asset name it was read from ("NONE" = none)
    StringType meshOf(UObject* comp)
    {
        auto skm = comp ? comp->GetValuePtrByPropertyNameInChain<UObject*>(STR("SkeletalMesh")) : nullptr;
        return skm && *skm ? (*skm)->GetName() : StringType();
    }
    static Q4 rotatorQ(const float* prc)
    {   // FRotator (pitch, yaw, roll degrees) -> FQuat, as FRotator::Quaternion
        const float d = 3.14159265f / 360.0f; float sp = std::sin(prc[0] * d), cp = std::cos(prc[0] * d), sy = std::sin(prc[1] * d), cy = std::cos(prc[1] * d),
              sr = std::sin(prc[2] * d), cr = std::cos(prc[2] * d);
        return {cr * sp * sy - sr * cp * cy, -cr * sp * cy - sr * cp * sy, cr * cp * sy - sr * sp * cy, cr * cp * cy + sr * sp * sy};
    }
    const std::vector<BodyShape>& readShapes(UObject* comp)
    {
        static std::vector<BodyShape> none;
        auto skm = comp ? comp->GetValuePtrByPropertyNameInChain<UObject*>(STR("SkeletalMesh")) : nullptr;
        if (!skm || !*skm) return none;
        StringType meshName = (*skm)->GetName();
        if (auto it = shapeCache.find(meshName); it != shapeCache.end()) return it->second;
        auto& out = shapeCache[meshName];
        UObject* pa = nullptr;
        if (auto o = comp->GetValuePtrByPropertyNameInChain<UObject*>(STR("PhysicsAssetOverride")); o && *o) pa = *o;
        if (!pa) if (auto o = (*skm)->GetValuePtrByPropertyNameInChain<UObject*>(STR("PhysicsAsset")); o && *o) pa = *o;
        shapePA[meshName] = pa ? pa->GetName() : StringType(STR("NONE"));
        if (!pa)
        {   // no asset (yet: an override can be set a frame later): not cached, so the next setup reads again
            shapeCache.erase(meshName);
            Output::send<LogLevel::Verbose>(STR("[SBCollide] shapes {}: no physics asset (read again at the next setup)\n"), meshName);
            return none;
        }
        auto S = [](const TCHAR* n) { return UObjectGlobals::StaticFindObject<UScriptStruct*>(nullptr, nullptr, n); };
        UScriptStruct *agg = S(STR("/Script/Engine.KAggregateGeom")), *sph = S(STR("/Script/Engine.KSphereElem")), *cap = S(STR("/Script/Engine.KSphylElem")),
                      *tap = S(STR("/Script/Engine.KTaperedCapsuleElem")), *box = S(STR("/Script/Engine.KBoxElem"));
        auto bs = pa ? pa->GetValuePtrByPropertyNameInChain<Arr>(STR("SkeletalBodySetups")) : nullptr;
        int nSph = 0, nCap = 0, nBox = 0; StringType list;
        for (int i = 0; agg && sph && cap && box && bs && bs->d && i < bs->n && i < 1024; ++i)
        {
            UObject* b = reinterpret_cast<UObject**>(bs->d)[i]; if (!b) continue;
            auto bn = b->GetValuePtrByPropertyNameInChain<FName>(STR("BoneName")); auto g = b->GetValuePtrByPropertyNameInChain<uint8_t>(STR("AggGeom"));
            if (!bn || !g) continue;
            StringType bone = bn->ToString();
            auto each = [&](const TCHAR* list_, UScriptStruct* st, auto fn) {
                int32_t lo = offsetOf(agg, list_); if (lo < 0 || !st) return;
                Arr a; std::memcpy(&a, g + lo, sizeof a); int32_t stride = st->GetStructureSize();
                for (int k = 0; a.d && k < a.n && k < 64; ++k) fn(a.d + size_t(k) * stride);
            };
            auto f = [](uint8_t* e, UScriptStruct* st, const TCHAR* n) -> float* { int32_t o = offsetOf(st, n); return o >= 0 ? reinterpret_cast<float*>(e + o) : nullptr; };
            each(STR("SphereElems"), sph, [&](uint8_t* e) {
                float *c = f(e, sph, STR("Center")), *r = f(e, sph, STR("Radius")); if (!c || !r) return;
                out.push_back({bone, 1, {c[0], c[1], c[2]}, {0, 0, 0, 1}, *r, 0, {0, 0, 0}}); ++nSph;
                list += std::format(STR("{} sphere r{:.1f}  "), bone, *r); });
            each(STR("SphylElems"), cap, [&](uint8_t* e) {
                float *c = f(e, cap, STR("Center")), *ro = f(e, cap, STR("Rotation")), *r = f(e, cap, STR("Radius")), *l = f(e, cap, STR("Length")); if (!c || !ro || !r || !l) return;
                out.push_back({bone, 0, {c[0], c[1], c[2]}, rotatorQ(ro), *r, *l * 0.5f, {0, 0, 0}}); ++nCap;
                list += std::format(STR("{} capsule r{:.1f} l{:.1f}  "), bone, *r, *l); });
            each(STR("TaperedCapsuleElems"), tap, [&](uint8_t* e) {
                float *c = f(e, tap, STR("Center")), *ro = f(e, tap, STR("Rotation")), *r0 = f(e, tap, STR("Radius0")), *r1 = f(e, tap, STR("Radius1")), *l = f(e, tap, STR("Length"));
                if (!c || !ro || !r0 || !r1 || !l) return;
                out.push_back({bone, 0, {c[0], c[1], c[2]}, rotatorQ(ro), std::max(*r0, *r1), *l * 0.5f, {0, 0, 0}}); ++nCap;
                list += std::format(STR("{} tapered r{:.1f}/{:.1f} l{:.1f}  "), bone, *r0, *r1, *l); });
            each(STR("BoxElems"), box, [&](uint8_t* e) {
                float *c = f(e, box, STR("Center")), *ro = f(e, box, STR("Rotation")), *x = f(e, box, STR("X")), *y = f(e, box, STR("Y")), *z = f(e, box, STR("Z"));
                if (!c || !ro || !x || !y || !z) return;
                out.push_back({bone, 2, {c[0], c[1], c[2]}, rotatorQ(ro), 0, 0, {*x * 0.5f, *y * 0.5f, *z * 0.5f}}); ++nBox;
                list += std::format(STR("{} box {:.0f}x{:.0f}x{:.0f}  "), bone, *x, *y, *z); });
        }
        Output::send<LogLevel::Verbose>(STR("[SBCollide] shapes {}: physics asset {} | {} bodies: {} capsules {} spheres {} boxes | {}\n"), meshName,
                                        pa ? pa->GetName() : STR("NONE"), bs ? bs->n : 0, nCap, nSph, nBox, list.empty() ? STR("-") : list);
        // dump for the offline tuner (tune/ reads shapes/*.json)
        std::wstring dir = cfgPath.substr(0, cfgPath.find_last_of(L"\\/")) + L"\\shapes";
        if (cfg.log) CreateDirectoryW(dir.c_str(), nullptr);   // dev aid (tune/ reads them): users with log = 0 get no files
        if (std::wofstream o; cfg.log && (o.open(dir + L"\\" + meshName + L".json"), o))
        {
            o << L"[";
            for (size_t i = 0; i < out.size(); ++i)
            {
                auto& s = out[i];
                o << (i ? L",\n" : L"\n") << std::format(L"{{\"bone\":\"{}\",\"type\":{},\"c\":[{},{},{}],\"q\":[{},{},{},{}],\"r\":{},\"half\":{},\"ext\":[{},{},{}]}}",
                    s.bone, s.type, s.c.x, s.c.y, s.c.z, s.q.x, s.q.y, s.q.z, s.q.w, s.r, s.half, s.ext.x, s.ext.y, s.ext.z);
            }
            o << L"\n]\n";
        }
        return out;
    }
    // ---- participants (v0.26): every actor near Eve with a body physics asset, whatever it is (partner, NPC, creature).
    // It collides as its physics-asset shapes (+shape_pad_cm). A biped whose pose buffers we can read also moves: its own
    // copy of the solver, the correction split evenly between everyone who moves. Humanoids also press Eve's soft areas.
    struct Part
    {
        Weak comp; StringType mesh; const TCHAR* failWhy = STR("setup failed"); int nBones = 0; std::vector<StringType> names; std::vector<int> parent; std::map<StringType, int> idx;
        std::vector<char> colOk;                                     // per partnerCols entry: this participant has its bone(s) (set at setup)
        int iSpine2 = -1, iPelvis = -1; std::vector<ShapeDef> shapes, hands; std::vector<FName> shapeFN, handFN; bool movable = false; SepSolver solver;
        Xf c2w{}; Xf *edit = nullptr, *edit2 = nullptr; std::vector<Xf> anim, saved2; ChildCache kids; bool posed = false; Press press;
        UObject *skm = nullptr, *animInst = nullptr;                 // what it was set up with: a swap means set it up again
        int bidx(const StringType& n) const { auto it = idx.find(n); return it == idx.end() ? -1 : it->second; }
    };
    struct Rejected { Weak w; UObject* skm; bool retry = false; int tries = 0; std::chrono::steady_clock::time_point at{}; };                   // retried only when its mesh changes (hair / outfit parts never pass)
    std::vector<Part> parts; std::vector<Rejected> rejected; std::vector<ShapeDef> eveShapes, eveHands; ChildCache eveKids; int iPelvisEve = -1;

    std::vector<ShapeDef> toDefs(const std::vector<BodyShape>& in)
    {
        std::vector<ShapeDef> out;
        for (auto& b : in) { ShapeDef d; d.bone = b.bone; d.type = b.type; d.c = b.c; d.q = b.q; d.r = b.r; d.half = b.half; d.ext = b.ext; out.push_back(d); }
        return out;
    }
    Xf* partBuf(Part& p, int k)
    {
        if (csPair < 0 || !p.comp.ok()) return nullptr;
        Arr a; std::memcpy(&a, reinterpret_cast<uint8_t*>(p.comp.p) + csPair + 16 * k, sizeof a);
        return a.n == p.nBones && a.d ? reinterpret_cast<Xf*>(a.d) : nullptr;
    }
    // v0.47 per-participant shape quality. Per body bone: how long is the bone-to-child segment on THIS skeleton vs on Eve's
    // (live component-space bone queries, rotation-invariant), clamped (pm::seg_ratio). proxy = false: the shapes are Eve's asset
    // (Adam is spawned wearing it), each stretched along its bone by the ratio. proxy = true: no physics asset (creature): the
    // shapes ARE Eve's, every one scaled by its bone's ratio (length, girth, offset). Never throws, never touches a bone the
    // participant (or Eve) lacks; any problem leaves the shapes as read.
    void fitShapes(UObject* c, Part& p, bool proxy)
    {
        try
        {
            auto eveHas = [&](const wchar_t* n) { return std::find(boneNames.begin(), boneNames.end(), std::wstring(n)) != boneNames.end(); };
            std::map<std::wstring, std::pair<float, V3>> seg; std::wstring note; float sum = 0; int cnt = 0;
            int tn = 0; const pm::Seg* tab = pm::seg_table(tn);
            for (int i = 0; i < tn; ++i)
            {
                if (p.bidx(tab[i].bone) < 0 || p.bidx(tab[i].child) < 0 || !eveHas(tab[i].bone) || !eveHas(tab[i].child)) continue;
                Q4 qb, qc, qeb, qec; V3 tb, tc, teb, tec;
                xf(c, FName(tab[i].bone, FNAME_Add), qb, tb, 2); xf(c, FName(tab[i].child, FNAME_Add), qc, tc, 2);
                xf(mesh.p, FName(tab[i].bone, FNAME_Add), qeb, teb, 2); xf(mesh.p, FName(tab[i].child, FNAME_Add), qec, tec, 2);
                float his = len(tc - tb), eve = len(tec - teb), s = pm::seg_ratio(his, eve, 0.7f, proxy ? 4.0f : 2.0f);
                if (!std::isfinite(his) || !(his > 1.0f) || !std::isfinite(eve) || !(eve > 1.0f)) continue;   // not measurable: not counted
                V3 u = rot(qconj(qb), tc - tb) * (1.0f / his);
                seg[tab[i].bone] = {s, u}; sum += s; ++cnt;
                note += std::format(L"{} {:.2f}{}  ", std::wstring(tab[i].bone).substr(7), his / std::max(eve, 1e-3f), s != his / std::max(eve, 1e-3f) ? L" (clamped)" : L"");
            }
            if (cnt < 4)
            {
                if (proxy) p.failWhy = STR("setup failed: creature proxy needs 4 measurable bone ratios");
                Output::send<LogLevel::Verbose>(STR("[SBCollide] shape fit {}: only {} of 4 needed bone ratios measurable{}\n"), p.mesh, cnt, proxy ? STR(", no proxy shapes") : STR(", shapes left as read"));
                return;
            }
            float avg = sum / cnt; int touched = 0;
            if (proxy && eveShapes.empty())
            {   // Eve's asset may not have been there when her shapes were read (readShapes does not cache "no asset"): read again
                eveShapes = toDefs(readShapes(mesh.p)); eveHands = handShapes(eveShapes, boneNames); bindShapes(eveShapes, boneNames);
            }
            if (proxy && eveShapes.empty())
            {
                p.failWhy = STR("setup failed: creature proxy needs Eve's shapes (none read)");
                Output::send<LogLevel::Verbose>(STR("[SBCollide] shape fit {}: Eve's shapes are not available, no proxy shapes\n"), p.mesh); return;
            }
            if (proxy)
            {
                std::vector<ShapeDef> built;                          // assigned only when complete
                for (auto d : eveShapes)
                {
                    if (d.bone.rfind(L"Bip001-", 0) != 0 || p.bidx(d.bone) < 0) continue;
                    auto it = seg.find(d.bone); pm::scale_iso(d.c, d.r, d.half, d.ext, it != seg.end() ? it->second.first : avg);
                    built.push_back(d); ++touched;
                }
                p.shapes.swap(built);
            }
            else for (auto& d : p.shapes)
            {
                auto it = seg.find(d.bone); if (it == seg.end() || d.type == 2) continue;
                V3 ax = d.type == 0 ? rot(d.q, V3{0, 0, 1}) : V3{0, 0, 0};
                pm::stretch_along(d.c, d.half, ax, it->second.second, it->second.first); ++touched;
            }
            Output::send<LogLevel::Verbose>(STR("[SBCollide] shape fit {}: {} (physics asset {}), {} of {} shapes {}, avg ratio {:.2f} | {}\n"), p.mesh,
                                            proxy ? STR("creature proxy from Eve's shapes") : STR("Eve's asset stretched to this skeleton"), shapePA[p.mesh], touched,
                                            p.shapes.size(), proxy ? STR("built") : STR("adjusted"), avg, note);
        }
        catch (const std::exception& e) { Output::send<LogLevel::Verbose>(STR("[SBCollide] WARN shape fit {}: exception {}\n"), p.mesh, obs::widen(e.what())); }
        catch (...) { Output::send<LogLevel::Verbose>(STR("[SBCollide] WARN shape fit {}: unknown exception\n"), p.mesh); }
    }
    bool setupPart(UObject* c, Part& p)
    {
        p.comp.set(c);
        auto sk = c->GetValuePtrByPropertyNameInChain<UObject*>(STR("SkeletalMesh")); p.mesh = sk && *sk ? (*sk)->GetName() : STR("?");
        p.skm = sk ? *sk : nullptr; auto ai0 = c->GetValuePtrByPropertyNameInChain<UObject*>(STR("AnimScriptInstance")); p.animInst = ai0 ? *ai0 : nullptr;
        p.nBones = fnNumBones ? call<int32_t>(c, fnNumBones) : 0;
        if (p.nBones <= 0 || p.nBones > 20000 || !fnBoneName || !fnParentBone) { p.failWhy = STR("setup failed: no bones"); return false; }
        p.names.assign(p.nBones, StringType{}); p.parent.assign(p.nBones, -1); p.idx.clear();
        std::vector<FName> fn(p.nBones);
        for (int i = 0; i < p.nBones; ++i) { fn[i] = call<FName>(c, fnBoneName, STR("BoneIndex"), &i, sizeof i); p.names[i] = fn[i].ToString(); p.idx[p.names[i]] = i; }
        for (int i = 0; i < p.nBones; ++i) { int pi = p.bidx(call<FName>(c, fnParentBone, STR("BoneName"), &fn[i], sizeof(FName)).ToString()); if (pi >= 0 && pi != i) p.parent[i] = pi; }
        p.iSpine2 = p.bidx(STR("Bip001-Spine2")); p.iPelvis = p.bidx(STR("Bip001-Pelvis"));
        p.shapes = toDefs(readShapes(c));
        const pm::Profile prof = pm::profile_for(p.mesh, cfg.creature_profile);
        {   // v0.47: shapes sized to THIS skeleton (Adam: Eve's asset stretched; creature without an asset: Eve's shapes scaled)
            const StringType &pa = shapePA[p.mesh], &evePa = shapePA[meshOf(mesh.p)];
            int usable = 0; for (auto& d : p.shapes) usable += hardBone(d.bone) && p.bidx(d.bone) >= 0;   // the same count setup uses below (hard)
            bool proxy = prof.proxyShapes && usable < 5;
            bool fit = cfg.shape_fit && !pa.empty() && pa != STR("NONE") && pa == evePa && p.mesh != meshOf(mesh.p);
            if (proxy || fit) fitShapes(c, p, proxy);
            else if (!prof.proxyShapes && p.mesh != meshOf(mesh.p) && logged.insert(STR("fitskip:") + p.mesh).second)
                Output::send<LogLevel::Verbose>(STR("[SBCollide] shape fit {}: skipped (shape_fit {}, physics asset '{}' vs Eve's '{}'): shapes used as read\n"), p.mesh, cfg.shape_fit, pa, evePa);
        }
        p.hands = handShapes(p.shapes, p.names); bindShapes(p.shapes, p.names);
        p.handFN.clear(); for (auto& d : p.hands) p.handFN.push_back(FName(d.bone.c_str(), FNAME_Add));
        p.shapeFN.clear(); int hard = 0;
        for (auto& d : p.shapes) { p.shapeFN.push_back(FName(d.bone.c_str(), FNAME_Add)); hard += d.bi >= 0; }
        p.colOk.clear(); int colMissing = 0;
        for (auto& cl : partnerCols) { bool ok = p.bidx(cl.a) >= 0 && (!cl.b || p.bidx(cl.b) >= 0); p.colOk.push_back(ok); colMissing += !ok; }
        if (colMissing) Output::send<LogLevel::Verbose>(STR("[SBCollide] participant {}: {} of {} press colliders skipped (bones missing)\n"), p.mesh, colMissing, partnerCols.size());
        p.solver.bind(p.names, p.parent); p.solver.bindSoft(p.shapes);
        p.movable = prof.poseEdit && p.solver.chains[0].ri >= 0 && p.iSpine2 >= 0 && csPair >= 0 && c->GetClassPrivate() == mesh.p->GetClassPrivate();
        if (hard < 5) { if (!std::wcsstr(p.failWhy, STR("proxy"))) p.failWhy = STR("setup failed: fewer than 5 body shapes"); return false; }
        if (!prof.poseEdit || !prof.softPress) Output::send<LogLevel::Verbose>(STR("[SBCollide] participant {} profile {}: no pose edit, {}\n"), p.mesh, prof.name, prof.softPress ? STR("soft press on") : STR("no soft press"));
        Output::send<LogLevel::Verbose>(STR("[SBCollide] participant: {} of {} ({} bones, {} body shapes, {})\n"), p.mesh, c->GetOuterPrivate() ? c->GetOuterPrivate()->GetName() : StringType(STR("?")), p.nBones, hard,
                                        p.movable ? STR("collides and moves") : STR("collides only"));
        probeSprings(c, p.mesh);
        if (UObject* ai = prof.softPress ? pickInstance(c) : nullptr)
        {   // a spring-driven soft press like Eve's (jiggles and settles); else the pose-edit press (stepSoft) is used
            p.press.comp.set(c); p.press.inst.set(ai); p.press.softs = softDefs; mapNodes(p.press, ai);
            Output::send<LogLevel::Verbose>(STR("[SBCollide] participant {} soft press: {}\n"), p.mesh, p.press.mapped ? STR("springs") : STR("pose edit"));
        }
        return true;
    }
    // scouting for an agnostic soft press: does this participant's anim graph (main + linked instances) carry SpringBone
    // nodes on its soft bones (breasts, butt, thighs) like Eve's does?
    void probeSprings(UObject* comp, const StringType& meshName)
    {
        if (offSpring < 0) return;
        std::vector<UObject*> insts;
        if (auto a = comp->GetValuePtrByPropertyNameInChain<UObject*>(STR("AnimScriptInstance")); a && *a) insts.push_back(*a);
        if (auto l = comp->GetValuePtrByPropertyNameInChain<Arr>(STR("LinkedInstances")); l && l->d && l->n > 0 && l->n < 64)
            for (int i = 0; i < l->n; ++i) if (auto o = reinterpret_cast<UObject**>(l->d)[i]) insts.push_back(o);
        StringType out;
        for (UObject* ai : insts)
        {
            StringType bones; int n = 0;
            for (FProperty* fp : ai->GetClassPrivate()->ForEachPropertyInChain())
            {
                if (fp->GetName().find(STR("SpringBone")) == StringType::npos) continue;
                FName bone; std::memcpy(&bone, reinterpret_cast<uint8_t*>(ai) + fp->GetOffset_Internal() + offSpring, sizeof(FName));
                StringType bn = bone.ToString(); if (bn.empty() || bn == STR("None")) continue;
                ++n; bones += bn + STR(" ");
            }
            out += std::format(STR("{}: {} springs [{}]  "), ai->GetClassPrivate()->GetName(), n, bones);
        }
        Output::send<LogLevel::Verbose>(STR("[SBCollide] participant {} anim graphs: {}\n"), meshName, out.empty() ? StringType(STR("none")) : out);
    }
    void findPartners()
    {
        if (!fnCompLoc || !mesh.ok() || !eve.ok() || !skmCls || !fnAllActors || offRoot < 0 || offKids < 0 || offRel < 0 || offParent < 0 || aaOut < 0) { partners.clear(); return; }
        V3 me = compLoc(mesh.p);
        // ATOOL keeps every earlier scene's partner alive, hidden, at the same spot (v0.33 log: 26 live Adams): only actors
        // the renderer drew lately take part. AActor::WasRecentlyRendered (LastRenderTime is not reflected in this build,
        // v0.34). Sanity: Eve herself must read as rendered, else the call is not trusted and the filter stays off.
        float tol = 0.5f; UFunction* fnSeen = eve.p->GetFunctionByNameInChain(STR("WasRecentlyRendered"));
        bool filter = fnSeen && call<bool>(eve.p, fnSeen, STR("Tolerance"), &tol, sizeof tol);
        static int told = -1;
        if (told != (int)filter) { told = filter; Output::send<LogLevel::Verbose>(STR("[SBCollide] hidden-partner filter: {}\n"), filter ? STR("on") : fnSeen ? STR("OFF (Eve not rendered: keeping the last partner set)") : STR("OFF (no WasRecentlyRendered)")); }
        if (fnSeen && !filter) return;   // Eve off screen: hidden and shown partners look alike, so keep the last set (else every ghost joins)
        if (scan.phase) { scan.again = true; return; }   // a sliced scan is still running: go again when it ends (the scene changed meanwhile)
        // v0.47: one call gives the actor list; the walk over it is sliced over the next frames (scanSlice), then applyScan()
        scan = Scan{}; scan.me = me; ++cnt.scans;   // phase stays 0 until the list is filled: a fault in the call below leaves no half scan
        {   alignas(16) uint8_t prm[64]{};
            *reinterpret_cast<UObject**>(prm + aaWorld) = eve.p; *reinterpret_cast<UClass**>(prm + aaCls) = actorCls;
            gsCDO->ProcessEvent(fnAllActors, prm); ++cnt.peOther;
            auto& out = *reinterpret_cast<PArr*>(prm + aaOut);
            if (out.d)
            {   // weak now: the slices run on later frames and a GC in between may free an actor
                scan.actors.resize(std::max(out.n, 0)); for (int i = 0; i < out.n; ++i) scan.actors[i].set(out.d[i]);
                FMemory::Free(out.d);   // the engine allocated it
                scan.phase = scan.actors.empty() ? 0 : 1;
            }
        }
    }
    void walkTree(UObject* sc, int depth)   // the actor's attachment tree (memory reads only)
    {
        if (sc->IsA(skmCls)) { Weak w; w.set(sc); scan.comps.push_back(w); }
        auto& kids = *reinterpret_cast<PArr*>(reinterpret_cast<uint8_t*>(sc) + offKids);
        for (int i = 0; depth < 8 && kids.d && kids.n > 0 && kids.n <= 256 && i < kids.n; ++i) if (kids.d[i]) walkTree(kids.d[i], depth + 1);
    }
    // v0.47: the partner scan, sliced. Phase 1 walks every actor's attachment tree, phase 2 measures each skeletal component's
    // distance to Eve (one K2_GetComponentLocation each; her own parts are skipped first), then applyScan() sets participants up.
    // At most SCAN_SLICE_MS per frame; a slice is skipped (counted, logged) while the last frame cost more than FRAME_BUDGET_MS,
    // but never more than 7 frames in a row (the 8th runs). The budget compares the previous frame WITHOUT its scan time.
    // The position moves past an actor / component BEFORE it is touched, so one that faults is not retried every frame.
    // SMP/CBPC precedent: fixed per-frame budget, work independent of level size.
    void scanSlice()
    {
        if (!scan.phase) return;
        if (!eve.ok() || !mesh.ok() || !skmCls || offKids < 0 || offRoot < 0)
        {
            Output::send<LogLevel::Verbose>(STR("[SBCollide] scan abandoned in phase {} at {}/{} (Eve or her mesh is gone)\n"), scan.phase, scan.phase == 1 ? scan.pos : scan.dpos, scan.phase == 1 ? scan.actors.size() : scan.comps.size());
            scan.phase = 0; return;
        }
        if (lastFrameMs > FRAME_BUDGET_MS && ++scan.starved < 8) { ++cnt.skipped; return; }
        scan.starved = 0;
        Timed ts{scanMs}; Timed tw{scan.ms};
        auto t0 = now();
        auto over = [&] { return std::chrono::duration<double, std::milli>(now() - t0).count() > SCAN_SLICE_MS; };
        if (scan.phase == 1)
        {
            for (int n = 0; scan.pos < scan.actors.size();)
            {
                if ((++n & 63) == 0 && over()) return;
                Weak& w = scan.actors[scan.pos++]; if (!w.ok()) continue;
                ++cnt.actors; ++scan.live;
                if (UObject* root = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(w.p) + offRoot)) walkTree(root, 0);   // Eve too: PEFA attaches a partner's body mesh to hers
            }
            std::sort(scan.comps.begin(), scan.comps.end(), [](const Weak& a, const Weak& b) { return a.p < b.p; });
            scan.comps.erase(std::unique(scan.comps.begin(), scan.comps.end(), [](const Weak& a, const Weak& b) { return a.p == b.p; }), scan.comps.end());
            scan.nSkel = (int)scan.comps.size(); cnt.skel += scan.nSkel; scan.phase = 2;
        }
        for (int n = 0; scan.dpos < scan.comps.size();)
        {
            if ((++n & 7) == 0 && over()) return;
            Weak& c = scan.comps[scan.dpos++]; if (!c.ok() || c.p->GetOuterPrivate() == eve.p) continue;   // her own parts never take part
            if (len(compLoc(c.p) - scan.me) <= cfg.participant_cm) scan.near_.push_back(c);
        }
        lastSliceMs = std::chrono::duration<double, std::milli>(now() - t0).count();   // this slice so far (tw adds it to scan.ms on exit)
        applyScan();
    }
    // a change in Eve's attach-children count (PEFA / ATOOL attach the partner's body to her mesh at scene start) starts a scan at
    // once instead of waiting for the 2 s timer; at most every 250 ms. Three int reads, no call.
    void attachTrigger()
    {
        if (!eve.ok() || !mesh.ok() || offKids < 0 || offRoot < 0) return;
        int sig = reinterpret_cast<PArr*>(reinterpret_cast<uint8_t*>(mesh.p) + offKids)->n;
        if (UObject* r = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(eve.p) + offRoot)) sig += 1024 * reinterpret_cast<PArr*>(reinterpret_cast<uint8_t*>(r) + offKids)->n;
        if (sig == lastAttachSig) return;
        if (lastAttachSig < 0) { lastAttachSig = sig; return; }
        if (now() - lastTrigger < std::chrono::milliseconds(250)) return;   // keep the old signature: it fires again once the gap has passed
        Output::send<LogLevel::Verbose>(STR("[SBCollide] attach tree of Eve changed ({} -> {}): partner scan now\n"), lastAttachSig, sig);
        lastAttachSig = sig; lastTrigger = now(); lastFind = {}; ++cnt.triggers; retryLeft = 4;   // retries: see applyScan (the body may not be drawn yet)
    }
    void applyScan()
    {
        scan.phase = 0;
        if (scan.again) { scan.again = false; lastFind = {}; }
        if (!eve.ok() || !mesh.ok()) return;
        const auto& actors = scan.actors; int nSkel = scan.nSkel;
        // Eve must still read as rendered (as at scan start), else keep the last set
        float tol = TOL_NEW; UFunction* fnSeen = eve.p->GetFunctionByNameInChain(STR("WasRecentlyRendered"));
        bool filter = fnSeen && call<bool>(eve.p, fnSeen, STR("Tolerance"), &tol, sizeof tol);
        if (fnSeen && !filter)
        {
            if (!dropLogged) { dropLogged = true; Output::send<LogLevel::Verbose>(STR("[SBCollide] scan result dropped: Eve not rendered at the end of the scan ({} actors); keeping the last partner set (further drops not logged until one applies)\n"), scan.live); }
            return;
        }
        dropLogged = false;   // a scan applied: the next drop is logged again
        partners.clear();
        std::vector<UObject*> comps; for (auto& w : scan.near_) if (w.ok()) comps.push_back(w.p);
        cnt.near_ += comps.size();
        scanStat.actors = scan.live; scanStat.skel = nSkel; scanStat.within = (int)comps.size(); scanStat.rejected = (int)rejected.size();
        scanStat.ms = scan.ms + lastSliceMs; scanStat.at = obs::nowS();   // ms = walk + distance work over all slices (setup of new participants excluded)
        {   StringType msg = std::format(STR("scan: {} actors, {} skeletal meshes, {} within {} cm, {} rejected ({:.2f} ms of slices)"), actors.size(), nSkel, comps.size(), cfg.participant_cm, rejected.size(), scanStat.ms);
            StringType key = std::format(STR("{} {} {} {}"), actors.size(), nSkel, comps.size(), rejected.size());   // log on change only (the ms vary every time)
            if (key != lastScanMsg) { lastScanMsg = key; Output::send<LogLevel::Verbose>(STR("[SBCollide] {}\n"), msg); }
        }
        bool notDrawn = false;   // a candidate failed only the rendered filter: after an attach trigger look again in 300 ms (up to 4 times)
        std::vector<Part> next; next.reserve(comps.size());   // no reallocation: Parts are moved once, never copied
        std::erase_if(rejected, [](Rejected& r) { return !r.w.ok(); });
        auto why = [&](UObject* c, const TCHAR* r) {
            if (!cfg.log) return;
            auto sk = c->GetValuePtrByPropertyNameInChain<UObject*>(STR("SkeletalMesh"));
            StringType m = sk && *sk ? (*sk)->GetName() : StringType(STR("?")), o = c->GetOuterPrivate() ? c->GetOuterPrivate()->GetName() : StringType(STR("?"));
            if (logged.insert(std::format(STR("why:{}:{}:{}"), (void*)c, m, r)).second)
                Output::send<LogLevel::Verbose>(STR("[SBCollide] skip {} of {} ({}): {}\n"), m, o, c->GetClassPrivate()->GetName(), r);
        };
        for (UObject* c : comps)
        {
            if (!c || c->GetOuterPrivate() == eve.p) continue;
            {   // FindAllOf also returns components of actors a scene already destroyed (pending kill): they were re-set up
                // every scan and piled up as ghost participants (v0.32 log: 9 Adams after a few scene changes)
                Weak wc, wo; wc.set(c); wo.set(c->GetOuterPrivate()); if (!wc.ok() || !wo.ok()) { why(c, STR("dead")); continue; }
            }
            if (filter)
            {   // a participant already set up gets a longer window: a partner off camera for >0.5 s no longer drops out (v0.47)
                bool known = std::any_of(parts.begin(), parts.end(), [&](Part& p) { return p.comp.p == c && p.comp.ok(); });
                float tolC = known && now() - lastTrigger > std::chrono::seconds(3) ? TOL_KNOWN : tol;   // not around a scene change: a hidden old partner must not linger into the next scene
                UObject* o = c->GetOuterPrivate(); UFunction* f = o->GetFunctionByNameInChain(STR("WasRecentlyRendered"));
                if (f && !call<bool>(o, f, STR("Tolerance"), &tolC, sizeof tolC)) { why(c, STR("not rendered")); notDrawn = true; continue; }
            }
            auto skNow = c->GetValuePtrByPropertyNameInChain<UObject*>(STR("SkeletalMesh")); UObject* skm = skNow ? *skNow : nullptr;
            int prevTries = 0;
            if (auto rj = std::find_if(rejected.begin(), rejected.end(), [&](Rejected& r) { return r.w.p == c; }); rj != rejected.end())
            {   // a failed setup is retried once its mesh changes (e.g. not assigned yet on the first scan)
                if (rj->skm == skm)
                {   // v0.47: creature-proxy failures (measurements not ready right after a spawn) also retry after 5 s, 3 times at most
                    if (!(rj->retry && rj->tries < 3 && now() - rj->at > std::chrono::seconds(5))) { why(c, STR("setup failed before, same mesh")); continue; }
                    prevTries = rj->tries + 1;
                    Output::send<LogLevel::Verbose>(STR("[SBCollide] retrying setup of creature-proxy candidate {} of {} (try {} of 3)\n"), skm ? skm->GetName() : StringType(STR("?")), c->GetOuterPrivate() ? c->GetOuterPrivate()->GetName() : StringType(STR("?")), prevTries);
                }
                rejected.erase(rj);
            }
            auto it = std::find_if(parts.begin(), parts.end(), [&](Part& p) { return p.comp.p == c && p.comp.ok(); });
            if (it != parts.end())
            {   // mesh or anim graph swapped since setup (ATOOL dresses an Eve clone as Adam): bones, shapes and springs are stale
                auto ai = c->GetValuePtrByPropertyNameInChain<UObject*>(STR("AnimScriptInstance"));
                bool stale = skm != it->skm || (ai ? *ai : nullptr) != it->animInst || (it->press.inst.p && !it->press.inst.ok());   // last: a linked graph died
                if (stale) { restoreAll(it->press); it = parts.end(); }
            }
            if (it != parts.end()) next.push_back(std::move(*it));
            else { Part p; if (!setupPart(c, p)) { why(c, p.failWhy); Rejected r; r.w.set(c); r.skm = skm; r.tries = prevTries; r.at = now(); r.retry = std::wcsstr(p.failWhy, STR("proxy")) != nullptr; rejected.push_back(r); continue; } next.push_back(std::move(p)); }
            if (next.back().iPelvis >= 0) partners.push_back(next.back().comp);   // humanoids also press Eve's soft areas
        }
        // nobody set up yet (hidden old partners fail the filter forever, so no retries once one passed)
        if (notDrawn && retryLeft > 0 && next.empty()) { --retryLeft; lastFind = now() - std::chrono::milliseconds(1700); }
        for (auto& old : parts) restoreAll(old.press);   // left the scene: give its springs back (moved-from ones are empty)
        parts = std::move(next);
    }

    static bool partnerMesh(UObject* comp)
    {   // Adam / Tachy body (scene mods spawn Adam as another CH_P_EVE_01_Blueprint_C wearing his mesh)
        auto skm = comp ? comp->GetValuePtrByPropertyNameInChain<UObject*>(STR("SkeletalMesh")) : nullptr;
        if (!skm || !*skm) return false;
        StringType low = (*skm)->GetName();
        std::transform(low.begin(), low.end(), low.begin(), ::towlower);
        return low.find(STR("adam")) != StringType::npos || low.find(STR("tachy")) != StringType::npos;
    }

    UObject* pickEve()
    {   // the player-controlled CH_P_EVE_01_Blueprint_C; else the first one not wearing a partner mesh
        if (eve.ok())
        {   // still alive and still the player's: no global scan (a level change kills her, then we search again)
            auto c = eve.p->GetValuePtrByPropertyNameInChain<UObject*>(STR("Controller"));
            if (c && *c && (*c)->GetClassPrivate()->GetName().find(STR("PlayerController")) != StringType::npos) return eve.p;
        }
        // v0.47: FindAllOf walks every UObject: while no Eve exists (main menu) search about every 6 s, not every 2 s
        if (emptySearches >= 3 && now() - lastEveSearch < std::chrono::seconds(5)) return eve.ok() ? eve.p : nullptr;   // 3 empty searches in a row (main menu) -> about every 6 s (5 s gate, 2 s find timer)
        lastEveSearch = now();
        std::vector<UObject*> all; UObjectGlobals::FindAllOf(STR("CH_P_EVE_01_Blueprint_C"), all);
        UObject* fallback = nullptr;
        for (UObject* a : all)
        {
            if (!a) continue;
            { Weak w; w.set(a); if (!w.ok()) continue; }            // a dead Eve after a level change still holds the controller
            auto m = a->GetValuePtrByPropertyNameInChain<UObject*>(STR("Mesh"));
            if (!m || !*m || partnerMesh(*m)) continue;
            auto c = a->GetValuePtrByPropertyNameInChain<UObject*>(STR("Controller"));
            if (c && *c && (*c)->GetClassPrivate()->GetName().find(STR("PlayerController")) != StringType::npos) { emptySearches = 0; return a; }
            if (!fallback) fallback = a;
        }
        emptySearches = fallback ? 0 : emptySearches + 1;
        return fallback;
    }

    // v0.47: the SpringBone property offsets per anim-instance class, found once (the old loop converted every property name of the
    // whole AnimBP class to a string, for every instance, every 2 s)
    struct SpringOffs { Weak cls; int32_t size = 0; std::vector<int32_t> offs; };
    std::vector<SpringOffs> springOffsCache;
    const std::vector<int32_t>& springOffsOf(UClass* cls)
    {
        for (auto& e : springOffsCache) if (e.cls.p == cls && e.cls.ok() && e.size == cls->GetPropertiesSize()) return e.offs;
        std::erase_if(springOffsCache, [](SpringOffs& e) { return !e.cls.ok(); });
        SpringOffs e; e.cls.set(cls); e.size = cls->GetPropertiesSize();
        for (FProperty* p : cls->ForEachPropertyInChain()) if (p->GetName().find(STR("SpringBone")) != StringType::npos) e.offs.push_back(p->GetOffset_Internal());
        springOffsCache.push_back(std::move(e)); return springOffsCache.back().offs;
    }
    int liveSprings(UObject* ai)
    {   // SpringBone nodes whose simulated BoneLocation is non-zero = this instance is the one being evaluated
        int n = 0;
        for (int32_t o : springOffsOf(ai->GetClassPrivate()))
        {
            V3 v; std::memcpy(&v, reinterpret_cast<uint8_t*>(ai) + o + offErr + 4, sizeof v);
            n += len(v) > 1e-3f && std::isfinite(v.x);
        }
        return n;
    }

    UObject* pickInstance(UObject* comp)
    {   // main AnimInstance or one of its linked instances (scene blueprints run Eve's graph as a LinkedAnimGraph)
        struct Arr { UObject** d; int32_t n, m; };
        std::vector<UObject*> cands;
        if (auto a = comp->GetValuePtrByPropertyNameInChain<UObject*>(STR("AnimScriptInstance")); a && *a) cands.push_back(*a);
        if (auto l = comp->GetValuePtrByPropertyNameInChain<Arr>(STR("LinkedInstances")); l && l->d && l->n > 0 && l->n < 64)
            for (int i = 0; i < l->n; ++i) if (l->d[i]) cands.push_back(l->d[i]);
        UObject* best = cands.empty() ? nullptr : cands[0]; int bestN = -1; StringType desc;
        for (UObject* c : cands)
        {
            int n = liveSprings(c); desc += std::format(STR("{}={} "), c->GetClassPrivate()->GetName(), n);
            if (n > bestN) { bestN = n; best = c; }
        }
        if (cfg.log && logged.insert(STR("cands:") + desc).second)
            Output::send<LogLevel::Verbose>(STR("[SBCollide] instances (live springs): {}\n"), desc);
        return best;
    }

    void find()
    {
        lastFind = now();
        UObject* e = pickEve();
        if (e != eve.p)
        {
            restoreAll(ep); for (auto& pt : parts) restoreAll(pt.press); eve.set(e); ep.mapped = false; scan.phase = 0; lastAttachSig = -1;
            if (e && cfg.log) Output::send<LogLevel::Verbose>(STR("[SBCollide] eve: {}\n"), e->GetFullName());
        }
        if (!eve.ok()) return;
        auto m = eve.p->GetValuePtrByPropertyNameInChain<UObject*>(STR("Mesh")); mesh.set(m ? *m : nullptr);
        if (!mesh.ok()) return;
        if (!fnLoc)
        {
            fnLoc = mesh.p->GetFunctionByNameInChain(STR("GetSocketLocation"));
            fnXf = mesh.p->GetFunctionByNameInChain(STR("GetSocketTransform"));
            fnCompLoc = mesh.p->GetFunctionByNameInChain(STR("K2_GetComponentLocation"));
            skmCls = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.SkeletalMeshComponent"));
            actorCls = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.Actor"));
            auto* scCls = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.SceneComponent"));
            offRoot = offsetOf(actorCls, STR("RootComponent"));
            offKids = offsetOf(scCls, STR("AttachChildren")); offRel = offsetOf(scCls, STR("RelativeLocation")); offParent = offsetOf(scCls, STR("AttachParent"));
            gsCDO = UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, STR("/Script/Engine.Default__GameplayStatics"));
            fnAllActors = gsCDO ? gsCDO->GetFunctionByNameInChain(STR("GetAllActorsOfClass")) : nullptr;
            if (fnAllActors) { aaWorld = offsetOf(fnAllActors, STR("WorldContextObject")); aaCls = offsetOf(fnAllActors, STR("ActorClass")); aaOut = offsetOf(fnAllActors, STR("OutActors")); }
            if (aaWorld < 0 || aaCls < 0 || aaOut < 0 || aaOut + 16 > 64) fnAllActors = nullptr;
            if (fnLoc) { locName = offsetOf(fnLoc, STR("InSocketName")); locRet = offsetOf(fnLoc, STR("ReturnValue")); }
            if (fnXf) { xfName = offsetOf(fnXf, STR("InSocketName")); xfSpace = offsetOf(fnXf, STR("TransformSpace")); xfRet = offsetOf(fnXf, STR("ReturnValue")); }
            auto st = UObjectGlobals::StaticFindObject<UScriptStruct*>(nullptr, nullptr, STR("/Script/AnimGraphRuntime.AnimNode_SpringBone"));
            offMax = offsetOf(st, STR("MaxDisplacement")); offErr = offsetOf(st, STR("ErrorResetThresh")); offSpring = offsetOf(st, STR("SpringBone"));
            Output::send<LogLevel::Verbose>(STR("[SBCollide] functions loc {} xf {} comp {} | xf offsets {} {} {} | spring offsets {} {} {} | scan {} {} {}\n"),
                                            fnLoc != nullptr, fnXf != nullptr, fnCompLoc != nullptr, xfName, xfSpace, xfRet, offMax, offErr, offSpring, fnAllActors != nullptr, offRoot, offKids);
        }
        if (!fnLoc || !fnXf || offErr < 0 || locName < 0 || locRet < 0 || xfName < 0 || xfSpace < 0 || xfRet < 0) return;
        auto mi = mesh.p->GetValuePtrByPropertyNameInChain<UObject*>(STR("AnimScriptInstance")); mainInst.set(mi ? *mi : nullptr);
        if (bonesOf.p != mesh.p || !bonesOf.ok() || (fnNumBones && call<int32_t>(mesh.p, fnNumBones) != nBones)) { bonesOf.set(mesh.p); scan.phase = 0; selfIdx.clear(); buildBones(); eveShapes = toDefs(readShapes(mesh.p)); eveHands = handShapes(eveShapes, boneNames); bindShapes(eveShapes, boneNames); for (auto& pt : parts) restoreAll(pt.press); parts.clear(); }
        UObject* ai = pickInstance(mesh.p);
        if (ai != ep.inst.p || !ep.mapped) { restoreAll(ep); ep.comp = mesh; ep.inst.set(ai); if (ai) mapNodes(ep, ai); }
        findPartners();
    }

    // ------------------------------------------------------------------ per frame
    uint8_t* node(Press& P, int32_t off) { return reinterpret_cast<uint8_t*>(P.inst.p) + off; }
    float& maxd(Press& P, int32_t off) { return *reinterpret_cast<float*>(node(P, off) + offMax); }
    float& stiff(Press& P, int32_t off) { return *reinterpret_cast<float*>(node(P, off) + offMax + 4); }
    V3& sloc(Press& P, int32_t off) { return *reinterpret_cast<V3*>(node(P, off) + offErr + 4); }
    V3& svel(Press& P, int32_t off) { return *reinterpret_cast<V3*>(node(P, off) + offErr + 16); }
    // Eve reads her animated (pre-edit) pose; participants are read through bone queries (their buffers hold the anim pose here)
    V3 pLoc(Press& P, FName b, int idx) { return &P == &ep ? animLoc(b, idx) : loc(P.comp.p, b); }
    void pXf(Press& P, FName b, int idx, Q4& q, V3& t) { if (&P == &ep) animXf(b, idx, q, t); else xf(P.comp.p, b, q, t); }

    void restore(Press& P, Soft& s)
    {
        if (s.saved && P.inst.ok() && s.off >= 0) { maxd(P, s.off) = s.sMax; stiff(P, s.off) = s.sStiff; }
        s.saved = false; s.smooth = {0, 0, 0}; s.sp = pm::Spring{};
    }
    void restoreAll(Press& P) { for (auto& s : P.softs) restore(P, s); }

    bool fitFrame(Press& P, Rigid& T)
    {   // fit points: every simulated spring (reference AND soft) vs its output bone; a spring's output bone sits at its
        // (clamped) stored location, so these match exactly in the right frame. Scene blueprints simulate only the softs.
        std::vector<V3> w, st; std::vector<FName> nm;
        auto add = [&](int32_t off, FName b, int idx) {
            V3 v = sloc(P, off); if (len(v) < 1e-3f || !std::isfinite(v.x)) return;     // not simulated
            w.push_back(pLoc(P, b, idx)); st.push_back(v); nm.push_back(b);
        };
        for (auto& r : P.refs) add(r.off, r.bone, r.idx);
        for (auto& sf : P.softs) if (sf.off >= 0) add(sf.off, sf.boneName, sf.boneIdx);
        Rigid t{}; P.fitPts = (int)w.size();
        bool good = fit_robust(w, st, t, FIT_OK_CM) && std::isfinite(t.rms);
        if (good) { P.lastT = t; P.lastFitOk = now(); }
        else if (now() - P.lastDiag > std::chrono::seconds(cfg.log ? 3 : 60))
        {   // why: per point, distance stored-vs-bone as is (world frame?) and after a fit over all points
            P.lastDiag = now(); Rigid a{}; bool fa = fit(w, st, a); StringType d;
            for (size_t i = 0; i < w.size(); ++i)
                d += std::format(STR("{} {:.1f}/{:.1f}  "), nm[i].ToString(), len(st[i] - w[i]), fa ? len(apply(a, w[i]) - st[i]) : -1.0f);
            Output::send<LogLevel::Verbose>(STR("[SBCollide] WARN fit fail (raw/fitted cm): {}\n"), d);
        }
        T = P.lastT;
        return now() - P.lastFitOk < std::chrono::milliseconds(500);
    }

    void gatherColliders(UObject* self, std::vector<std::pair<V3, float>>& out)
    {   // everyone else's body (Eve + humanoid participants) presses `self`; `self`'s own hands press too
        auto add = [&](UObject* comp, std::vector<Collider>& cols) {
            ColCache* e = nullptr; for (auto& k : colCache) if (k.comp == comp && k.cols == &cols) { e = &k; break; }
            if (!e)
            {   // first use this tick: query the bones once (the same spheres serve every other participant's press this tick)
                colCache.push_back({comp, &cols, {}, {}}); e = &colCache.back();
                const Part* pt = nullptr; for (auto& q : parts) if (q.comp.p == comp) { pt = &q; break; }
                for (size_t i = 0; i < cols.size(); ++i)
                {
                    auto& c = cols[i];
                    if (pt && &cols == &partnerCols && pt->colOk.size() == cols.size() && !pt->colOk[i]) continue;   // this participant lacks the bone (creature): no sphere at its origin
                    V3 p = loc(comp, c.na);
                    if (c.b) p = (p + loc(comp, c.nb)) * 0.5f;
                    e->pts.push_back({p, c.radius}); e->grp.push_back(c.grp);
                }
            }
            out.insert(out.end(), e->pts.begin(), e->pts.end()); colGrp.insert(colGrp.end(), e->grp.begin(), e->grp.end());
        };
        colGrp.clear();                                          // parallel to `out` (valid until the next call): the collision group of each sphere
        if (self != mesh.p) add(mesh.p, partnerCols);
        for (auto& w : partners) if (w.ok() && w.p != self) add(w.p, partnerCols);
        add(self, selfCols);
    }

    std::wstring pressStep(Press& P, const std::vector<std::pair<V3, float>>& cols, float dt, bool test)
    {   // push each soft area's spring out of the colliders: write its simulated location, stiffen it while pressed
        Rigid T{}; bool ok = fitFrame(P, T);
        std::wstring report, traceBuf; const bool traceOn = cfg.trace && traceLeft > 0 && &P == &ep;   // v0.48 trace: Eve only
        for (auto& s : P.softs)
        {
            if (s.off < 0) continue;
            Q4 q; V3 pp; pXf(P, s.parentName, s.parentIdx, q, pp);
            V3 c = pp + rot(q, s.center); float R = s.radius * cfg.radius_scale;
            std::vector<V3> pushes; const bool useG = s.ignore && colGrp.size() == cols.size();
            if (s.ignore && !useG && !cols.empty() && logged.insert(STR("grpmismatch")).second)
                Output::send<LogLevel::Verbose>(STR("[SBCollide] WARN press groups: {} colliders but {} group tags: ignore table not applied\n"), cols.size(), colGrp.size());
            for (size_t i = 0; i < cols.size(); ++i)
            {
                if (useG && (colGrp[i] & s.ignore)) continue;   // collision group excluded for this area (pm::kPressIgnore)
                pushes.push_back(push_out(c, R, cols[i].first, cols[i].second));
            }
            V3 want = cfg.press_spring ? pm::soft_cap_v(combine(pushes) * cfg.strength, cfg.*s.maxPress) : clamp_len(combine(pushes) * cfg.strength, cfg.*s.maxPress);
            if (test && s.bone == P.softs[0].bone)
            {
                V3 s2 = loc(P.comp.p, FName(STR("Bip001-Spine2"), FNAME_Add)), nk = loc(P.comp.p, FName(STR("Bip001-Neck"), FNAME_Add));
                V3 ax = nk - s2; float al = dot(ax, ax);
                float tt = al > 1e-6f ? std::clamp(dot(pp - s2, ax) / al, 0.0f, 1.0f) : 0.0f;
                V3 d = (s2 + ax * tt) - pp; if (len(d) > 1e-3f) want = d * (TEST_PUSH_CM / len(d));
            }
            if (cfg.press_spring)
            {   // SMP-style: the dent is a damped spring toward the press target, so it rebounds and rings out a little on release;
                // the bone goes back to the engine's own spring only once it is settled (not at the first frame under 0.5 mm)
                pm::spring_step(s.sp, want, dt, s.hz, s.zeta);
                if (float cap = cfg.*s.maxPress; !test && len(s.sp.x) > cap && cap > 0)
                {   // the underdamped attack must not exceed max_*: a limit, not a target (outward velocity dropped so it does not sit pinned)
                    s.sp.x = clamp_len(s.sp.x, cap); V3 n = s.sp.x * (1.0f / cap); float vn = dot(s.sp.v, n);
                    if (vn > 0) s.sp.v = s.sp.v - n * vn;
                }
                s.smooth = s.sp.x;
            }
            else
            {
                float rate = len(want) > len(s.smooth) ? cfg.rate_in : cfg.rate_out;
                s.smooth = s.smooth + (want - s.smooth) * (1.0f - std::exp(-std::max(dt, 0.0f) * rate));
            }
            float m = len(s.smooth);
            if (cfg.press_pose && cfg.separation && sepReady && !test && &P == &ep && isBreastSoft(s))
            {   // v0.49 (KI-1): the dent is applied to the final pose in poseEdit (s.smooth is component space), the game's spring is left alone
                if (m < 0.05f && (!cfg.press_spring || pm::spring_rest(s.sp, want))) { restore(P, s); continue; }
                if (s.saved) { V3 sm = s.smooth; pm::Spring sp = s.sp; restore(P, s); s.smooth = sm; s.sp = sp; }   // mode switched on: give the spring node back its stock values
                if (traceOn) traceBuf += std::format(L" | {} POSE want {:.2f} dent {:.2f} v {:.1f}", s.bone, len(want), m, len(s.sp.v));
                if (cfg.log) report += std::format(L"{} {:.1f}cm(pose)  ", s.bone, m);
                continue;
            }
            if (!ok || (m < 0.05f && (!cfg.press_spring || pm::spring_rest(s.sp, want)))) { restore(P, s); continue; }
            if (!s.saved) { s.sMax = maxd(P, s.off); s.sStiff = stiff(P, s.off); s.saved = true; }
            maxd(P, s.off) = std::max(s.sMax, m + cfg.press_travel_cm);
            stiff(P, s.off) = s.sStiff + (cfg.press_stiff - s.sStiff) * std::min(1.0f, m / 1.0f);
            sloc(P, s.off) = apply(T, pp + s.smooth);
            svel(P, s.off) = {0, 0, 0};
            if (traceOn && std::wstring_view(s.bone).find(L"Breast") != std::wstring_view::npos)
                traceBuf += std::format(L" | {} want {:.2f} dent {:.2f} v {:.1f} stiff {:.0f} max {:.2f}", s.bone, len(want), m, len(s.sp.v), stiff(P, s.off), maxd(P, s.off));
            if (cfg.log) report += std::format(L"{} {:.1f}cm  ", s.bone, m);   // only printed with log = 1
        }
        if (traceOn)
        {   // one line per frame (the dt that drives the spring in ms), then stop by itself after the armed frames
            flog.line(std::format(STR("[SBCollide] TR f {} dt {:.1f}ms{}"), frameNo, dt * 1000.0f, traceBuf));
            if (--traceLeft == 0) flog.line(STR("[SBCollide] TR done (trace window over; Ctrl+Shift+F9 with trace = 1 arms it again)"));
        }
        return report;
    }

    // v0.47 idle fast path. With no participant only Eve's own hands (selfCols) can touch her soft areas. Decide it from the animated
    // pose buffer (no ProcessEvent): if no hand sphere is within reach (+1 cm) of any soft sphere and no area is still giving way,
    // the whole press step would be a no-op, so it is skipped. Needs a fresh pose buffer (separation on); otherwise the normal path runs.
    bool idleClear()
    {
        if (!parts.empty() || !poseFresh()) return false;
        for (auto& s : ep.softs) if (s.saved || len(s.smooth) > 0.01f) return false;
        if (selfIdx.size() != selfCols.size())
        {
            selfIdx.clear();
            for (auto& c : selfCols) selfIdx.push_back({bidx(c.a), c.b ? bidx(c.b) : -1});
        }
        const int nb = (int)origCS.size();
        std::vector<std::pair<V3, float>> hands;
        for (size_t i = 0; i < selfCols.size(); ++i)
        {
            int a = selfIdx[i][0], b = selfIdx[i][1];
            if (a < 0 || a >= nb || (selfCols[i].b && (b < 0 || b >= nb))) return false;
            V3 p = c2wApply(origCS[a].t); if (selfCols[i].b) p = (p + c2wApply(origCS[b].t)) * 0.5f;
            hands.push_back({p, selfCols[i].radius});
        }
        for (auto& s : ep.softs)
        {
            if (s.off < 0) continue;
            if (s.parentIdx < 0 || s.parentIdx >= nb) return false;
            V3 c = c2wApply(origCS[s.parentIdx].t) + rot(qmul(c2w.q, origCS[s.parentIdx].q), s.center); float R = s.radius * cfg.radius_scale;
            for (auto& [p, r] : hands) if (len(c - p) < R + r + 6.0f) return false;   // 6 cm: a hand moves up to ~5 cm per frame and the pose is the last frame's
        }
        return true;
    }

    void tick(AActor* ctx, float dt)
    {
        if (!eve.p || ctx != eve.p) return;
        if (!ep.mapped || !eve.ok() || !mesh.ok() || !ep.inst.ok())
        {   // Eve's press is down (stage change re-links her graph): partners' pressed springs must not stay soft meanwhile
            ep.mapped = false; for (auto& pt : parts) restoreAll(pt.press); return;
        }
        bool active = cfg.enabled || testPress;
        if (!active) { restoreAll(ep); for (auto& pt : parts) restoreAll(pt.press); return; }
        std::vector<std::pair<V3, float>> cols;
        std::wstring report, others; ++cnt.ticks; colCache.clear();   // collider spheres are cached per comp for this tick only (gatherColliders)
        if (cfg.enabled && !testPress && idleClear()) ++cnt.idle;   // v0.47: nothing can touch Eve's soft areas: no ProcessEvents at all
        else
        {
            if (cfg.enabled) gatherColliders(mesh.p, cols);
            report = pressStep(ep, cols, dt, testPress);
        }
        for (auto& pt : parts)
        {   // participants with the soft springs (Tachy): the same press, pushed by Eve and everyone else
            if (!pt.press.mapped || !pt.press.inst.ok() || !pt.comp.ok()) continue;
            if (!cfg.enabled || !cfg.soft_press_partners) { restoreAll(pt.press); continue; }
            std::vector<std::pair<V3, float>> pc; gatherColliders(pt.comp.p, pc);
            auto r = pressStep(pt.press, pc, dt, false);
            if (cfg.log) others += std::format(L"| {} (fit {}): {}",pt.mesh, now() - pt.press.lastFitOk < std::chrono::milliseconds(500), r.empty() ? std::wstring(L"none ") : r);
        }
        if (cfg.log && now() - lastLog > std::chrono::seconds(1))
        {
            lastLog = now();
            Output::send<LogLevel::Verbose>(STR("[SBCollide] on={} test={} partners={} colliders={} fit_ok={} ({} pts) rms {:.2f} | pressing: {} {}\n"),
                                            cfg.enabled, testPress, partners.size(), cols.size(), now() - ep.lastFitOk < std::chrono::milliseconds(500),
                                            ep.fitPts, ep.lastT.rms, report.empty() ? std::wstring(L"none") : report, others);
        }
    }

    void applyKeys(uint32_t k)
    {   // game thread only (see keyReq); a disabled press is restored by tick() on its next run
        if (k & K_F7)
        {
            cfg.enabled = !cfg.enabled;
            if (cfg.enabled && tripped) { tripped = false; for (auto* s : sites) s->reset(); Output::send<LogLevel::Verbose>(STR("[SBCollide] fault breaker reset by F7 (faults so far are still counted in the health line)\n")); }
            Output::send<LogLevel::Verbose>(STR("[SBCollide] collisions {}\n"), cfg.enabled ? STR("ON") : STR("OFF"));
        }
        if (k & K_F8) { testPress = !testPress; Output::send<LogLevel::Verbose>(STR("[SBCollide] test press {}\n"), testPress ? STR("ON") : STR("OFF")); }
        if (k & K_F9)
        {   // the config line above lists every value; `enabled` / `separation` come from the file again (an F7 / F11 toggle is overwritten)
            loadCfg(); tripped = false; for (auto* s : sites) s->reset();
            Output::send<LogLevel::Verbose>(STR("[SBCollide] config reloaded: collisions {} separation {} log {} (F7 / F11 toggles are overwritten by the file)\n"), cfg.enabled ? STR("on") : STR("OFF"), cfg.separation ? STR("on") : STR("off"), cfg.log);
        }
        if (k & K_F10) { spineTest = !spineTest; Output::send<LogLevel::Verbose>(STR("[SBCollide] spine bend test {} (pose hook ready {})\n"), spineTest ? STR("ON") : STR("OFF"), sepReady); }
        if (k & K_F11) { cfg.separation = !cfg.separation; Output::send<LogLevel::Verbose>(STR("[SBCollide] separation {} (pose hook ready {})\n"), cfg.separation ? STR("ON") : STR("OFF"), sepReady); }
    }

public:
    // ponytail: unload only unhooks; springs / pose buffers are not restored (unload happens when the game is closing)
    ~SBCollide() override
    {
        for (auto id : hookIds) if (id != Hook::ERROR_ID) Hook::UnregisterCallback(id);
        try { flog.line(std::format(STR("[SBCollide] unloaded after {} frames (faults: tick {} post {} late {} keys {})"), frameNo, sTick.total, sPost.total, sLate.total, sKeys.total)); } catch (...) {}
        Output::file = nullptr;   // flog dies with this object
    }

    SBCollide() : CppUserModBase()
    {
        ModName = STR("SBCollide"); ModVersion = STR("0.49"); ModAuthors = STR("sb-skyrim-anims");
        ModDescription = STR("Live body collision for Stellar Blade scenes: soft parts give way, bodies lean out of each other");
        // soft areas: sphere center in the PARENT bone's space + p90 radius, measured on CH_P_EVE_InnerSuit (2026-11-23)
        softDefs = {
            {STR("Ab-L-Breast"), STR("Ab-L-Breast-Link"), {0.8f, -6.7f, 2.9f}, 6.5f, &Cfg::max_breast},
            {STR("Ab-R-Breast"), STR("Ab-R-Breast-Link"), {-1.0f, 6.7f, -2.9f}, 6.5f, &Cfg::max_breast},
            {STR("Ab-L-Hip-Reg"), STR("Ab-L-Hip"), {0.8f, -12.5f, 1.2f}, 7.6f, &Cfg::max_hip},
            {STR("Ab-R-Hip-Reg"), STR("Ab-R-Hip"), {-0.9f, -12.5f, 1.2f}, 7.6f, &Cfg::max_hip},
            {STR("Ab-L-Thigh-Tw0"), STR("Bip001-L-Thigh"), {2.3f, -8.2f, 0.6f}, 8.0f, &Cfg::max_thigh},
            {STR("Ab-R-Thigh-Tw0"), STR("Bip001-R-Thigh"), {-2.3f, -8.2f, 0.6f}, 8.0f, &Cfg::max_thigh},
        };
        // partner: hands (palm = hand..finger2), fingers, forearms, head, chest, pelvis, thighs, calves
        partnerCols = {
            {STR("Bip001-L-Hand"), STR("Bip001-L-Finger2"), 4.5f, true}, {STR("Bip001-R-Hand"), STR("Bip001-R-Finger2"), 4.5f, true},
            {STR("Bip001-L-Finger2"), nullptr, 2.5f, false}, {STR("Bip001-R-Finger2"), nullptr, 2.5f, false},
            {STR("Bip001-L-Forearm"), STR("Bip001-L-Hand"), 4.0f, false}, {STR("Bip001-R-Forearm"), STR("Bip001-R-Hand"), 4.0f, false},
            {STR("Bip001-Head"), nullptr, 10.0f, false}, {STR("Bip001-Spine2"), nullptr, 13.0f, false}, {STR("Bip001-Pelvis"), nullptr, 12.0f, false},
            {STR("Bip001-L-Thigh"), STR("Bip001-L-Calf"), 8.0f, false}, {STR("Bip001-R-Thigh"), STR("Bip001-R-Calf"), 8.0f, false},
            {STR("Bip001-L-Calf"), STR("Bip001-L-Foot"), 6.0f, false}, {STR("Bip001-R-Calf"), STR("Bip001-R-Foot"), 6.0f, false},
        };
        selfCols = {
            {STR("Bip001-L-Hand"), STR("Bip001-L-Finger2"), 4.5f, true}, {STR("Bip001-R-Hand"), STR("Bip001-R-Finger2"), 4.5f, true},
            {STR("Bip001-L-Finger2"), nullptr, 2.5f, false}, {STR("Bip001-R-Finger2"), nullptr, 2.5f, false},
        };
    }

    auto on_unreal_init() -> void override
    {
        for (auto& s : softDefs) { s.parentName = FName(s.parent, FNAME_Add); s.boneName = FName(s.bone, FNAME_Add); auto t = pm::soft_tuning(s.bone); s.hz = t.hz; s.zeta = t.zeta; s.ignore = pm::ignore_mask(s.bone); }
        ep.softs = softDefs;
        for (auto* cols : {&partnerCols, &selfCols})
            for (auto& c : *cols) { c.na = FName(c.a, FNAME_Add); if (c.b) c.nb = FName(c.b, FNAME_Add); c.grp = pm::grp_of(c.a); }
        wchar_t path[MAX_PATH]{}; HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&start_mod_anchor), &self);
        {   // pin main.dll: UnregisterCallback only invalidates our hooks; UE4SS's GC destroys their std::functions seconds later, and
            // that destructor is our code. Unmapped by FreeLibrary after uninstall_mod, it crashed UE4SS on exit (review 2, B1).
            HMODULE pin = nullptr; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&start_mod_anchor), &pin);
        }
        GetModuleFileNameW(self, path, MAX_PATH);
        std::wstring p = path; p = p.substr(0, p.find_last_of(L"\\/")); p = p.substr(0, p.find_last_of(L"\\/"));   // ...\SBCollide\dlls\main.dll
        cfgPath = p + L"\\config.txt";
        logPath = p + L"\\SBCollide.log"; Output::file = &flog;      // from here every line is also in SBCollide.log (see the Output shim)
        logIdentity();
        loadCfg();
        // id-returning registrations so ~SBCollide can unregister them: UE4SS frees main.dll after uninstall_mod, and hooks
        // left behind call into the unloaded image (the silent exit crash at UE4SS.dll+34a69a)
        Hook::FCallbackOptions opt{}; opt.OwnerModName = STR("SBCollide");
        hookIds.push_back(Hook::RegisterAActorTickPreCallback([this](Hook::TCallbackIterationData<void>&, AActor* ctx, float dt) {
            // v0.47: this runs for EVERY ticking actor; all but Eve's own tick leave before any clock read (one pointer compare;
            // Eve's liveness is checked once per frame). While Eve is missing, one actor per frame does the look-up.
            if (ctx != eve.p)
            {   // also one actor per frame when Eve's own tick has not run for 30 frames (disabled / paused): scans must not stall with it
                if (aliveFrame != frameNo) { aliveFrame = frameNo; eveAlive = eve.ok(); searched = false; }
                if (!keyReq.load(std::memory_order_relaxed) && (searched || (eveAlive && frameNo - eveTickFrame <= 30))) return;
                searched = true;
            }
            else eveTickFrame = frameNo;
            Timed tm{frameMs};
            if (!sawTickPre) { sawTickPre = true; Output::send<LogLevel::Verbose>(STR("[SBCollide] tick callback is running (Eve not found yet: {})\n"), eve.ok()); }
            guard(sTick, [&] {   // v0.47 (obs): exceptions / SEH faults in the per-tick work are caught, counted and logged, never silent
            if (uint32_t k = keyReq.exchange(0)) guard(sKeys, [&] { applyKeys(k); });   // hotkeys arrive on the UE4SS thread; act on the game thread
            { Timed ts{scanMs}; attachTrigger(); if (now() - lastFind > std::chrono::seconds(2)) find(); }
            scanSlice();
            if (((cfg.enabled && cfg.separation) || spineTest) && sepReady && !inHook && !ticker.ok() && now() - lastSpawnTry > std::chrono::seconds(3))
            { lastSpawnTry = now(); HookFlag hf(inHook); spawnTicker(); }
            { Timed tp{pressMs}; tick(ctx, dt); }
            });
        }, opt));
        hookIds.push_back(Hook::RegisterEngineTickPostCallback([this](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
            guard(sPost, [&] { Timed tm{frameMs}; Timed tr{restoreMs}; restorePose(); });   // v0.47 (obs): every hook boundary is guarded (see guard / heartbeat)
            obsFrame(); guard(sPost, [&] { heartbeat(); });
            lastFrameMs = std::max(frameMs - scanMs, 0.0); winScan += scanMs; winScanMax = std::max(winScanMax, scanMs); winPress += pressMs; winPose += poseMs; winRestore += restoreMs;
            scanMs = pressMs = poseMs = restoreMs = 0;
            winMs += frameMs; winMax = std::max(winMax, frameMs); ++winN; frameMs = 0; ++frameNo;
            if (now() - lastCost > std::chrono::seconds(1))
            {   // the window always covers the last second (reset even when not logging)
                double n = std::max(winN, 1);
                if (cfg.log)
                {
                    Output::send<LogLevel::Verbose>(STR("[SBCollide] cost {:.3f} ms/frame (max {:.2f}) over {} frames, collisions {}\n"),
                                                    winN ? winMs / winN : 0.0, winMax, winN, cfg.enabled ? STR("on") : STR("off"));
                    // v0.47 detail: ms/frame per phase, ProcessEvent calls per frame, scan work and gates in this window (next in-game run reads it)
                    Output::send<LogLevel::Verbose>(STR("[SBCollide] cost detail: scan {:.3f} (max {:.2f}) press {:.3f} pose {:.3f} restore {:.3f} ms/frame | ProcessEvents/frame {:.1f} (loc {:.1f} xf {:.1f} other {:.1f}) | scans {} (actors {}, skeletal {}, near {}) triggers {} | idle press skips {}/{} ticks\n"),
                                                    winScan / n, winScanMax, winPress / n, winPose / n, winRestore / n,
                                                    double(cnt.peLoc + cnt.peXf + cnt.peOther - cntPrev.peLoc - cntPrev.peXf - cntPrev.peOther) / n,
                                                    double(cnt.peLoc - cntPrev.peLoc) / n, double(cnt.peXf - cntPrev.peXf) / n, double(cnt.peOther - cntPrev.peOther) / n,
                                                    cnt.scans - cntPrev.scans, cnt.actors - cntPrev.actors, cnt.skel - cntPrev.skel, cnt.near_ - cntPrev.near_, cnt.triggers - cntPrev.triggers,
                                                    cnt.idle - cntPrev.idle, cnt.ticks - cntPrev.ticks);
                }
                if (cnt.skipped != cntPrev.skipped)   // always logged: the budget guard changed behaviour
                    Output::send<LogLevel::Verbose>(STR("[SBCollide] WARN frame budget {} ms exceeded: {} scan slices skipped in the last second (max frame {:.2f} ms)\n"),
                                                    FRAME_BUDGET_MS, cnt.skipped - cntPrev.skipped, winMax);
                lastCost = now(); winMs = winMax = 0; winN = 0; winScan = winScanMax = winPress = winPose = winRestore = 0; cntPrev = cnt;
            }
        }, opt));
        hookIds.push_back(Hook::RegisterAActorTickPostCallback([this](Hook::TCallbackIterationData<void>&, AActor* ctx, float) {
            if (!ctx || ctx != ticker.p || editedFrame == frameNo || inHook || !mesh.ok()) return;   // v0.47: pointer compare first (runs for every actor)
            if (!ticker.ok()) return;                                // edit once per frame, from our TG_PostUpdateWork ticker
            editedFrame = frameNo;
            if (logged.insert(STR("ticking")).second) Output::send<LogLevel::Verbose>(STR("[SBCollide] phase 2: editing after physics in our late ticker\n"));
            Timed tm{frameMs}; Timed tp{poseMs}; HookFlag hf(inHook);   // v0.47 (obs): inHook is reset on every exit; exceptions / SEH faults are caught, counted, logged
            guard(sLate, [&] { poseEdit(); updateChildren(); });
        }, opt));
        // the mod's own register_keydown_event: ~CppUserModBase removes these when the mod unloads
        const Input::Handler::ModifierKeyArray cs{Input::ModifierKey::CONTROL, Input::ModifierKey::SHIFT};
        register_keydown_event(Input::Key::F7, cs, [this]() { keyReq |= K_F7; });
        register_keydown_event(Input::Key::F8, cs, [this]() { keyReq |= K_F8; });
        register_keydown_event(Input::Key::F9, cs, [this]() { keyReq |= K_F9; });
        register_keydown_event(Input::Key::F10, cs, [this]() { keyReq |= K_F10; });
        register_keydown_event(Input::Key::F11, cs, [this]() { keyReq |= K_F11; });
        {   int bad = 0; for (auto id : hookIds) bad += id == Hook::ERROR_ID;
            if (bad) Output::send<LogLevel::Error>(STR("[SBCollide] ERROR {} of {} hooks failed to register: the mod will do nothing. Host build problem? log: {}\n"), bad, hookIds.size(), logPath);
            else Output::send<LogLevel::Verbose>(STR("[SBCollide] {} hooks registered (actor tick pre, engine tick post, actor tick post) + 5 hotkeys\n"), hookIds.size()); }
        Output::send<LogLevel::Verbose>(STR("[SBCollide] v0.49 loaded ({}):Ctrl+Shift+F7 collisions, F8 test press, F9 reload config, F10 spine bend test, F11 separation\n"), cfgPath);
    }

    static void start_mod_anchor() {}
};

extern "C"
{
    __declspec(dllexport) CppUserModBase* start_mod() { return new SBCollide(); }
    __declspec(dllexport) void uninstall_mod(CppUserModBase* mod) { delete mod; }
}
