# Rendering contract

The target is Windows x64, D3D11 and OpenXR. Single-pass stereo means one game/scene traversal for both eyes. Kenshi's deferred lighting and postprocessing still require multiple GPU stages.

## Working prototype

The simulator probe obtains one OpenXR swapchain with two array layers. One instanced draw writes distinct eye transforms using `SV_RenderTargetArrayIndex` in the vertex shader. Both projection views submit the same swapchain with array indices 0 and 1. Images are rendered directly; the frame path performs no per-eye texture copy or CPU image readback. Optional final-frame captures deliberately perform readback for inspection.

Geometry is uploaded once into an immutable buffer. A 272-byte constant block updates both view-projection matrices and both tracked hand transforms. Eight asynchronous query slots measure GPU work without blocking on query completion. The prototype requires `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer`; unsupported hardware fails explicitly.

Sources: [Microsoft D3D11 options](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_feature_data_d3d11_options3), [OpenXR specification](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html).

## Kenshi integration

Held rigid items use the game's authored skeletal tag point, composed with the
body's scene-relative transform after the tracked bones are published. A new
item's scene node may still contain a temporary placement transform, so it is
not a valid source for a wrist-to-item offset. The adapter explicitly refreshes
the moved node's world matrix and culling bounds before rendering, then restores
the native node state with the rest of the rig transaction. Gameplay receives
the same item pose in absolute game coordinates.

The DXBC converter is a tested building block. It generates a geometry shader
from the original vertex output signature, copies each triangle to two eye layers,
and applies the equivalent eye transform for world draws. Affine camera/origin
transforms cancel before inversion of the projection, avoiding precision loss
from inverting a projected matrix at large native world coordinates. GPU sky
coverage checks include the observed elevated scene origin and a translated,
rotated origin. Screen-space draws keep
their clip coordinates. Original vertex work executes once per original vertex
invocation; the geometry stage duplicates primitives on the GPU. Actual game
cost must be measured before choosing the final stereo path.

Pixel variants convert 2D sampling to array sampling. A per-draw mask chooses the
eye layer for stereo resources and layer zero for shared resources. Original mip
selection, 2D dimension semantics, resource swizzles and immediate-constant bits
are preserved. GPU tests check these operations and separate depth occlusion.
The installed corpus passed GPU creation for all 143 compilable programs.
Triangle geometry and 32 texture slots are the current conversion scope;
programmable-offset gathers, existing geometry/tessellation stages, clip/cull
distances and broader resource types need explicit adapters. The converter is
connected to the game's draw calls, with unsupported frames rejected explicitly.

The pixel variant must use the eye register/component reflected from its producing
geometry shader. Original varying registers and masks are checked on both sides
of the generated geometry stage. Cache pixel variants by original shader, this
binding and the deferred-lighting depth policy.
Choosing an eye register from the pixel shader alone silently selected the wrong
layer for a no-input pixel shader; the GPU regression now covers that case and
texture slot 31. Unused pixel signature entries are removed when they occupy the
eye input, and rasterizer front-face inputs are relocated. Used varying collisions
still fail explicitly. GPU tests exercise both supported collision cases.

The installed game's compositor definitions show geometry buffers, lighting, water, fog, particles, HDR and GUI stages. A correct port must carry the eye index through the affected render targets, depth targets, shader resource views and postprocessing samples. Replaying the full compositor twice would violate the requested design and is not included.

The native plugin hooks compositor/workspace calls and discovers the DXGI swapchain.
Supported frames render into two-layer color/depth resources. One GPU array copy
transfers the final image into OpenXR, and one layer copy updates the desktop
mirror. The separate synthetic probe's zero-copy path is not the game's copy cost.
Public OGRE exports are resolved through an opaque x64 interface; no STL object or
allocator crosses compiler runtimes. KenshiLib calls use a separate VC100 adapter.
Its bounded render audit has recorded loaded-game scene/quad targets and shaders.

MyGUI binds directly outside object scopes, so vertex-program binding observations
route its draws into a dedicated surface. Panels and gear use two vertex
instances per draw on devices with vertex-stage array indexing. The geometry
stage provides the fallback. Both routes share the depth prepass, projection
and eye indices. Ray interaction uses that panel's same pose and
dimensions. A neutral surround is used for menu-only frames; the desktop mirror
must never become its own menu background. XR and native GUI consumption start
after title-screen construction, because construction-time renders can rebuild fonts.

