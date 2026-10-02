# Native verification: 2026-10-02

Native Kenshi now loads the disposable test save and submits stereo game images
through the explicit OpenXR simulator. The authorized normal Steam restart
resolved the earlier Steam API initialization failure. This is a development
checkpoint; the game is not ready for a claim of complete VR acceptance.

## Eye-camera and movement closeout

The measured human-male camera now follows a landmark derived from the native
appearance-morphed eyelid region. The source `narrow_eyes` membership survives as
owned metadata; final topology, rigid Head weights and noncollapsed bounds must
validate before the native Head skin transform places the landmark. The old
camera used the Head pivot, which is below and behind this anatomical region.
The measured correction is approximately 9 cm upward and 10 cm forward.
No asset coordinates, replacement geometry or arbitrary eye offset are embedded.
Other bodies without the validated source region retain an explicit Head fallback.

PID 51736 verified native readback and matched before/after final-eye captures
with the same HMD pose. The previous broad torso-interior strip is absent in both
eyes. Camera-only diagnostics retain the intentionally unmasked native head;
deep-down tracked captures show connected chest/clothing rather than justifying
further body removal. The eye candidate adapter SHA256 was
`199BEDF388DC30AA5527D2B4FE5FDC0534DE65C03A22D93BE8B43C68B8309520`.
Later movement/grip source changes are not identified by that hash.

The subsequent head-motion take retained 118 joined pairs over 30.296 seconds.
All pairs were reviewed across the team. Diagnostic sampling averaged 3.86
pairs/second, so it cannot establish full rendering cadence or motion latency.
A hard atmosphere/fog band appeared in both eyes, including sample 39 at
frame 24546. An intermediate capture was smooth after SkyX and first showed
the band in `Deferred_AtmosphereFog`. That pass used the widened center-camera
ray; it now reconstructs radial depth along each eye's ray before the native
fog equations. Both-eye synthetic checks cover zero-depth sky and finite
geometry, and disabling the correction fails the regression.

The corrected host (`35B1800B...34F1C8E`) and adapter
(`B036E3B9...814224D3`) removed the band in both eyes at the reproduced head
pose. A subsequent 119-pair, 30.282-second head sweep was reviewed across the
team with no recurrence, blank world, or former broad near-camera skin strip.
This supersedes the fog blocker for this scene and sampled motion only.
The take sampled 3.90 pairs/second, had a maximum 422 ms sample gap and three
missed sampling deadlines; it does not establish continuous frame performance,
latency, physical-headset acceptance, or grip quality. Private evidence is in
`local/reviews/20261002/closeout/release-fog-fixed-pose` and
`release-fog-fixed-head-motion`, including the integrated visual review.

PID 31048 repeated the native standing/stealth check with the anatomical-eye
candidate above. With simulated HMD height fixed at 1.7 m, the measured anchor
changed from 1.94235 m standing to 1.12651 m in stealth and back to 1.94289 m.
Lowering the simulated HMD to 1.3 m and restoring it to 1.7 m during stealth
left the tracking origin exactly unchanged in all three joined captures.
This extends the earlier Head-pivot posture result to the eye landmark; it is
a bounded transition check, not a continuous 30-second or physical-headset pass.
The private record is `posture-eye-31048.json`, with the
`release-eye-posture-standing`, `release-eye-sneak-settled`,
`release-eye-sneak-lowered`, `release-eye-sneak-restored` and
`release-eye-stand-restored` capture directories and
`native-31048-beforegripfix.log` under the closeout evidence directory.

The native movement consumer multiplies `setDirectMovement` by its desired-speed
limit and timestep. The adapter previously supplied velocity, applying speed
twice; it now supplies dimensionless stick gain and leaves native movement rules
intact. Component tests cover gait/posture, native units, 30–120 Hz cadence and
invalid/overflow values. PID 2424's bounded open-path pulse, 1016 ms with stick Y
at 0.5, moved 9.41211 native units (1.10083 m), close to the expected 1.103 m.
In a separate 1016 ms full-stick pulse into an observed wall, native feet X
remained exactly 286.76563 while Z moved from 66.99243 to 68.57324, showing
tangential sliding rather than passage through the wall. Feet Y changed from
1551.20874 to 1551.28760. A one-second back-away pulse then reached
(261.68359, 1543.28064, 66.79468); that position remained unchanged in multiple
later native logs. This establishes bounded wall refusal, slide, back-away and
stopping for this fixture. Doors, stairs, slopes, broad traversal and physical
comfort remain unverified. The retained `native-2424.log` records the wall
pulse at native ticks 55752218–55753234 and the subsequent stable feet positions.

Private evidence remains in `local/reviews/20261002/closeout/`, including
`release-eye-before`, `release-eye-after`, `release-eye-camera-only`,
`release-eye-deep-down`, `release-eye-head-motion` and
`release-movement-fixed-before`/`release-movement-fixed-after`.
The hand-closure candidate remains off by default; its later bounded native
visual result is recorded below.
Physical headset acceptance, broader race/clothing coverage and a complete
feature video remain pending. This checkpoint is experimental, not a release.

