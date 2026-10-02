# Spatial native UI

The requested layout puts Kenshi's bottom HUD on the left forearm. Inventory,
stats, dialogue and other native windows appear as separate panels in front of
the player. Floating panels retain their world position until the native window
closes. B does not dismiss them.

The right controller points at the left-arm display. Either controller can point
at floating windows. Trigger operates native widgets, including item dragging;
primary performs the contextual mouse action. Grip moves a floating panel in
position and orientation; releasing it anchors the panel at that location.
Native X/Y inventory and stats shortcuts remain available. Dialogue shortcuts
are consumed by dialogue rather than also opening a menu.
Outside dialogue, right stick click toggles native pause. B draws or sheathes
an owned equipped weapon when gameplay owns the input.
The forearm mount is always left-handed. Its hover and click ownership both
belong to the right controller; the left controller cannot click its own mount.
Losing the left-arm pose hides the display and releases any held widget action.
To read the HUD more closely, point the right controller at it and squeeze the
left grip. Hold to enlarge the display; release to return it to forearm size.
The enlarged display keeps its orientation and native controls. Looking away
with the pointer while holding the grip leaves it enlarged until release.
Native inventory, dialogue and pause shortcuts do not also fire while a pointer
owns the UI interaction.
Draw intent survives dropped or stale UI packets; combat and locomotion input
still cancel immediately through their existing freshness checks. Explicit
sheathing, equipment removal, changed character, lost controller tracking or
lost XR focus ends that intent. A temporary model rebuild does not sheathe it.

## Implementation

The VC100 adapter identifies visible MyGUI roots and publishes bounded, pointer-free
surface descriptions across bridge ABI 10. The bottom HUD root receives its own
layer node so it can be captured separately from other shared-layer widgets.
Per-node draw scopes select independent GPU textures. Each native draw is issued
once. Cropped panels use a separate stereo UI depth pass followed by a color
pass, each drawing six vertices into both final eyes. The nearest panel rectangle
wins, matching geometric pointer selection even when creation IDs have the
opposite order. Overlap and moving a farther panel in front have GPU regression
coverage in both eyes. The native world still has one stereo traversal.
Capture targets are reused and retired after inactivity.
No CPU image transfer is used except explicitly requested diagnostic capture.
Drag previews and tooltips use their owning panel's pixel scale and placement.
The drag icon's position comes from the VR hit rather than the game's desktop
mouse sample; its texture remains the native item image.

Pointer coordinates map through each crop into the game's native widget space.
Hit testing is restricted to the chosen root, allowing two windows that overlap
in native screen coordinates to be operated independently in 3D. A continuous
item drag retains its controller and mouse capture when entering another panel.
Lost tracking, focus, stale input or closed windows release owned input. No OS
mouse or keyboard injection is used.

Floating transforms are stored in absolute game coordinates. They are converted
back into tracking space using the current render frame's origin. The left-arm
display joins the current image, input and native wrist publication. Its pose
uses the solved wrist and the original calibrated controller wrist reference,
captured before two-hand support and arm clamping, to preserve the grip mount's
axis calibration while following the rendered hand. Missing or malformed source
poses hide the display; they cannot fall back to a raw or previous render pose.
Interaction uses fresh right-controller aim against the last rendered display
surface, pose and physical extent, and waits for valid publication before
accepting wrist hits. Inspection changes the width from 0.34m to 0.8m for the
next rendered image without moving the mount or changing the native crop.
The left grip must begin with valid tracking and a fresh squeeze while the
right ray hovers the display. Held recovery, an existing drag, floating windows
and loss of focus or the HUD-arm pose cannot start or retain inspection. Each hand
requires tracked neutral before held buttons or grip can recover after tracking
loss. The mount offset is a calibration value; it is not evidence that the
current arm mesh is correct.
An idle HUD or open inventory does not block walking. Pointing at or manipulating
UI temporarily reserves the relevant actions; dialogue and modal game states
retain their normal restrictions.

## Verification boundary

Automated checks cover crop mapping, input cancellation, cross-window drag,
world anchoring under translation and rotation, grip movement and release,
native-window lifetime, independent GPU capture and stereo composition.
These checks do not establish in-game widget ABI correctness, wrist readability,
physical headset alignment, all native window classes, or playable hands/weapons.
Those require current final-eye captures and interaction tests in the game.

## Reference observations

The author's [Kenshi VR Mod trailer](https://www.youtube.com/watch?v=cn_Zv_rzUpE)
was visually sampled in the browser. Around 0:15 it shows native inventory and
loot grids with the bottom HUD; around 0:25, construction geometry; around 0:50
to 1:05, melee encounters with a visible blade and simple hand geometry. These
samples do not prove every weapon or interaction works. The arm layout above
is the user's requested design, rather than a claim about the trailer.

The [author's mod page](https://www.nexusmods.com/kenshi/mods/2114) describes
controller UI and physical melee and lists limitations, including ranged
weapons. Static inspection of the supplied x64 DLLs supports a feature inventory,
but does not recover a buildable original project or prove runtime behavior.
Private binary analysis remains outside the source package.
