# Live body collision plugin (CBPC-style) for Stellar Blade: design + feasibility, 2026-11-23

Goal: a native plugin that runs every frame in game and keeps bodies from merging, for ANY scene (ours, ATOOL, PEFA),
instead of baking corrections into each clip offline.
1. Soft press (MVP): breasts / hips / thighs give way under a hand or the partner's body.
2. Hard separation (later): upper bodies and limbs pushed out of the partner.

## What the install already tells us (surveyed 2026-11-23)
- Two native mod loaders are already running:
  - UE4SS 3.0.1 (dwmapi.dll proxy), with C++ mods LAGrapple and LustyAndroid loading fine.
  - CPS 1.2.1 ("Custom Plugin System", winmm.dll proxy): a native plugin host with no UE4SS dependency. It resolves
    GUObjectArray, FNamePool, FName::FName and UObject::ProcessEvent by signature, hooks UGameEngine::Tick, ships MinHook,
    and has an ImGui overlay (F10). Plugins are `.cps` zips (plugin.toml + a DLL exporting cps_plugin_load / unload) in
    `Binaries/Win64/CPS/Plugins`.
- The game's jiggle is UE4 `FAnimNode_SpringBone` nodes in Eve's AnimBP (`CH_P_EVE_01_AnimBP_New_C`). The JiggleUpdate
  profile fields (SpringStiffness, MaxDisplacement, bTranslateX...) are exactly that node's properties.
- **Prior art on this machine:** the CPS plugin `jiggle_control` already finds those SpringBone nodes live and rewrites
  their stiffness and damping through reflection. Anim graph nodes are reflected struct properties of the AnimInstance,
  so they can be found by name. Its strings show `AnimGraphNode_SpringBone`, `.SpringBone.BoneName`,
  `GetAnimInstance`, `CharacterMesh0`.
- **Blocker on one route:** building UE4SS C++ mods needs the private Re-UE4SS/UEPseudo repo, which only GitHub accounts
  linked to Epic can read. Your account gets 404 (EpicGames/UnrealEngine is also 404, so it is not linked).
  The CPS route avoids this: a plain VS 2022 DLL, plus the CPS SDK headers.
- VS 2022 Community 17.14 is installed (no standalone cmake / xmake needed for a single-DLL project).

## Decision (2026-11-23, user): UE4SS
- **Needed before any C++ build:** link Epic ↔ GitHub so the account can read Re-UE4SS/UEPseudo (the `deps/first/Unreal`
  submodule of RE-UE4SS v3.0.1). Then build a C++ mod against the v3.0.1 tag (it must match the installed UE4SS).
- Until then, G1 + G2 run as a UE4SS **Lua** probe (no build): plugin/SBCollideProbe. It is installed in Mods with
  enabled.txt; Ctrl+F7 during a scene writes Mods/SBCollideProbe/probe.log.
- G3 (writing the spring state) needs C++: Lua cannot write non-reflected members.
- Probe v2 (2026-11-23): G2 passed (11 bones read 157-164 times in 3 s, 0.27-0.34 ms per sample = ~0.03 ms per bone).
  It found no partner: Adam was spawned by another mod, so he is not the game's CH_NPC_Adam_01_Blueprint_C. The plugin
  must find partners by the SkeletalMesh they use (Adam / Tachy / MaleGenitals, within ~3 m of Eve), not by actor class.
- Probe run 1 (open world, no scene): G1 partly passed. Eve's AnimInstance is `NewAnimBlueprint_C` with 27 SpringBone
  nodes, all readable by name. Values as found in that session: Ab-L/R-Breast maxdisp 1.0 stiff 400; Ab-L/R-Hip-Reg
  2.0 / 400; Ab-L/R-Thigh-Tw0 1.0 / 300; Ab_Belly 10 / 400; calves, arms, accessories. The press budget per bone is its
  MaxDisplacement, which is reflected, so it can be raised live while pressing.
  The game then crashed: the probe's sweep over every SkeletalMeshComponent near Eve touched a non-scene component
  (last line: a drone). v2 only looks at Adam / Tachy blueprints and SkeletalMeshActors.