Native frame captures also showed that Kenshi issues its main deferred light
outside compositor scene/quad scopes. The observed `Deferred_VP` plus
`Deferred_MainLight_*` programs therefore receive an explicit screen-pass route;
local light volumes receive the world route. Leaving the main light shared made
it sample flat geometry buffers after geometry writes had moved to eye arrays.
Shadow construction remains shared.

The native deferred-lighting shaders discard normalized radial depth below
`1e-5`. At the installed game's 120000-unit far plane and 8.55 units per metre,
that excludes geometry within about 14 cm, even though the VR near plane is 3 cm.
Actual geometry-buffer captures showed valid near head/hair triangles in this
range while the lighting output retained earlier-frame pixels. The five known
lighting programs now reject only non-positive depth. A bounded DXBC adapter
requires the observed subtraction/comparison/discard sequence, including the
independent multiply scheduled by three variants; unknown forms fail explicitly.
GPU tests retain empty background and distant geometry while lighting near
surfaces. This fixes stale lighting, not the visibility of the player's head.

The same captured lighting pass exposed stale native frustum rays: their far
corner ratios described a much narrower view than the custom VR projection.
The lighting adapter now reconstructs each sampled position from that eye's
projection and pose. Because native geometry stores radial distance from the
center camera, it intersects the eye ray with the corresponding distance sphere
instead of treating that value as eye-relative depth. Native camera-relative
lighting and shadow transforms then consume that reconstructed position. The
main light's depth output also uses the actual eye projection.

This adapter validates the reflected depth texture, matrix binding and bounded
reconstruction instruction sequence; unsupported forms fail explicitly. The
eye matrices belong to the current submitted frame. Tests compare reconstructed
pixel positions and depth against independent asymmetric, rotated-eye fixtures,
including a negative case using the stale narrow rays. The owned shader audit
checks all five main/local lighting variants without distributing their source.

The first-person camera uses a measured landmark from the selected body's final
native bind geometry. The source `narrow_eyes` pose identifies an authored eyelid
region; only its vertex membership is retained before the game removes pose
records during appearance morphing. The final body must preserve the source
vertex range and bind that region rigidly to the native Head bone. Finite,
noncollapsed bounds provide the landmark, which the native Head skin transform
maps into the current pose. No asset coordinates, vertex indices or arbitrary
metric eye offset are embedded in the implementation.

The factory can run on a loader thread, so it retains only owned metadata and
opaque final-body identity. Final vertex readback occurs once at the selected
render boundary through the native virtual buffer interface. Even a D3D11
shadow buffer can require mapping; calling a base buffer implementation directly
or reading it on the loader thread is not a valid substitute. Mesh identity,
resource name and record generation are checked before publishing the landmark.
Unsupported sources or failed measurements use an explicit Head-bone fallback.
Native verification currently covers one human-male fixture, not all races,
appearance changes or modded bodies.

Standing/stealth changes request a bounded remeasurement of the complete native
landmark, followed by a 300 ms blend. Same-stance animation does not repeatedly
move the anchor. The XR reference remains independent, preserving physical head
movement. Prone/crawling, ragdoll, initial crouched anchoring and same-object
proportion changes remain outside the measured posture policy.

Head visibility is scoped to the first-person view. The bones and
the original mesh remain intact. For the selected character's body and clothing,
the adapter builds a private index list from the native bone assignments. A
triangle remains in the eye view only when all three corners are weighted to
the retained skeleton, excluding the actual head subtree and skin blended into
it. Torso, pelvis and shoulder bridges remain connected. Original vertices,
skinning, materials and equipped item geometry are retained. The selected
character's hair is omitted from that
view. Unknown geometry falls back to native rendering and reports the failure.

The index list is selected inside the native renderable scope, with exception-safe
restoration and retained resource references. Shadow passes and other cameras
receive the complete original operation. No head or torso bones are shrunk, and
no shadow caster is disabled. Current-eye motion and visible shadow evidence
remain required for acceptance.

