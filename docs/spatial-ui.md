# Spatial equipment and controls

## Getting started

Raise either forearm and look at it. Use the other hand to point and press
the trigger. The cuff wraps around the forearm between the solved wrist
and elbow. The two sides have different controls.

| Where | Action |
| --- | --- |
| Blood dial | Open character stats |
| Food dial | Show or hide the original HUD, including squad selection |
| Reverse of either cuff | Turn the arm over for Home, Pack, Book and Pause or Play |
| At either shoulder | Start a fresh grip on that side and pull the backpack forward |
| At your chest | Grip and pull out the field journal with either hand |
| With a weapon drawn | The weapon hand does not reach for gear, so a backswing cannot open the pack or the book. The free hand still can |
| Talking to a trader | The trade case opens between you: your pack on the left, their goods on the right, with a price card |
| Conversations and orders | A slate shows the lines. Touch or point at one to choose it |
| On a loose panel, book or bag | Grip to move and turn it, tilt the same stick vertically to resize, release to pin |
| While gripping | Tap A on the right or X on the left to carry the object as you move and turn. Tap again to pin |
| Home or the journal's Recall windows | Bring the workspace back into reach, restoring default size and clearing carry |

Keep pointing at a cuff and squeeze the grip on the arm wearing it for a
more detailed reading. Release to finish. Wider exit angles keep the controls
active while you point. Lowering the arm or looking away disarms the controls
while the leather stays on the forearm. Neither hand can operate its own cuff.

Use the journal's tabs to switch sections or turn the pages at the bottom corners. It
reports live blood, hunger, limb condition and pause state. The rig spread
enables either cuff independently, changes reach and height, and switches
the book between carried and pinned. The choices last for the session.
If both cuffs are off, pull the book from the chest to bring them back.

## Packing

1. Pull the pack from your shoulder, or open it with Pack, X or a fresh
   squeeze near your left hip. Hold the side loop or release the grip to pin
   the bag where you can reach it. You can steady a pinned bag by squeezing
   either loop again. Use the other hand to pack while you hold or turn it.
   The same two-handed grip works for reading and turning the journal pages.
2. With a backpack equipped, its contents open on the right and the
   character's personal inventory on the left. Gear shows the worn slots.
   Without an equipped bag, the right side holds personal inventory.
   The case itself never adds storage to a character.
3. Touch a piece of gear or its retaining loop with either hand and hold
   the trigger to lift it. You can also point from a distance. The lining
   shows its occupied cells. The label gives the name, quantity and
   width × height. Grip moves the bag itself.
4. Move the object over the destination. The preview follows the end you
   picked up, even across differently sized compartments. Green **Fits**
   or **Stack** allows release. Amber **Return** leaves the source intact.
   Red explains a collision, boundary, slot, lock or capacity problem.
   If you picked it up by touch, bring your fingers back to the lining
   to place it. If you picked it up by pointing, keep using the pointer.
   Release outside, or press the same hand's primary button to cancel.
5. To go straight from a backpack to worn equipment, keep holding the
   trigger and aim at **Gear** for about half a second. The line fills,
   the flap turns and the item stays in hand. Aim at **Bag** to go back.
   This works even when the personal inventory is full. Move off the tab
   before turning again. Releasing on the tab cancels the move.
6. Use Stow to close the inventory. Full Menu exposes the original window
   for inspection and context actions. Pull at a shoulder to restore the bag.
   Use the 3D compartments for moves. XR left-click pickup of the selected
   character's desktop inventory icons is suppressed because Kenshi can
   resolve a desktop drag using an unrelated mouse position.

Every item uses Kenshi's original orientation and rectangular footprint,
including the empty space around an irregular mesh. An 8 × 2 sword needs
two complete adjacent rows in an eight-cell-wide bag. The thickness of
the rendered objects gives depth cues without creating a second layer of
capacity. The grip keeps the object at its pickup size during the transfer.
Tally tabs show the exact quantity. Up to three offset models represent a
stack. Only whole stacks move. A merge needs a single compatible stack
with space for the entire quantity. There is no automatic repacking,
splitting or distribution across multiple stacks.

### Other controls

The left hip estimate uses the headset, 54–94 cm below the eyes, 12–48 cm
left, between 19 cm behind and 23 cm ahead. It can miss while looking over
your shoulder. Release before squeezing again. Tracking loss, held entry,
dialogue, modal screens and an active UI interaction suppress this shortcut.

Native windows open on a tilted plane 47 cm below the eyes and 86 cm ahead
at the middle setting. Looking down does not pitch them into the floor.
The journal and pack start closer. Pinned objects have world positions.
Carried objects follow your tracking origin through movement and snap turns
while your head remains free. Title and loading screens retain their
full-size panel. Either pointer can operate other native windows. Trigger
presses a widget and primary performs its contextual action.

