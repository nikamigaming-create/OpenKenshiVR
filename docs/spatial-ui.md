# Spatial equipment and controls

## Getting started

Turn either forearm over, palm towards your face. A bracer swings out from
under the arm and comes to rest on the inside of it, over sleeves or plate.
Touch it with the other hand, or point and press the trigger. Turn the arm
back and it folds away, leaving the character's own clothes and armour.

| Where | Action |
| --- | --- |
| Blood dial | Open the journal at your condition |
| Food dial or compass | Open the journal at your squad. While navigating, inspect the bracer to read food |
| The four seals beside the dials | Home, Pack, Book, and Pause or Play. Pointing at one shows its word |
| At either shoulder | Start a fresh grip on that side and pull the backpack forward |
| At your chest | Grip and pull out the field journal with either hand |
| **Map** on the squad pages | Open the campaign map with your squads on it |
| With a weapon drawn | The weapon arm keeps its bracer folded and does not reach for gear, so a backswing cannot open the pack or the book. The free hand still can |
| Talking to a trader | The trade case opens between you: your pack on the left, their goods on the right, with a price card |
| Conversations and orders | A slate shows the lines. Touch or point at one to choose it |
| On a loose panel, book or bag | Grip to move and turn it, tilt the same stick vertically to resize, release to pin |
| While gripping | Tap A on the right or X on the left to carry the object as you move and turn. Tap again to pin |
| Home or the journal's Windows → Gather | Bring the workspace back into reach, restoring default size and clearing carry |

Keep pointing at a bracer and squeeze the grip on the arm wearing it for a
more detailed reading. Release to finish. Wider exit angles keep the controls
active while you point. Lowering the arm or looking away disarms them. Neither
hand can operate its own bracer.

Press Y or pull the journal from your chest. Switch sections with its tabs
or turn pages at the bottom corners. A lone traveller sees the day, sun or
moon, time and Cats beside their name. Tap the hourglass to change the pace
or use **Body**, **Pack** and **Rig**. Recruiting a companion brings up orders.

### Comfort

On **Rig**, tap a value to cycle it. Each arm can wear its own bracer.
The book stays accessible from the chest with both bracers off.

| Setting | Choices | Default |
| --- | --- | --- |
| Reach and height | Near, mid or far and low, mid or high | Both mid |
| Book size | 53, 65 or 76 cm wide before manual zoom | 65 cm |
| Snap turn | Off, 15°, 30° or 45°. Centre the stick between turns | 30° |
| Vibration | Off, light (40% strength) or full | Full |
| Vignette | Off, light or full. Fades around the edges during stick movement | Off |

The plugin writes changed preferences to `OpenKenshiVR.user.ini` beside
the DLL. To reset, close the game and rename that file. Carry, panel positions,
selection and map pins stay in the current session. Saves are untouched by
these settings.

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

Y opens the journal where you left it, first at your squad, and puts it
away again. X opens the pack. Dialogue keeps its shortcuts. Outside
dialogue the right stick click toggles pause. B draws or sheathes an owned equipped weapon
when gameplay owns input. Idle equipment and windows allow locomotion.
A pointer on a control or an active manipulation reserves the interaction.
Draw intent survives stale UI packets. Combat and movement still use their
freshness checks. Sheathing, removing equipment, changing characters,
losing tracking or losing focus clears draw intent.

### Look

Everything drawn on the gear is meant to have been made by somebody in
Kenshi: paper, hide, brass, a pen, a brush and a set of rubber stamps. There
are no filled buttons, rounded boxes or progress bars.

- Lettering is the game's own, read from `data/gui/fonts` in the player's
  installation: the worn serif for writing, the rubber stamp for headings
  and keys. Names neither can write use the font of Kenshi's windows. No
  font is distributed with the mod.
- Red pencil rings what you point at. Ochre paint marks what is picked or
  open. A framed stamp means an order or setting is in force.
- Blood, food and skills are pen strokes. The condition page shows a
  surgeon's engraving with hurt limbs inked in red.
- The index tabs are dyed hide, lettered with a brush in the model itself.

`src/ink.cpp` holds these marks, and `src/*_art.cpp` lays out each sheet.

### Leading a squad

You play from inside one body. Whoever joins you falls in behind you, and
the journal's squad pages say what everybody does next.

Hiring never moves you out of your body. Kenshi would jump into a recruit
whose looks can be changed and open its flat character editor. Here that is
left to a plastic surgeon. People also step round you while you stand still
instead of pushing you aside.

The left page lists the people of one squad with their blood, food and
orders. The right page holds the orders and all squads.

- An order goes to everyone in the open squad. Touch names first to give
  it to those people only. Touch an order that is framed to lift it.
- **Follow me** is Kenshi's bodyguard job, placed before any other job a
  person has. They stay close and fight whoever attacks you. **Hold
  ground**, **Passive**, **Chase** and **Ranged** are the switches on
  Kenshi's own order bar.
- Hold the trigger on a name and let go over a squad to move that person,
  or over **New squad** to form one. With names picked you can simply
  touch **New squad**. If several names are picked and you
  drag one of them, all of them move. Squads that can take them are ringed.
- Touch a squad to open it. An empty one can be disbanded.
- Pick one name and touch **Be them** to go on in that body. Your followers
  follow the new body. If that person was following you, the body you left
  follows in turn.

**Follow me** and **Hold ground** exclude each other: giving one lifts the
other. If the body you are in dies, you stay with it for four seconds. Then
the nearest of your people who is on their feet steps forward and you go on
as them. If you are only knocked out, nothing is decided for you: open the
journal or the map and choose somebody, or wait.