## Later integration and posture correction

The overnight batch now builds with nine passing CTest cases, the VC100 native
rig fixture, 17 source/launch tests and 40 recorder tests. A fresh 240-frame
synthetic simulator run passed expanded controller input and both-eye output.
The working source and all four preceding commits passed the source audit.

The vanilla fixture `okvr-test-vanilla-20260905` was relaunched as PID 31960
at `2026-10-02T14:02:21.8459590Z`. Its host SHA256 is
`E26089DFCF5ED35032421018909F746E1F3B40198780CCE389866C87CAFDCCDA`
and adapter SHA256 is
`349240E80D90846B05FBDAB0EE1E762D8E89468CF2A2F9A592BAFBD9962C89BA`.
These identify this posture build, not later release work.

Native SNEAK-button clicks with the HMD held constant now change the measured
camera anchor from 1.84950 m to 1.04724 m, then back to 1.84963 m. The complete
native horizontal head displacement is retained. The anchor averages a bounded
native observation window and blends over 300 ms; subsequent same-stance bob
does not recenter it. A separate simulated HMD lowering/restoration of 0.4 m
during sneak preserves the native tracking origin. Both eyes were retained.
This is spot verification, not complete temporal or physical-headset acceptance.
Prone/crawling, ragdoll, initial crouched anchoring and same-object proportion
changes remain outside the measured standing/stealth policy.

Private evidence is in `local/reviews/20261002/closeout/`. The first launch,
PID 37652, used an older modded fixture and was deliberately stopped; its
`initial` and `inspect` captures do not support the vanilla comparison.
Several later button attempts hit the SNEAK rectangle's boundary; its observed
native center at pixel (1006,663) completed the standing return. Labels on an
attempt directory describe intent; the joined metadata and native logs establish
the outcome. No UI-regression claim is made from those missed targets.

The preceding PID 36028 exited with `0xC000041D` when the previous chat was
interrupted. Its exact cause is unproven. Both its log and exit record are
retained under `closeout/prior-session/`.

This posture build still showed body interior in both eyes; the later measured
eye landmark above addresses that camera-origin defect. Its standing/stealth and
simulated physical-head-height observations remain bounded evidence from this
earlier Head-pivot build. Broader weapon hand closure, complete gameplay/recovery,
matched performance and headset acceptance remain open.

## Verified observations

The private native session with PID 36160 started at
`2026-10-02T12:37:17.6867382Z`, using bridge ABI 10 and 1280-by-720 final eyes.
Its staged host SHA256 was
`FF9F8646327C6E708C64D75BF30513C73ECB52BFEC966D39CDE663E8D1F7361D`
and native adapter SHA256 was
`83876D76C6FFEFD5E330A3D9F1E7B6B376F65821A8E956698169D5ED7321661F`.
These identify the recorded build, not subsequent source changes.

- Native inventory opens and closes through simulated controller button edges.
  Both final eyes contain the game world and its live inventory pixels.
- A right-controller ray hits the visible left-wrist HUD. A fresh left squeeze
  enlarges its physical width from 0.34 to 0.80 metres; release restores it.
  Both eyes were inspected for the hover and inspection poses. These individual
  transitions do not establish sustained reading or all GUI interactions.
- A 30.078-second wrist take retained 64 joined eye pairs, with each of five
  phases represented: reachable movement, extending reach, clamped reach,
  returning reach and independent head/controller movement. Thirteen designated
  clamped samples measured left-hand reach corrections above five centimetres,
  with a maximum of 0.1951 metres. All controller actions were neutral.
  Capture lineage, duration, applied poses and retained image hashes passed.
  Sampling averaged 2.095 pairs/second with a maximum gap of 1.078 seconds;
  these diagnostic samples cannot establish rendering cadence or dropped frames.
  Physical headset behavior and loaded module memory hashes were not verified.

The first motion attempt stopped after 44 pairs on a controller acknowledgment
timeout. The recorder now permits at most two re-deliveries of the same command
sequence for complete, explicitly neutral absolute local poses. Held, partial,
unknown and nonfinite action commands never retry. A matching success
acknowledgment and a joined capture with the applied pose are still required.
The successful take used one such retry. Failed transport details survive
cleanup, and both attempts retain their original evidence.

Private evidence is under `local/reviews/20261002/native-proof/`, particularly
`pid-36160-wrist-hover`, `pid-36160-wrist-inspect`, `pid-36160-wrist-release`,
`pid-36160-wrist-motion-retry` and `pid-36160-performance-baseline.json`.
Owned game pixels, geometry, dumps and reverse-engineering artifacts remain
excluded from source archives.

## Bounded native hand-closure result

The default-off `-RigHandCurl` candidate now passes visual closure on the measured
human-male body with an Iron Club. PID 47496 used host SHA256
`35B1800B31409985C7D50E71DA8575C40664C7487C75EFA3C994CE20B34F1C8E`
and adapter SHA256
`9A6939DC75E7CA0C6A52FCB3609304CD47CC78790D36783CC30106BFA368EC20`.
These are staged-file receipts; the capture reporter does not independently hash
loaded module memory.

