# Native verification: 2026-10-02

Native Kenshi now loads the disposable test save and submits stereo game images
through the explicit OpenXR simulator. The authorized normal Steam restart
resolved the earlier Steam API initialization failure. This is a development
checkpoint; the game is not ready for a claim of complete VR acceptance.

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

The body interior remains visible in both eyes after the head-vector correction.
The native head-bone origin is not yet a measured anatomical eye location.
Weapon hand closure, complete gameplay/recovery, matched performance and headset
acceptance remain release blockers; development is continuing against them.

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

## Failures and remaining work

The neutral first-person camera shows torso/clothing interior surfaces across
the view. A measured native head has a horizontal displacement relative to the
feet; the old camera retained only its vertical height. The source now retains
the complete measured character-relative head vector, without adding an
invented eye offset. A fixture verifies native facing, scene rebasing and the
current-head snap pivot. Native visual verification of this correction is pending.
Native posture changes, physical crouch and same-object proportion changes
remain unresolved.

An Iron Club draws and attaches to the native hand, but the hand remains open.
This fails weapon contact and closure acceptance. The loaded stock skeleton has
30 bones and no finger chains. The source male mesh reports 23 face-named poses;
names alone do not establish which vertices they deform. A clone observed after
native morphing has its pose records removed. An animation metadata enumeration
crashed one diagnostic process and was removed; animation availability remains
unknown. Pose-only observations then completed in a healthy loaded session.
No fabricated finger motion or replacement hand geometry was added.

An earlier 4K session recreated XR swapchains after a resize and reset its
submission counter. That motion take correctly failed continuity validation.
Resize recovery acceptance remains open.

The retained pre-optimization 500-frame timing sample measured CPU render/submit
median 15.496 ms, GPU timestamp-span median 23.716 ms and full-cycle median
23.813 ms, approximately 42 Hz. This exceeds the 11.11 ms budget for 90 Hz.
GPU timestamps include idle time between CPU-enqueued commands and are not
active GPU utilization. Capture readback and audit I/O must be excluded from
performance samples. Renderer caching changes pass their GPU regressions but
their native performance benefit remains unmeasured.

Controller-directed turret aiming/firing, weapon-family coverage, melee damage,
crossbow ammunition/reload, traversal, dialogue, complete shadows, all blocking
menus and recovery transitions still require native tests and fixes. The
[acceptance matrix](acceptance.md) remains the complete gate. Physical comfort,
headset optics, controller alignment and actual vibration require headset testing.