All of it uses Kenshi's own jobs, orders and squads, so the original screens
show the same thing and saves need nothing from the mod.

### The campaign map

Touch **Open Map** or **Map** on the squad pages. Grip the map to carry,
turn or resize it like the journal.

- Press and release the trigger on empty land to place a personal pin.
  Drag before releasing to adjust it. A nearby visible town attracts the
  pin. This sends no orders. The dotted line shows a straight bearing.
- **Fold** the map and raise a palm. The red compass needle turns with your
  head and the dial shows remaining distance. Use **Clear** to remove the
  mark. Zooming, folding and switching bodies preserve it. Loading clears it.
- The legend shows five names at a time. Tap **More** for the next group.
  Picks carry across pages. **Be them** needs a single living candidate.
  With nobody picked, the map offers the first living companion.

- The land is raised from Kenshi's own terrain and washed with its painted
  map. The towns you have discovered stand on it. **Nearer** and **Farther**
  step through three scales, around the open squad.
- The piece with the straw hat is you. Each squad has a hooded piece with a
  spear, standing where the first of its people on their feet is. Your own
  squad's piece stands for whoever is with you. Pieces turn as their people
  do, and hop along while they travel.
- Pinch a piece with the trigger, or point at it and hold the trigger. Put it
  down on the land and the squad walks there. The piece returns to where they
  really are, and a flag and a dashed line show where they are bound. Put it
  down on your own piece and they follow you instead.
- Touch a piece to read who is in its squad. **Follow me**, **Hold ground**
  and **Be them** act on that squad, or on the names you pick. Hold a name and
  let go over the land to send that person or their selected group. Check
  the preview before releasing. Release outside the map or press the same
  hand's primary button to cancel.

Someone sent away stops following you, or they would turn back at once.

### Weight

Everything handled answers with a pulse and a sound: hide when gear comes off
the body, a thud when goods drop into a bay, wood when a piece lands. The
sounds are computed from noise and a few resonances in `src/foley.cpp`, so no
recording is shipped. `gear_volume` in `OpenKenshiVR.ini` sets how loud they are.

### Trading

Trading uses the same lift, preview and release as packing. The price card
names the item in hand or under your finger, its price and both purses. The
sale goes through Kenshi's own trade, so an item you cannot afford stays with
the trader. Unreadable layouts leave the original window in place.

## Implementation

The bracer, journal, map, pack, trade case and slate are modelled in Blender by
`tools/gear_blender.py` and packed by `tools/build_gear.py` into
`OpenKenshiVR/gear/*.okg`. A missing model falls back to a built-in shape.

Bridge ABI 16 publishes the selected character, vitals, native surfaces,
a revisioned inventory snapshot, and the places of squads and known towns. The host owns the snapshot storage.
Record keys, quantities, section sizes, exact cells, compatible slots and
eligible stack targets come from the game thread. Equipping a backpack
adds the container's own sections even with its child window closed.
Unsupported layouts (over 24 sections, 512 items or 64 cells on either
axis) disable physical moves. Models and images are read locally from
the installation's data and mod mounts. The bounded OGRE reader uses
triangle lists, positions and UVs. Supported DXT1, DXT3 and DXT5 diffuse
maps use their smaller mips. Missing or unsupported assets use a matte
tint or solid stand-in with the same footprint.

A worker surveys each view of the map. It reads the heights in
`data/newland/land/fullmap.tif` and one mip of `data/gui/gfx/GUI_Map.dds` from
the player's installation. Neither is distributed. Without them the map stays
flat and unpainted, and the pieces still stand where they belong.

The adapter measures how far the skin, clothes and armour stand off each
forearm: sixteen directions around it, in its half by the wrist and the half by
the elbow. It measures again when the outfit changes. The bracer rests on the
highest point beneath it in each half. It stays within a third of the
forearm's length, so a plate that flares out further may poke through.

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

A bracer uses the calibrated controller-to-wrist transform applied to the
current solved native hand. It snaps out in under a fifth of a second once the
forearm is turned over and looked at, and never rests half open. An arm
that cannot be measured counts as a bare one. Losing a required pose hides the bracer. Fresh
aim uses the last rendered geometry and requires a neutral sample after
tracking returns. The book, bracer and bag share draw and hit triangles.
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
| Recovery | Lower, raise, inspect and release the bracer, then repeat while moving the head and hands | Flicker, stale pose, self-click or retained capture |
| Packing | Attempt a collision, merge a bundle, then place fabric in the same cells with the other hand | Lost or duplicated items, shifted placement, a change on invalid release |
| Flaps | Hold a weapon over Gear, place it in its slot, then reverse through Bag | Premature drop, resize, repeated page turn or intermediate placement |
| Hand contact | Lift at the material, withdraw and release while pointing at a clear space, then repeat with the hand on the destination | A distance ray takes over a contact lift or drops through the canvas |
| Equipment | Check the loops, both bracers and the loose item in the palm while turning | Separate mount, accidental activation, missing depth |
| Ergonomics | Physical headset, both controllers, near and far reach | Uncomfortable scale, unreadable text or misaligned ray |

## Shown in the running game, simulated controllers

Observed on 2026-12-23 with the vanilla human save: pulling the pack from the
shoulder, buying from the Hub barman until the purse was empty, a refused
purchase, dials worn beside a drawn club, and club hits and parries through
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