Y opens the journal at your skills and X opens the pack. Dialogue keeps its shortcuts. Outside dialogue the right
stick click toggles pause. B draws or sheathes an owned equipped weapon
when gameplay owns input. Idle equipment and windows allow locomotion.
A pointer on a control or an active manipulation reserves the interaction.
Draw intent survives stale UI packets. Combat and movement still use their
freshness checks. Sheathing, removing equipment, changing characters,
losing tracking or losing focus clears draw intent.

### Trading

Trading uses the same lift, preview and release as packing. The price card
names the item in hand or under your finger, its price and both purses. The
sale goes through Kenshi's own trade, so an item you cannot afford stays with
the trader. Unreadable layouts leave the original window in place.

## Implementation

The cuff, journal, pack, trade case and slate are modelled in Blender by
`tools/gear_blender.py` and packed by `tools/build_gear.py` into
`OpenKenshiVR/gear/*.okg`. A missing model falls back to a built-in shape.

Bridge ABI 12 publishes the selected character, vitals, native surfaces
and a revisioned inventory snapshot. The host owns the snapshot storage.
Record keys, quantities, section sizes, exact cells, compatible slots and
eligible stack targets come from the game thread. Equipping a backpack
adds the container's own sections even with its child window closed.
Unsupported layouts (over 24 sections, 512 items or 64 cells on either
axis) disable physical moves. Models and images are read locally from
the installation's data and mod mounts. The bounded OGRE reader uses
triangle lists, positions and UVs. Supported DXT1, DXT3 and DXT5 diffuse
maps use their smaller mips. Missing or unsupported assets use a matte
tint or solid stand-in with the same footprint.

Leather loops follow the packed model at each attachment point. Their
shape comes from a cross section through the item or pile. The keeper
releases as you lift the item and refits at the destination.

The selected native item stays in inventory while its mesh is in hand.
A valid release submits one exact-coordinate request. The adapter checks
the window, owner, item handle, revision, slots, current occupants,
tracking, focus and modal state again before calling native inventory
operations. An unexpected insertion failure attempts to restore the
original cell. A changed inventory cancels an in-flight gesture.
The 3D path never picks up a desktop mouse item.

A cuff uses the calibrated controller-to-wrist transform applied to the
current solved native hand. Two weighted cross-sections of the morphed
body provide offsets, taper and compression. Unsupported proportions
fall back to the bone fit. Losing a required pose hides the cuff. Fresh
aim uses the last rendered geometry and requires a neutral sample after
tracking returns. The book, cuff and bag share draw and hit triangles.
Full-resolution stereo scene depth, when available, lets nearer hands
and scenery cover physical gear in each eye.

MyGUI roots retain separate draw scopes and GPU captures. Native input is
restricted to the chosen root and its crop. A continuous native drag keeps
its controller and capture across eligible windows. Lost tracking, focus,
stale data or a closed window releases the input. No OS mouse or keyboard
injection is involved. A stereo depth prepass resolves overlapping surfaces.
The world still renders in one traversal. Explicit diagnostic captures
read back the final eyes.

## Verification plan

| Check | Required evidence | Rejection case |
| --- | --- | --- |
| Presentation | Both final eyes show world, readable readings, four distinct keys and the forearm over a 10 second motion sequence | Blank, mirrored or duplicated image, detached panel |
| Interaction | Compare hover, press and release in both eyes for each command, including reopen | Held trigger repeats, cursor selects adjacent key, native click leaks |
| Time | Pause, move the pointer, resume and confirm advancing XR frames and the paused flag | Frozen cursor or stale state |
| Recovery | Lower, raise, inspect and release the cuff, then repeat while moving the head and hands | Flicker, stale pose, self-click or retained capture |
| Packing | Attempt a collision, merge a bundle, then place fabric in the same cells with the other hand | Lost or duplicated items, shifted placement, a change on invalid release |
| Flaps | Hold a weapon over Gear, place it in its slot, then reverse through Bag | Premature drop, resize, repeated page turn or intermediate placement |
| Hand contact | Lift at the material, withdraw and release while pointing at a clear space, then repeat with the hand on the destination | A distance ray takes over a contact lift or drops through the canvas |
| Equipment | Check the loops, both sides of each cuff and the loose item in the palm while turning | Separate mount, accidental activation, missing depth |
| Ergonomics | Physical headset, both controllers, near and far reach | Uncomfortable scale, unreadable text or misaligned ray |

## Shown in the running game, simulated controllers

Observed on 2026-12-23 with the vanilla human save: pulling the pack from the
shoulder, buying from the Hub barman until the purse was empty, a refused
purchase, cuff dials beside a drawn club, and club hits and parries through
Kenshi's damage rules. Looting containers, "put away" on the slate and gear
lighting at night were not checked. Nothing here has been worn in a headset.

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
samples do not prove every weapon or interaction works. The fitted equipment described here is original to this project.

The [author's mod page](https://www.nexusmods.com/kenshi/mods/2114) describes
controller UI and physical melee and lists limitations, including ranged
weapons. Static inspection of the supplied x64 DLLs supports a feature inventory,
but does not recover a buildable original project or prove runtime behavior.
Private binary analysis remains outside the source package.