## Status (2026-11-23, evening)
- G1 passed: Eve, her mesh components and her springs are found. The live SpringBone nodes are in CharacterMesh0's MAIN
  AnimInstance CH_P_EVE_01_AnimBP_New_C (found by BONE name: node names differ per blueprint). 27 springs in total.
  The live soft ones: Ab-L/R-Breast (maxdisp 1), Ab-L/R-Hip-Reg (2), Ab-L/R-Thigh-Tw0 (1). Ab_Belly is not simulated.
  The per-outfit post-process instances (CH_P_EVE_08/09/49_AnimBP_C) hold KawaiiPhysics nodes for accessories and cloth
  (neck acc, Axup chains, 5-7 capsule limits each) plus a ControlRig, and no springs.
- G2 passed: GetSocketLocation via ProcessEvent every frame (~0.03 ms per bone from Lua; cheaper from C++).
- G3 passed (user saw it, 2026-11-23): writing FAnimNode_SpringBone::BoneLocation every frame moves the breast in game.
  - Layout is stock 4.26: MaxDisplacement 216, SpringStiffness 220, Damping 224, ErrorResetThresh 228,
    BoneLocation 232, BoneVelocity 244.
  - BoneLocation is in a body frame, not world space. It is fitted every frame (Horn's method) from the small springs we
    are not writing: RMS 0.00 cm, scale 1.000, i.e. rigid.
  - v0.2 pressed the wrong way (toward the Spine2 joint = down) and looped in and out (stiffness 400 pulled it back between
    writes; Jiggle Control also rewrites these springs live). Fixed: aim at the spine line, stiffness 20 while pressed.
- G4 (MVP) WORKS in game (2026-11-24, v0.6): test press visible on the breast in a scene; partner contact presses the
  butt pads (up to the 3 cm cap). Fixes that got there:
  - the scene mod spawns Adam as another CH_P_EVE_01_Blueprint_C wearing Adam's mesh -> pick the player-controlled one,
    else the one not wearing an adam/tachy mesh (v0.4);
  - fit dropped bad points (fit_robust, v0.5); candidates = AnimScriptInstance + LinkedInstances, pick most live springs;
  - in scenes the AnimScriptInstance is NewAnimBlueprint_C and simulates ONLY the 6 soft springs -> fit on soft springs
    too (spring output bone sits at its stored location), v0.6. Frame offset there ~61000 cm (not world space).
- Earlier: G4 built as SBCollide v0.3.
- G5 + G6 BUILT, not yet seen in game (v0.7, 2026-11-24). Test list: plugin/SBCollide/TEST_CASES.md.
  - Pose hook WITHOUT a vtable slot: USkeletalMeshComponent::FinalizeBoneTransform calls each AnimInstance's
    PostEvaluateAnimation -> BlueprintPostEvaluateAnimation (BlueprintImplementableEvent = always a ProcessEvent call).
    A UE4SS ProcessEvent pre-callback on that name, for Eve's main instance, runs after animation + springs and before
    UpdateChildTransforms / render.
  - Pose buffer: scan the mesh component (GetPropertiesSize) for TArray<FTransform> with Num == GetNumBones; per frame
    edit the one whose Spine2 matches GetSocketTransform(RTS_Component) (= the current read buffer).
  - Separation: chains Spine1 (12 deg), Neck (20, pinned near his pelvis), Upper arms (25), Thighs (15), each rotated
    about its root so its deepest sphere leaves his hard body (spine, neck, head, arms, legs; NOT hands, NOT pelvis).
    Smoothed; Eve only. Soft press keeps using the pre-edit pose (springs simulate in it).
  - Ctrl+Shift+F10 = G5 constant 10 deg bend; Ctrl+Shift+F11 / config `separation` = G6 (default off).
  - Partner found by skeletal mesh name (Adam / Tachy, not face / hair) within 3 m; GUObjectArray weak refs.
  - Colliders: partner palms 4.5, fingers 2.5, forearms 4, head 10, chest 13, pelvis 12, thighs 8, calves 6; Eve's own
    palms + fingers.
  - Soft spheres, from the SB mesh, in the parent bone's space: breasts r 6.5, butt pads r 7.6, thighs r 8.
  - Push = per-axis max of the overlaps x strength, clamped (breast 4 / hip 3 / thigh 2 cm), smoothed (in 30/s, out 10/s).
  - config.txt in the mod folder holds the knobs; Ctrl+Shift+F9 reloads it.
  - Keys: Ctrl+Shift+F7 collisions on/off, Ctrl+Shift+F8 test press, Ctrl+Shift+F9 reload. Ctrl+F6..F9 belong to CPS.
  - Offline replay of the same sphere model on built clips: doggy butt pads pressed 28-72% (his hands / forearms),
    missionary breasts 18-33% (his chest / head), Lesbian 1 breast 33% (her hand), Standing BJ control ~0%.
    Watch: Cowgirl 2, where her own hands hold the butt pads at the 3 cm limit 44-77% of the time.
- Next: user grades v0.3 in scenes; tune config.txt; then phase 2 (hard separation via a post-evaluation pose hook)
  or press the partner's / Tachy's soft areas too.

## Build route (working, 2026-11-23): plugin/SBCollide/build.ps1
- The installed UE4SS is a private "3.0.1 Beta" build (built 2026-03-29, SHA 08a0733, not on GitHub). Building against
  the v3.0.1 tag left 2 imports missing: FName is a class there, and register_keydown_event takes an extra void*.
- Kaspersky blocks the Rust build scripts that a full UE4SS build needs (patternsleuth).
- So: headers from RE-UE4SS main @ 0196ef294 (2026-03-27) configured with CMake 3.29 in D:\Modding\SBMods, plus an
  import library generated from the INSTALLED UE4SS.dll's exports. Only dllmain.cpp + fmt are compiled, and the DLL is
  linked by hand. Every UE4SS import resolves by construction.
- Remaining risk: a class layout differing between 0196ef294 and the private build.

## Platform choice (original survey)
CPS plugin (recommended): it already gives us objects, names, ProcessEvent, a game-thread tick, MinHook and an overlay
for settings and debug. We need the **CPS SDK** (CPS points plugin authors to it; it is not in the install folder).
Fallbacks:
- UE4SS C++ mod: needs an Epic-linked GitHub account, and must match UE4SS 3.0.1's ABI.
- Our own proxy DLL: we would redo all the signature work CPS already does. Last resort.

## How the soft press works (MVP)
CBPC's algorithm: spheres / capsules per bone, push the soft bone out along the overlap normal, limited and smoothed.
- Colliders (per frame, from bone world positions):
  - Partner: hands, fingers and forearms (spheres / capsules), plus torso, pelvis and head capsules.
  - Eve: her own hands.
- Soft targets: Eve's SpringBone nodes (Breast L/R, Hip L/R, Thigh L/R), one sphere each. Radii come from the mesh
  hulls the pipeline already measures (hands.sb_body), exported once as a small config json.
- Reading bones:
  - `USceneComponent::GetSocketLocation(FName)` called through ProcessEvent. It is a UFUNCTION, so it needs no memory
    offsets and survives game patches.
  - About 40 bones × 2 actors per frame, which is cheap.
- Pressing: write the SpringBone node's simulation state, `BoneLocation` (component space), toward
  "animated position + push", clamped by the node's own MaxDisplacement and smoothed. The node's spring then pulls it
  back, so the press releases naturally when the hand leaves.
  - BoneLocation is a plain (non-reflected) member at a fixed offset inside the reflected node struct (UE 4.26 layout).
    Verify it live by checking it tracks the bone.
- Active only when a partner skeleton (Adam / Tachy) is within ~2 m. Overlay page: on/off, strength, radius scale,
  debug readout. It works for every animation, not only ported ones.

## Reference: how HDT-SMP / FSMP does it (wiki read 2026-11-23)
- Bullet physics. Only skinned meshes collide, as per-vertex or per-triangle shapes taken from the live skinned
  vertices. Bones never collide ("a bone-with-a-box is not a collider"). Mass-0 bones are kinematic; hair, cloth and
  breast chains are dynamic.
- Actor-vs-actor collision is tag based (`can-collide-with-tag`, empty = collide with everything). It is skipped when
  both sides are kinematic.
- GPL-3.0: take the ideas, not the code. It is not an SDK for this game.
- What we take from it:
  - Collide against the SKIN (our per-bone hull model or a decimated skinned mesh), not just bone spheres.
  - Tag regions (soft: breast / belly / butt; hard: torso / limbs) with can-collide pairs.
- MVP stays CBPC-style (spheres / capsules, no physics engine). Mesh-accurate colliders are a later upgrade if spheres
  look off.

## Hard separation (phase 2, needs a pose hook)
- Hook point: `USkinnedMeshComponent::FinalizeBoneTransform` (virtual: after animation evaluation, before render).
  Edit component-space transforms there: rotate the Spine1/Spine2 subtree away from the partner (limited bend), and do
  2-bone IK for hands / knees that sink in.
- Pelvises and the genital rig stay untouched, so genital contact holds. A head near the shaft / vulva is pinned
  (oral, licking).
- Needs:
  - the vtable slot (count the 4.26 virtuals locally from D:\Modding\UE_4.26 headers, then confirm with a probe)
  - the ComponentSpaceTransforms array offset (find it next to known reflected members, confirm against
    GetSocketLocation)
- **Known ceiling:** per-frame bending cannot fix overlaps that come from where the pelvises are. The worst bench case,
  Laying Back Anal, has the pelvises only 6 cm apart because of the contact placement, and the offline test needed
  12 cm of hip slide on top of the bend. Live, that case would only improve partly unless pelvis placement is fixed in
  the clips (the paused offline slide in tools/body.py does exactly that).

## Feasibility gates (each is a small build + one in-game check by you)
G0  CPS SDK in hand; a hello-world .cps loads and logs once per second.
G1  Find the scene: list Eve's and the partner's mesh components, their AnimInstance class and the SpringBone nodes
    with their bone names, during an ATOOL/PEFA scene.
    Pass = the nodes are found while a scene plays, i.e. ATOOL keeps Eve's AnimBP running.
G2  Read: log a few bone world positions per frame for both actors (GetSocketLocation).
    Pass = sane values that move with the animation.
G3  Write (MVP gate): push the left breast's spring BoneLocation by a constant 4 cm.
    Pass = you see the left breast pushed in and still jiggling. Fail = try a pose-hook write (G5) for the soft bones too.
G4  MVP: the full soft press with hands + partner colliders, overlay settings. You grade it on the bench scenes.
G5  Phase-2 gate: in FinalizeBoneTransform, rotate Eve's Spine2 subtree by a constant 10°.
    Pass = visible and stable (no flicker, no crash), with physics / cloth still sane.
G6  Phase 2: live separation (spine bend + limb IK), pinned contacts.

## Risks
- CPS SDK may not be public or may change ABI. Fallback: UE4SS C++ (link Epic ↔ GitHub first).
- Game updates move signatures. CPS handles its own; ours (phase 2) need a signature cache like CPS's.
- Anim evaluation runs on worker threads while we write on the game thread. Writing spring state each tick is a benign
  race (worst case one frame late). Phase 2 writes after evaluation, on the game thread.
- No useful game log: our plugin writes its own log (CPS has one: CPS/CPS.log). Every gate needs a game restart.

## State of the offline work (paused, uncommitted)
- tools/body.py: hip slide (shaft kept through the entry within a 45° cone) + spine bend. On Laying Back Anal frames
  400-600, Eve went from 22 to 9 cm inside Adam with contact at 0 cm. Wired into port.py, now opt-in (PORT_BODY=1).
- Soft-bone keys: port.fbx_bones / make_fbx keep the soft bones for clips that set "soft". The test build failed at
  remap_sb.py: with extra non-Bip bones, UE's raw track table is no longer 0..n-1 (UE puts the breast bones after the
  arm chain). Fix if this is resumed: find the permutation instead of assuming identity.