Both eyes in the 118-pair, 30.109-second head sweep retained curled fingers,
thumb/shaft and palm contact, and the connected wrist. All 15 contact sheets and
three full-size stereo samples were reviewed, including the closest sampled head
orientation to the earlier failing pose. The subsequent arm sweep retained the
grip across 100 pairs over 30.078 seconds; the team reviewed all pairs plus
full-size samples at the largest right reach clamp. No return to open fingers,
gross hand/weapon separation or wrist seam split was observed in these views.
The right arm was reach-clamped by 15.164–16.628 cm in the head take and
15.176–28.559 cm in the arm take. Gameplay hand/weapon readiness remained false
through those takes, so this validates visible closure under clamping, not combat
arming or controller reach accuracy. Sparse sampling averaged about 3.9 and 3.3
pairs/second respectively; it does not establish continuous compositor behavior.

The failed earlier candidate required the weapon tag's direct owner to be the
right wrist. Native logs instead identify `Bip01 Prop2`, handle 29, beneath
`Bip01 R Hand`. The correction verifies that bounded skeleton ancestry while
retaining current-item, body, node and tag identity checks. Its frame-joined logs
report verified attachment and full closure even when reach readiness is false.
The earlier open-finger takes remain negative regression evidence.

At zero squeeze, sheath capture frame 21648 shows the right hand reopening and
no current weapon; redraw frame 26151 restores a gripped Iron Club in both eyes.
Earlier matched raised-hand captures also show actual free-hand squeeze closure
from the source geometry. These establish bounded open/close and sheath/redraw
behavior; unequip, body replacement, tracking loss/recovery, every weapon family,
clothing, other body proportions and physical-headset acceptance remain open.
The candidate remains experimental and disabled by default.

Private evidence is under `local/reviews/20261002/closeout/`, particularly
`release-propgrip-clamped`, `release-propgrip-head-motion`,
`release-propgrip-arms-motion`, `release-propgrip-sheathed` and
`release-propgrip-redrawn`. The head and arm review JSON records preserve the
scope, capture identity and limitations. Native mesh pixels and geometry are not
part of the source archive.

## Failures and remaining work

The initial camera's vertical-only Head anchor and later full-vector Head pivot
both exposed torso/clothing interior. The posture and anatomical-eye corrections
above supersede those defects for the measured fixture. Prone/crawling, ragdoll,
initial crouched anchoring, same-object proportions and physical-headset body
alignment remain unresolved. Standing/stealth and independent head-height
evidence must retain the build identity rather than imply every later candidate
has repeated the full test.

The unchanged baseline still draws the Iron Club with open fingers. The opt-in
closure result above supersedes that defect only for its tested fixture. The
loaded stock skeleton has 30 bones and no finger chains. Source face-pose
membership does not supply hand animation; a clone observed after native
morphing has its pose records removed. An animation metadata enumeration crashed
one diagnostic process and was removed. The closure candidate instead derives
digit branches from validated final native geometry and changes only owned draw
streams. Unsupported topology and formats retain the native draw; they do not
inherit the human fixture's visual acceptance.

An earlier 4K session recreated XR swapchains after a resize and reset its
submission counter. That motion take correctly failed continuity validation.
Resize recovery acceptance remains open.

The retained pre-optimization 500-frame timing sample measured CPU render/submit
median 15.496 ms, GPU timestamp-span median 23.716 ms and full-cycle median
23.813 ms, approximately 42 Hz. This exceeds the 11.11 ms budget for 90 Hz.
GPU timestamps include idle time between CPU-enqueued commands and are not
active GPU utilization. Capture readback and audit I/O must be excluded from
performance samples. A later quiet sample from PID 51736 covers 1000 contiguous
frames, 22001–23000, with frame timing enabled and sparse captures outside that
window. CPU render/submit mean/p95 were 7.784/8.724 ms; GPU timestamp span
7.979/9.022 ms; full cycle 10.955/12.171 ms, with cycle p99 17.173 ms and maximum
54.550 ms. This is qualified native timing evidence, not sustained 90 Hz, active
GPU utilization or an attributable before/after optimization comparison.

Controller-directed turret aiming/firing is not implemented. The existing
controller ray opens a real object's native context menu for mount/dismount
orders. While mounted, personal-weapon and direct-movement control stop and
native turret updates continue. No verified override preserves the native
aim-alignment, reload, ammunition, power and firing-cadence guards. The next
prerequisite is an actual mounted operator trace through the existing opt-in
passive audit; no mounted Hub fixture or turret location has been established.
The private handoff is `closeout/turret-discovery-review.json` and the retained
turret contract evidence. A null-target shot shortcut is not a verified substitute.

Weapon-family coverage, melee damage,
crossbow ammunition/reload, traversal, dialogue, complete shadows, all blocking
menus and recovery transitions still require native tests and fixes. The
[acceptance matrix](acceptance.md) remains the complete gate. Physical comfort,
headset optics, controller alignment and actual vibration require headset testing.