The center projection must be `getProjectionMatrixWithRSDepth()`, matching
OGRE's right-handed shader auto-parameters with D3D depth. The API-specific
`getProjectionMatrixRS()` can reverse handedness and cannot be combined with the
unmodified shader view matrix. This distinction is documented in the SDK's
`OgreFrustum.h` and the [OGRE projection API](https://ogrecave.github.io/ogre/api/1.10/class_ogre_1_1_frustum.html).

Remaining rendering work:

An earlier head-motion take showed a hard atmosphere/fog color band, first
introduced by `Deferred_AtmosphereFog` after a smooth SkyX output. The fog pass
now uses the same per-eye radial-depth reconstruction contract as lighting while
preserving the native fog equations and zero-depth sky policy. The corrected
candidate passed a matched native pose and 119-pair/30.282-second sparse head
sweep without recurrence. Broader weather/scene coverage and continuous motion
remain separate acceptance requirements.

1. Profile an actual game frame and classify eye-dependent targets versus shared shadow, animation, asset and simulation work.
2. Verify the implemented array targets, stereo shader variants and union culling in actual opaque/skinned scenes.
3. Correct and verify per-eye position reconstruction in deferred lighting, reflections, water, fog, transparency and postprocessing.
4. Verify the live GUI surface and matching pointer through every blocking menu and restore unobstructed gameplay.
5. Measure CPU traversal, GPU stage time and memory bandwidth on matched game scenes. Report simulator and game measurements separately.

## Acceptance

- Both eye poses, projection matrices, held-item transforms and layers must use the same predicted XR frame.
- No successful frame may contain one stale eye. An incomplete frame submits zero layers.
- Both eyes must show depth-correct occlusion and tracked motion; different images alone do not establish correctness.
- No CPU texture round trip in the shipping frame path. No resource rebuild, mesh search or shader compilation in steady-state frames.
- GPU measurements of the synthetic probe are not a Kenshi FPS prediction.

## Shadow method

Kenshi offers a warped map (`shadow mode=2`, its default) and cascades
(`shadow mode=1`). The warped map puts the camera at its corner and covers
about 45 degrees to each side of forward. An eye sees further than that, so
the map's edge shows as hard shadow boxes that follow the player. With
`cascade_shadows=1` (default) and experimental stereo on, the adapter selects
cascades as the renderer starts, in memory. `settings.cfg` changes only if the
player saves the options screen while VR runs. While the rig is active, the
camera's plain field of view covers both eyes so the cascades are fitted to
everything visible.

On 2026-12-23 a render dump showed `Deferred_MainLight_CSM` with the setting
still at 2, and thirteen views, nine in low sun, had no box edges. Cascades
issue more shadow draws (about 1,300 against 375 in one frame). Their cost in
frame time has not been measured.

## Private diagnostics

`run-game.ps1 -RigHandCurl` enables an experimental native hand closure
candidate. It identifies five connected digit branches from the selected
body's final bind positions and skin assignments, using the native wrist bind
axes. Coincident UV seams share inferred joint motion while original vertex
indices, skin weights, UVs and materials remain unchanged. Only owned copies of
the position, normal and tangent streams are substituted for that body's draw;
the same frame snapshot serves both eyes and shadows. Unsupported topology or
buffer formats retain the native draw. Squeeze controls tracked free-hand closure;
a verified native held weapon or tracked support grip requests full closure.
Weapon ownership follows the observed tag owner through bounded current-skeleton
bone identities, including authored prop bones beneath the wrist. Unknown parents
and cycles fail closed. Reach acceptance still gates gameplay readiness; it must
not open the visible hand around a verified native attachment. A free hand opens
on tracking loss; a still-attached native weapon retains its grip.
The launcher clears inherited enabling flags. The human-male Iron Club fixture
passed paired-eye closure review through sampled head/arm motion and sheath/redraw.
The candidate remains off by default pending broader bodies, clothing, weapons,
tracking recovery and physical-headset acceptance.

Eye and culling far distances preserve the native camera configuration. SkyX
sizes its dome from that distance; a shorter arbitrary cap clips the central
sky and exposes old HDR pixels. A two-frame GPU regression checks fresh sky
coverage without clearing colour, including the previous cap as a negative
control. Temporal history and native sky materials retain their normal policy.

`run-game.ps1` enables opt-in capture in `local/game-run/captures`.
Create `capture-request.txt` there to save both actual final eyes after submission;
`latest.json` identifies the process, frame, filenames and native readiness flags.
Readiness flags alone do not certify visible hands or a weapon.

Create `render-request.txt` to record one frame's draw routing and bounded raw
screen-pass inputs, outputs, original shaders and constant buffers. The capture
is capped at 24 unique screen-program pairs and 256 MiB. This readback stalls the
GPU and must not be used for performance measurements. Run
`python scripts/inspect-render-capture.py <capture-directory>` with NumPy/Pillow
to inspect supported buffer formats. These intermediate images are explicitly
diagnostic and must never substitute for final submitted-eye evidence. Captures
contain locally owned game data and remain outside public source packages.