## Status 2026-11-24 (late)
- G5/G6 WORKING in game (v0.20): F10 spine bend steady, F11 separation visible with no snapping. Design: edit both
  double-buffered pose arrays from our own spawned TG_PostUpdateWork ticker (after physics blend, before render), restore
  both in EngineTick post. Full reasoning and dead ends: memory note sbcollide-plugin-build.
- v0.21 (untested): re-attach hair/accessories/weapon attached to rotated bones so they follow the bend.
- v0.21 confirmed: hair/accessories follow the bend.
- v0.22 (G6 completion, untested): arms and legs use two-bone IK. Feet pinned (config pin_feet); hands pinned when the
  animation has them within pin_dist of him; the elbow/knee swivels about the root-end line out of his body (caps
  arm_swivel_deg / leg_swivel_deg); free or sinking hands get a target offset (max_reach_cm). Hand/foot orientation kept.
  Spine and neck keep the rigid chain rotation.

## Status 2026-11-24 (evening): auto-tuning + actor-agnostic participants
- Shared solver: plugin/SBCollide/solver.hpp is used by both the plugin and the offline tuner (tune/replay*.exe), so what
  gets tuned offline is exactly what runs in game. test_fit.cpp covers the math, two-bone IK and a pinned-foot solver case.
- Auto-tuner (plugin/SBCollide/tune): replays all 253 backed-up scenes (work/backup_pre_solver/scenes) through the solver,
  scores them with the offline skin model (tools/hands.sb_body, pelvis excluded), coordinate-descent search over the
  settings, writes tune/out/{best.json,report.md,scenes.csv}. Runs at idle CPU priority. It already caught a knee-swivel
  sign flip (calf jerk x7) -> fixed with direction memory + swivel_speed_deg.
- Participants (v0.26): any actor near Eve with a body physics asset collides as the engine's own per-bone shapes
  (read by reflection, dumped to Mods/SBCollide/shapes/*.json); bipeds with readable pose buffers also move (own solver,
  correction split evenly). Offline (24 scenes): hand-made capsules removed 24% of overlap; physics shapes +6 cm with
  both actors moving remove 55%. Confirmed in game with Tachy (both bend, no snapping). Adam uses Eve's physics asset.
- Next: apply tuned defaults; agnostic soft press for other participants (Tachy's breasts); creature profiles.

### Status 2026-11-24 (night): v0.28 tuned defaults
- v0.27 tested with Adam: detected as participant (137 bones, 20 shapes), both bend apart. Adam's anim is
  AnimSingleNodeInstance with 0 springs, and his asset has no soft spheres (no partner soft press on him). Tachy untested.
- Auto-tune finished (253 scenes): objective 0.770 -> 0.747 (small gain). New defaults: sep_strength 1.5, sep_rate 6,
  max_spine_deg 8, max_head_deg 30, max_reach_cm 4, arm_swivel_deg 80, swivel_speed_deg 45, shape_pad_cm 13.
- Follow-up: some scenes end with MORE overlap than the raw animation (B_B_TBJ_573 97 -> 9926, RCGSquatUp 1763 -> 3375):
  the solver pushes bodies into new contacts there. Report "caps hit/spine/swivel" columns read 0 in MULTI mode (stale diag).
- v0.29: Eve's spring press generalized (Press struct: instance, softs, refs, frame fit). Participants whose anim graph has
  the soft springs (Tachy: 27 in NewAnimBlueprint_C) get the same spring press, pushed by Eve + other humanoids; others
  (Adam) keep the v0.27 pose-edit press. Built + installed, untested (TEST_CASES D5).
- v0.30 "do no harm" (solver.hpp): the bends were open-loop (rotate toward the blended push, never checked). Offline
  (tune/diag3-5.py) the scenes made worse were all FINGERS driven into the other body: (a) Eve's spine/neck bend carried
  her free hand into him (TBJ_573 97 -> 9926); (b) his knee swivel swung into her hand resting on his thigh (CrabUnder,
  RCGSquatUp). Fixes: chain bends and limb swivels are scaled back (1, 1/2, 1/4, 0) until total overlap (body shapes +
  the others' hands as a no-push "guard") is not higher than animated; a hand a bend carries toward him is held at its
  animated place (blended). Worst four: TBJ 9926 -> 192, CrabUnder 1213 -> 11, RCGSquatUp 3375 -> 674, ACG 664 -> 5.
  Tuner objective now counts overlap ADDED in a scene twice; re-tune running. test_fit covers the guard.
- v0.31 (2026-11-25): re-tune with v0.30 finished (253 scenes, 8.4 h): objective 0.850 -> 0.617, overlap 79566 -> 59440
  (v0.28 settings: 79994). New defaults: max_head_deg 10, pin_dist 5, max_reach_cm 8, leg_swivel_deg 15, shape_pad_cm 8
  (rest as v0.28). Still 37 scenes worse than the animation (8 by >100; worst CrabUnder 95 -> 1296, CMiss 163 -> 721).
  tune/compare.py checked reach 4 (obj 0.725, overlap 72596, 39 worse) and reach 4 + pad 13 (0.714, 66041, 42 worse):
  both lower the worst case but lose overall, so the tuned set ships. v0.30 and v0.31 untested in game.
- v0.32 (2026-11-25): CRASH FIX. v0.31 crashed in game (EXCEPTION_ACCESS_VIOLATION in SepSolver::step, the v0.30
  do-no-harm cost lambda; resolved by relinking the same obj with /MAP). Chain::judge held pointers into the solver's
  own chains, and a Part's solver gets copied when participants are re-set up (Adam: several times per scene), so the
  copy read freed memory. judge now stores (chain, sphere) indices. test_fit: copy-safety case (fails on v0.31).
- v0.33 (2026-11-25): v0.32 ran 31 scenes with no crash, but participants piled up (2 -> 9 "Adam" after scene skips,
  gaps -34 cm): FindAllOf returns components of destroyed (pending-kill) actors, and findPartners re-set them up every
  scan. Candidates and their owner actor must now pass the Weak (not pending kill / unreachable) check; the participant
  log names the owner actor. If ghosts persist, ATOOL hides rather than destroys them -> add a visibility check.
- v0.34 (2026-11-25): v0.33 still piled up partners (26 live CH_NPC_Adam_01_Blueprint_C_* at once): ATOOL keeps every
  earlier scene's partner alive and hidden at the same spot. Partners now need LastRenderTime within 1 s of Eve's
  (logged once: "hidden-partner filter: on"). Likely cause of the breast shaking reported in Leito 367 (26 bodies pressing).
  Two UE4SS-internal crashes (UE4SS.dll+34a69a, 08:18 and 08:37) at session ends: read with scratchpad dmp.py; no
  SBCollide frame on the stack; user confirmed both were on quitting the game (exit crash, low priority).
- v0.35 (2026-11-26): the v0.34 filter never ran ("hidden-partner filter: OFF (no LastRenderTime)": not reflected in
  this build). Now calls AActor::WasRecentlyRendered(2 s) on each candidate's owner; trusted only while Eve herself reads
  as rendered (log says which). Risk: a partner fully off camera for >2 s drops out until drawn again.
- v0.36 (2026-11-26): v0.35 filter works ("on"; peak 3 partners instead of 26; 1 throughout a 30 s scene). The extra
  2-3 came from skipping scenes every ~1.5 s inside the 2 s render window, so the window is now 0.5 s. One brief
  "OFF (Eve reads as not rendered)" at load. Exit crash again at UE4SS.dll+34a69a (same signature as before).
  Suspect for the exit crash: no destructor, so hooks may still fire into the deleted mod after uninstall_mod.
  2026-11-26: exit "crash" is silent (Alt+F4, no crash-report window for the user): UE4SS only writes a dump on shutdown.
  Cosmetic; fix only if it proves to be ours (hooks firing after uninstall_mod).
- 2026-11-26 v0.36 CONFIRMED in game: exactly 1 partner throughout (fast skips + Leito 367 x3); Leito Missionary 3 breast
  shake gone (it was the ghost partners). Press there: hips 2-3 cm steady, R breast up to ~4 cm per thrust.
- 2026-11-26 public UE4SS check (release blocker): main.dll imports 65 UE4SS symbols.
  v4.0.0 (latest, 2026-11-12): all 65 exported; CppUserModBase vtable and data members unchanged (v4 only adds
  non-virtual register_on_* / dispatch_* with an external dispatcher map, and CppMod still calls the virtuals) -> loads
  in principle. v3.0.1: 14 missing (on_cpp_mods_loaded, Lua/UI virtuals, UStruct::FindProperty/ForEachPropertyInChain,
  RegisterEngineTickPostCallback, IndexToObject/IsPendingKill, register_keydown_event) -> will not load.
  Unproven: whether public v4.0.0 runs on Stellar Blade at all (the installed build is a private SB build with its own
  signatures), and runtime struct layouts. Needs one in-game test with v4.0.0 installed.
  The installed "private" UE4SS is the Nexus mod "SB-UE4SS 1.3" by RevOGUwU (Vortex deployment record: source
  "RevOG SB-UE4SS 1.3" deployed UE4SS.dll, dwmapi.dll, UE4SS-settings.ini); it reports v3.0.1 Beta, Git SHA 08a0733.
  SBCollide is built against exactly that DLL, so a release can list it as the requirement: no public-UE4SS test needed.
- v0.37 (2026-11-26): review round 1 fixes (report: side-session notes sbcollide-review-1.md).
  B1 hotkeys only set an atomic request; applied on the game thread at the next actor tick. B2 Eve bone rebuild restores
  participant springs before dropping them. R1 hooks registered with the id-returning overloads and unregistered in
  ~SBCollide; keys via the mod's own register_keydown_event (removed by ~CppUserModBase). R2 Eve off screen -> keep the
  last partner set. R3 a Part is set up again when its SkeletalMesh or AnimScriptInstance changes; rejections expire after
  5 s. R4 SepSolver::Op holds its bones by value (test_fit covers copy + mirror); findPartners reserves (no Part copies).
  N3 config rejects nan/inf/negative; N6 shadowed `k` renamed; ModVersion 0.37. Deferred nits: N1, N2, N4 (dead keys),
  N5, N7. Installed, untested in game.
- v0.38 (2026-11-26): review round 2 fixes (report: side-session notes local_f2553b9f-.../sbcollide-review-2.md).
  B1 main.dll is pinned (GET_MODULE_HANDLE_EX_FLAG_PIN): UnregisterCallback only invalidates, UE4SS's GC destroys the
  std::functions seconds later and their code must still be mapped. R1 rejections are keyed on the SkeletalMesh pointer
  (retried only when it changes) instead of a 5 s timer that re-set up hair/outfit components every 5 s. N1 a Part whose
  press instance died is set up again; N3 test asserts ops exist; N4 pickEve skips dead actors. Deferred: N2, N5.
- v0.39 (2026-11-26): review round 3 VERDICT OK (report: side-session notes .../sbcollide-review-3.md); review loop done
  (rounds: 1 = 2 bugs + 4 risks, 2 = 1 bug + 1 risk, 3 = OK). Applied its one risk: tick() restores partners' pressed
  springs whenever Eve's own press is unmapped (stage change re-links her graph). Accepted nits: find() between poseEdit
  and restorePose (one frame), the pin keeps the old main.dll on a UE4SS hot reload (after a rebuild, restart the game),
  readShapes caches empty results. Installed, untested in game.
- v0.40 (2026-11-26): release defaults + cost timing. One CFG_DEFAULTS text (all 28 keys, tuned values, separation = 1,
  log = 0) written whole on first start and equal to Cfg{}; no more appending blocks to old configs (missing keys keep
  Cfg{} defaults); dead max_arm_deg / max_leg_deg dropped. Per-frame cost: the tick-pre body (press + scans), the late
  ticker edit and the restore are timed into frameMs, folded per frame at EngineTick post; the 1 Hz status line (log = 1)
  prints "cost X ms/frame (max Y)". Fit-failure diagnostics stay on at log = 0 (once a minute, prefixed WARN).
  Release zip ships no config.txt. Installed, untested in game.
- v0.41 (2026-11-26): review round 4 fixes (report: side-session notes .../sbcollide-review-4.md). B1 `enabled`
  (Ctrl+Shift+F7) is now the master switch: separation and the partners' pose-edit press stop too (it only gated the
  spring press, so an F7 comparison showed almost no difference). R1 the cost line prints from EngineTick post every
  second ("cost X ms/frame (max Y) over N frames, collisions on/off"), independent of the press state; window reset every
  second even at log = 0. N1 a recreated default config refreshes the hand radius; N3 the spring-map line logs only when
  it changes (or log = 1); shapes/*.json dumps only with log = 1; N5 ModDescription; page: F11 / strength wording, debug
  keys F8 / F10 listed. Installed, untested in game.
  Review round 5 (v0.41 diff) VERDICT OK, 3 nits (header comment fixed; accepted: solver state kept across an F11
  toggle, cost line's "collisions on" ignores F11). Final review done: rounds 1-3 (v0.36-v0.38), 4 (v0.40), 5 OK (v0.41).

v0.41 in game (2026-11-26): works (partner found, soft press, F7 on/off toggles, cost line every second). Exit dumps: still
written on quit, but every dump since 2026-11-20 (before SBCollide existed) crashes in the same UE4SS.dll function (+34a69a /
+34a76f), so it is UE4SS's own shutdown, not this mod: dropped from the page's known issues. Cost: ~0.03-0.15 ms/frame steady,
but a 50-70 ms spike every 2 s in scenes (11-18 ms outside, also with F7 off) = find(): two UObjectGlobals::FindAllOf calls,
each walks every UObject and its super chain by FName. Fix idea: keep Eve while eve.ok(), take partner candidates from the
actor tick callback (one frame of ticked actors, components via RootComponent / AttachChildren) instead of a global scan.
v0.42 (2026-11-26, installed, untested): find() no longer scans GUObjectArray. pickEve keeps Eve while she is alive and
player-controlled (FindAllOf only after a level change); partner candidates = actors seen by the actor tick hook during one
frame (collect flag, processed in EngineTick post), their components walked from RootComponent via AttachChildren, root
within participant_cm + 3 m. Ceiling: an actor with ticking off is never a partner. Startup line now ends "scan true <off> <off>".
Check in game: cost line max should drop from 50-70 ms to a few ms; partners=1 still found in a scene.
v0.42 in game (2026-11-26): no spike (max 3-4 ms, one 31 ms at load) but partners=0 in every PEFA scene: PEFA partners
(AnimSingleNodeInstance actors) do not go through the actor tick hook. v0.43 (installed, untested): candidates from
GameplayStatics::GetAllActorsOfClass(Actor) (world actor lists only; result freed with FMemory::Free), unattached roots
distance-checked via RelativeLocation (no call), attached ones via K2_GetComponentLocation. Startup line "scan true ..".
v0.43 in game (2026-11-26): still partners=0 (slots 369-374, ~2 s each); max 3-11 ms, avg 0.135 ms. PEFA attaches partner
actors to Eve's mesh (main.lua K2_AttachToComponent), so the actor-root distance filter is out. v0.44 (installed): walks every
actor's attachment tree, distance-checks each skeletal component itself, and logs (log = 1, on change) "scan: N actors,
M skeletal meshes, K within X cm, R rejected" to see where partners drop out. Note v0.41 also took ~20 s to find Adam.
v0.44 in game (2026-11-26): scan reaches the partner (slots 343 / 352: "2 within 200 cm") but none becomes a participant;
fast (avg ~0.1 ms, max 6 ms, 27 ms at load). 13k actors / 150 skeletal meshes in the level. v0.45 (installed): log = 1
prints "skip <mesh> of <owner> (<class>): <reason>" once per component and reason (dead / not rendered / setup failed ...).
v0.45 in game (2026-11-26): skip lines show only the genitals SkeletalMeshActor and ExorbicScenes ModActors (fewer than 5
shapes); the partner body never appears. Cause (PEFA main.lua "actor" rows): PEFA detaches the partner's BODY mesh from its
actor and attaches it to Eve's mesh, so it lives in Eve's attachment tree, which the walk skipped. v0.46 (built, -NoInstall:
game was running): walks Eve's tree too (her own parts are skipped by the outer == Eve check).
v0.46 in game (2026-11-26): fixed. Adam found at scene start (participant line 0.1 s after the slot loaded, again on the next
slot), partners=1 for the rest; in-scene cost avg 0.25 ms/frame, the 2 s scan frame ~4-5 ms (was 50-70 ms in v0.41).
Exit dump unchanged (UE4SS.dll+34a69a, UE4SS's own). Page performance line filled. Possible later trim of the 5 ms: walk
only actors near Eve or cache the tree per actor; not needed now.

### v0.47 (2026-11-27): 5-agent round (notes: plugin/SBCollide/notes/, BRIEF.md + agent-*.md + audit-observability.md)
Built (main.dll, -NoInstall), NOT installed, NOT tested in game. test_fit / test_press / test_obs pass; tune/harness.py PASS vs v0.46 baseline.
- Solver (agent 1): fingers join the hand push (SepParams finger_w 1, finger_r 1.6, finger_max 0.7; pin_reach_cm 99 = off; they are struct
  defaults, not config keys yet); two_bone straight-limb reach bug fixed; hitCap no alloc. Offline: overlap 59418 -> 57790 (-2.7%), worst scene
  CrabUnder +1201 -> +1316 (gate +10%), 37 scenes worse (was 36). Stricter variants gain up to 9.4% but break the held-out / worst-case gate
  (capsules are Eve-sized, Adam's real skin differs). Real fix needs Adam's own shapes (agent 4's shape_fit may help: untested).
- Harness (agent 2): `python tune/harness.py --baseline tune/out/baseline_agent2.json` = all 253 scenes in ~9 s (tuner 8.4 h -> ~14 min); held-out split;
  the old metric cost 100 s/scene in Python. Unbounded tune drifted (shape_pad 25): do not ship; bounded tune not run yet.
- Perf (agent 3): time-sliced partner scan (<=0.5 ms/frame), tick hook early-out for non-Eve actors, SpringBone offset cache, attach trigger, idle fast path,
  2 ms budget guard, `cost detail` line (log = 1). Savings are call counts, not measured ms.
- Press (agent 4): damped-spring press (press_spring), per-participant shape fit (shape_fit), creature profile (creature_profile), pair-ignore table (empty). Keys default 1; 0 = v0.46.
- Observability (agent 5): own SBCollide.log, identity line + UE4SS.dll hash warning, health/state lines at log = 0, waiters, guard() + breaker, test_obs.
Open: proposed README "If something goes wrong" text in notes/audit-observability.md is NOT yet in release/ or nexus/; no 0.47 zip made.
