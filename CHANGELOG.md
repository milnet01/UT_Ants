# Changelog

All notable changes to UT_Ants are documented in this file.

The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this
project adheres to
[Semantic Versioning](https://semver.org/spec/v2.0.0.html). The format
contract is `~/.claude/standards/changelog-format.md` § 4.

The `[Unreleased]` block stays at the top, always, even when empty.

## [Unreleased]

### Added

- **Painted lamps have real frames** (UTA-0157)
  A lamp that was only a picture on the wall or ceiling now has a raised metal
  rim round its glass, which catches the light. `housing = false` under the
  picture in a map's settings file leaves one flat. Baker revision 100: re-bake
  every map.

- **Lava and acid light up the dark round them** (UTA-0685)
  A pool that burns or poisons now glows on the walls near it, where the map
  has no light of its own there. Water never glows.

- **Shiny floors reflect what stands on them** (UTA-0045)
  Steel, marble and polished stone mirror the walls, doors and lamps near them,
  sharper the smoother the floor. On Ultra only: it costs 3 to 6 ms a frame on
  an RX 6600.

- **Cloudy skies have depth** (UTA-0348)
  A map's moving clouds have a bright and a dark side, so they look thick
  instead of flat. The painted sky keeps its colours, moon and stars. On High
  and above.

- **`ut-enlarge` makes sharper pictures for a map** (UTA-0107)
  It runs an AI upscaler you have installed over a map's old pictures and
  writes the results where the baker looks for replacements.

- **Steel, marble and polished stone shine on many more maps** (UTA-0720)
  Over sixty of the most used floor and wall pictures, on some 800 maps, now
  catch the lights and reflect their room. A dull metal floor also keeps its
  own colour in the distance instead of turning white. On High and above.
  Bundle format 45, baker revision 98: re-bake every map.

- **A map's settings file can say which pools are acid** (UTA-0686)
  Where the game guesses wrongly, `acid = true` or `acid = false` under the
  liquid's texture puts it right.

- **The ship map has real sails, and its lanterns hang on chains** (UTA-0721)
  MH-()mG-TheBoat's sails were solid blocks. They are thin cloth now, fill and
  move in a mild wind, and are laced to their yards; shots pass through them.
  The lanterns below deck no longer float. Any map's recipe can hang a sail,
  and a picture in your replacements folder can now be for one map only.

- **Shiny floors and metal show the room round them** (UTA-0301)
  Chrome, polished metal and marble carry a soft picture of their own room,
  blurrier the rougher the surface. The pictures are drawn as a map loads, so
  no map needs baking again. On High and above.

- **Barrels, crates and doors sit on the floor** (UTA-0054)
  The floor and walls darken close to where an object stands, instead of
  staying as bright as open floor. On Medium and above.

- **Fences and grates no longer shimmer** (UTA-0054)
  The edges of see-through pictures, such as fences, grates and trees, are
  smooth, and a far fence stays whole instead of flickering as you move. On
  Medium and above.

- **Walls keep their detail up close** (UTA-0054)
  Stand against a wall or floor and small bumps catch the light, where the old
  pictures went smooth and blurry. On Medium and above.

- **Doors, lifts and other moving parts throw shadows in sunlight** (UTA-0339)
  On a map with a sun, a lift or gate outdoors now shades the ground and the
  walls behind it, and the shadow moves with it. The Low quality setting
  leaves it out.

- **`ut-dump --embedded` rows say how high each prop is drawn** (UTA-0689)
  `meshTop` stands beside `meshBottom`, so a checker can tell what a prop
  carries.

- **TheBoat's floating things are held up, and its cannons are whole** (UTA-0331)
  The sand platforms beside the ship stand on piles in the sea, the boxes in
  the hold hang on chains, and every gun port has a cannon
  on a wheeled carriage instead of a bare barrel. A `[build]` section in a
  map's recipe can add such shapes to any map. They are solid (UTA-0688).
  Bundle format 44, baker revision 97: re-bake every map.

- **Lightning, shields and energy effects look modern** (UTA-0290)
  Close up, the original's moving pictures no longer show as blurred squares
  that jump: their edges are sharp and they glide between steps. Lightning
  is drawn as forked bolts instead of scattered dots, and it glows.

- **Drifting mist at a map's edge** (UTA-0313)
  A map that hangs in an empty sky can have heavy, uneven mist round and
  below it, in the sky's own colours. DM-Pyramid has it. A `[mist]` line in
  a map's recipe turns it on. Every map must be baked again.

- **The open sea reaches the horizon** (UTA-0330)
  On a map surrounded by sea, such as TheBoat, the water used to stop in a
  straight line against the sky. It now runs on and fades into the distance.
  A sea of lava painted into the sky, as on ValleyOfHell, sinks into dark
  haze before its edge.

- **A new look for the map launcher** (UTA-0184)
  Clear, smooth letters in a typeface made for readers with low vision, no
  smaller than before; a search box; and an outline round whatever the keys
  act on. The mouse can now pick and open a map. With a controller in use
  the hints name its buttons.

- **Shadows soften with distance** (UTA-0296)
  A shadow is crisp where a wall or pillar meets the floor and blurs
  further away, as it does under a real lamp. Shadows of doors and lifts do
  too, except on the Low quality setting. Every map must be baked again.

- **Mirror floors and walls** (UTA-0299)
  Where the original has a polished floor or a mirror, it shows the room
  again, with the surface's own pattern over it. When several mirrors are in
  view at once, the one that fills most of the screen reflects. Movers,
  flames and lights show in it; shots, sparks and grass do not yet.

- **Skies with real-looking clouds** (UTA-0282)
  Where a map's sky has clouds that move, they are now drawn as detailed
  clouds with ragged, shaded edges, in place of the original's stretched
  picture that repeats across the sky. Each map keeps its own cloud
  colours, moon, stars and skyline. Skies with no moving clouds look as
  they did. The Low quality setting leaves it out.

- **Conveyor belts, wind and currents push you** (UTA-0684)
  A conveyor belt carries you along, wind blows you while you jump, and a
  current in the water pulls you with it, as in the original. Low gravity
  and slippery floors work too. Every map must be baked again.

- **Your eyes adjust to the light** (UTA-0300)
  Step from a dark tunnel into daylight and it dazzles for a moment before
  the picture settles, and the other way round. A map's settled brightness
  is unchanged. `--no-eye-adaptation` turns it off.

- **Liquids that hurt you bubble and steam** (UTA-0280)
  Acid, slime, lava and waste now bubble, pop, splash and steam all over
  their surface, so you can tell them from water that is safe to swim in.
  Lava's bubbles glow. Acid is now a clear green liquid you can see the
  bottom through, in place of its painted texture. The Low quality setting
  leaves the bubbles and steam out.

- **Water looks like water** (UTA-0279)
  Pools and rivers give up the original's painted water picture. You see
  the bottom through a tint of the map's own water colour, with ripples and
  reflections on top. Slime, blood and other coloured pools keep their
  look. A few maps draw water as a still picture; those ripple too.

- **Swimming** (UTA-0090)
  Water is now water: you swim where you look, slower than you walk, rise
  with jump and sink with crouch, bob at the surface and climb out onto a
  ledge. It follows UT99's own swimming, measured against recordings of
  the original game. Falling into water does not hurt.

- **Ready-made downloads for Linux and Windows** (UTA-0454)
  Each release now comes with an archive for Linux and one for Windows,
  with the game, the baker and everything they need. Unpack it and point
  `ut-ants` at your Unreal Tournament folder; on Windows you can drag the
  folder onto it.

- **Torches throw sparks and smoke** (UTA-0291)
  Glowing sparks drift up from torches and fires, in the fire's own colour,
  and thin smoke curls off the top. Candle-sized flames and flames under
  water give off neither. The Low quality setting leaves them out.

- **Explosions look like explosions** (UTA-0470)
  A rocket, grenade or flak shell now goes off as a rolling fireball with
  sparks, a brief shockwave and dark smoke that lingers for about a
  second, and its flash lights the walls and floor around it. The shock
  combo bursts violet and bio gel splashes green. A custom weapon set
  picks the colours with `blast = fire`, `shock` or `slime`. The
  Redeemer's spreading wave is still a plain sphere.

- **Walk, run, jump and dodge by UT99's rules** (UTA-0017, UTA-0457, UTA-0377)
  In the map launcher's viewer, G or pressing the pad's right stick
  switches from flying to walking. Walking, falling, air control,
  dodging, friction, jump height and stepping up stairs follow UT99's
  player, measured against recordings of the original game. The game
  moves in 85 steps a second, so movement is the same at any frame rate,
  and runs at 110% speed by default. The player is a round body UT99's
  size: it stops at walls and slides along them.
  Barrels, chairs, pylons and the other props a map makes solid block it
  too.

- **Teleporters and jump pads work** (UTA-0205, UTA-0463, UTA-0464)
  Stepping into a teleporter sends you to its destination, so a map whose
  first room is left only by teleporter can now be explored. A teleporter
  the map has switched off sends nobody. Two kinds of jump pad that maps
  bring with them throw you to their target, and most of the teleporter
  kinds maps bring with them send you as the stock one does. A kind whose
  workings the map does not carry still does nothing.

- **A weapon wheel** (UTA-0020)
  Hold R1 on a controller, or Q on the keyboard, and your guns appear in
  a ring. Point at one with the right stick or the mouse and let go to
  pick it. While the ring is open the game slows to a fifth of its speed,
  but only when you are the only person playing.

- **See where a jump will land** (UTA-0021)
  In the air, a ring on the ground shows where you will come down, and the
  view tips down a little as you take off so the landing is in sight.
  Your aim does not move with it, so shots go where you pointed.
  `--no-landing-marker` and `--no-take-off-pitch` turn them off.

- **Optional platforming help, off by default** (UTA-0022)
  `--coyote-time` lets a jump start just after you walk off a ledge,
  `--mantle` climbs onto a ledge in reach while you hold jump and push
  into it, and `--high-step` walks up steps higher than UT99's. They
  change how the body moves, so they will become a server's choice.

- **See-through water** (UTA-0273, UTA-0448)
  At Ultra, water shows what is under it, bent by its ripples, darkens
  with depth and fades softly where it meets the shore. It copies only
  the part of the picture the water can show, which keeps its cost down.

- **Floors and walls stay sharp at a low angle** (UTA-0461)
  Textures are filtered at 16x anisotropy, or the most the graphics card
  allows, so a floor no longer blurs into the distance.

- **Groundwork for a later upscaler** (UTA-0075)
  The renderer can shake the camera by under a pixel each frame and
  record how each pixel moves, the inputs FSR, XeSS, DLSS and temporal
  anti-aliasing all take. Both are off until one of those uses them, so
  nothing on screen changes.

- **ut-dump: `--wiring-classes` limits the wiring graph to named classes** (UTA-0508)
  It lists only actors of the named classes or classes built on them,
  and implies `--wiring-graph`. On one Monster Hunt map,
  `--wiring-classes WarpZoneInfo,Teleporter` cut the output from 522 KB
  to 12 KB.
- **ut-dump: the wiring graph joins warp zones and says which teleporters are on** (UTA-0509)
  Each warp zone carries `warpZone` with its `thisTag` and
  `otherSideURL`, and each teleporter `teleporter.bEnabled`, so a map
  checker can find a warp zone with nothing on its other side.
- **ut-dump says whether a map's lighting was ever built, by default** (UTA-0513)
  The `surfaces` object now carries `withLightMap` and `lightMaps`,
  which before needed the slower `--lighting`.

- **Your own pictures can replace the game's textures.** (UTA-0181, UTA-0106)
  A PNG in your replacements folder, named after a texture, is used on every
  map that uses that texture, the next time the map is baked. A broken or
  doubled picture is listed in the bake report and the original is kept. A
  recipe can keep one map's original with `replacement = false`, and
  `ut-bake --no-replacements` keeps them all. Every map bakes again once,
  as after any baker change.

- **A map can be walked through with nobody watching.** (UTA-0065)
  `tools/ut-tour/ut-tour.py` starts the game in a hidden window, walks a
  player from each start point or along a written route, takes captures, and
  writes what happened as lines another program can compare with the last
  run, with a pass or fail. Testers' builds gain the console commands it
  uses: `hold`, `turn`, `starts`, `spawn` and `status`.

- **A console on the key left of 1.** (UTA-0067)
  Type a command and press Enter: `where` says where you are, `fov`,
  `fps` and `flashlight` set what their keys do, `capture` saves a capture
  folder, and `help` lists the rest. `--commands <file>` runs a file of the
  same commands, and `--commands -` reads them as they are typed into the
  terminal; each answers with one `ok` or `error` line. Testers' builds also
  have `goto`, `walk`, `fly` and `dummy`.

- **Big brick and tile floors no longer look like wallpaper.** (UTA-0315)
  From the Medium setting up, the light and dark patch in each repeat of a
  floor or wide wall picture is evened out, so the repeats stop lining up
  into a grid. Mortar lines stay sharp, and signs drawn once are untouched.

- **Edges are smoothed.** (UTA-0053)
  The slanted edges of walls, railings and doorways no longer show a
  staircase of pixels, at every quality setting.

- **Every map gets a gentle colour grade, and a map's recipe can give it its own.** (UTA-0053)
  Pictures have a little more contrast and colour. A recipe's new `[grade]`
  section sets a map's contrast, saturation and warmth instead. Every map
  needs baking again.

- **ut-dump --embedded says which placed monsters the game reads as stuck in the floor, from the map file alone.** (UTA-0522)
  UT_MonsterHunt's map checks use it to find monsters that cannot move or be
  reached without starting the game. Each monster, item and decoration also
  gets how far it would have to move to be clear of walls and floors.

- **ut-dump --node-polygons lists the corners of every drawn piece of a map's level geometry.** (UTA-0523)
  UT_MonsterHunt's map checks use it to find two surfaces drawn in the same
  place, which can flicker in the original game.

- **ut-dump --light-at-file says how much light reaches each point in a file, with walls blocking it, so dark spots can be measured rather than guessed.** (UTA-0670)
  Only the level's walls and floors block light here; glass, doors and
  props do not, and the output says so.

- **ut-dump --embedded rows say how wide each prop is drawn, so a crate drawn at twice its size no longer reads as overhanging its collision.** (UTA-0681)
  Each row gains `meshRadius` beside `meshBottom`: how far the drawn
  mesh reaches sideways from the actor's position.

- **ut-dump --embedded rows say whether a prop is in water and what it rests on, so props on lifts, see-through brushes or in water stop reading as floating.** (UTA-0677)
  Each row gains `waterZone`, and `floorHit`: the first thing straight
  below, the level, a mover or a non-solid brush, with its name and how
  far down it is.

- **ut-dump --brushes says whether each blocker collides with anything, so blockers that block nothing can be told apart.** (UTA-0678)

- **ut-bound-scan --polygons names the walls behind each bad render box, so the sister project stops reading the map file itself.** (UTA-0673)
  Each miss row lists the polygons that stick out of the box, worst first,
  with how far and their corners; each inverted row lists the polygons
  under it, largest first. The number given caps each list.

- **ut-bound-scan says where a map's render boxes sit in its file, so a test copy with widened boxes needs no guessing.** (UTA-0674)
  Each map's summary line gives the file position of the first box and
  how many there are.

- **ut-dump --embedded rows say how far each body's edges stand above the floor, how close the ceiling and the nearest wall are, how it is turned and what its class descends from, so props left floating over a ledge can be found.** (UTA-0671)

- **ut-dump --lights lists every light in a map, so dark corners can be found from the map file alone.** (UTA-0669)
  Each row gives the light's place, aim, brightness, colour, radius and
  zone, and whether a TriggerLight starts on. `--lighting` gains the
  level's brightness, which scales every light, and nav nodes and
  `--embedded` rows gain the zone they stand in.

- **ut-dump --embedded says how each placed monster, item and decoration sits, so props sunk into the floor or floating can be found from the map file alone.** (UTA-0666)
  Each row gains its physics, whether it is static, pushable, hidden or
  collides with the world, what it stands on, how it is drawn, and how far
  below it its model reaches. UT_MonsterHunt's Map Repair uses them.

- **Lamps glow** (UTA-0321, UTA-0511, UTA-0510)
  A lamp the map marks with a corona now has a glow around it, in the
  shape the map's maker picked for it, or a soft round glow where they
  picked none. The glow stays the same size on screen however far away
  the lamp is, grows with the lamp's size setting, and is as bright as
  the lamp. It
  stays whole as you walk up to the lamp. Something standing in front of
  the lamp dims the glow by how much of the lamp it covers, with no hard
  edge. Every quality level draws it.

- **The Redeemer: a slow nuke you can fly** (UTA-0465)
  It is on the 0 key, after the sniper rifle. Fire launches a slow
  missile that blows up on whatever it hits. Alt fire launches one you
  steer with the mouse, seen from the missile itself as it banks. Press
  either trigger after a second to blow it up early. The blast sends out
  a shock wave that hurts and throws everyone it reaches, you included.
  A missile shot down in flight bursts without the wave.
- **The Translocator: throw a disc, then teleport to it** (UTA-0466)
  It is on the 1 key. Fire throws the disc, and fire again once it has
  flown a moment calls it back. Alt fire takes you to it, and lands you
  on anyone standing there, killing them. Walk over a disc that has
  landed to pick it back up. Hold both triggers to go back to the weapon
  you had before. Shooting a disc knocks it away; shoot it enough and
  going to it kills you. Its throw, bounce, landing, teleport and timing
  match recordings of the original.
- **`ut-export --light-materials` gives each surface its average colour** (UTA-0504)
  Maps handed to ExperiRays were pure white, so light never faded in
  them. Each material now takes the colour the bake measured for it.
- **Rocket lock-on, double Enforcers, and the hammer turning shots aside** (UTA-0468)
  Keep the rocket launcher idle with a target in sight near the crosshair
  for about a second and a quarter, and its rockets steer towards it. Walking, Y or the pad's down
  gives you a second Enforcer: the two fire in turn, a little less
  accurately. The hammer's alt fire pushes aside rockets and other shots
  coming at you from straight ahead. Each matches recordings of the
  original.
- **`ut-paths --suspect-spots` lists where on each map UT may leave the screen part-drawn** (UTA-0514)
  For each map file, up to 16 standing spots whose eye sits in empty
  space the map's own drawing tree gives no room to, written as
  `AddSpots` lines, those a player can walk to from the start first.
  UT_MonsterHunt's undrawn-frame probe looks there first (UTA-0516).
- **`ut-dump --zone-at` says which zone each named point is in, and whether it is water or pain** (UTA-0497)
  Points come as an argument, a file, or both, and are answered in
  order. UT_MonsterHunt's map repair uses it to find spots under water.
- **`ut-paths --map-file` proposes path nodes for one map file, with no census** (UTA-0495)
  A map can now be read from any folder, given its group with
  `--group`. UT_MonsterHunt's map repair uses it for maps changed since
  its last survey.
- **Falling out of the map kills, and lava and slime hurt** (UTA-0493)
  A body that leaves the level dies at once. One standing in a zone the
  map marks as painful loses health about once a second, more the deeper
  it stands; a zone marked to heal restores it. Neither is touched by
  `--no-landing-damage`. Re-bake maps to pick up their zones' damage.
- **Hard landings hurt, and `ut-ants --no-landing-damage` turns that off** (UTA-0108)
  Landing from a long fall now costs health, and from a very long one
  kills, by UT99's own rule. With the option, any landing is free. The
  map launcher passes the option on to the map it opens.
- **`ut-ants --no-gamepad` opens no gamepad** (UTA-0474)
  A controller left plugged in can no longer steer or fire in a run
  nobody is watching. The map launcher passes the option on to the map
  it opens.
- **`ut-bench frame` says how much of a run another program disturbed** (UTA-0491)
  Each still view reports the share of its frames that took over twice
  its median, and its timings without them. The desktop's compositor or
  another program on the graphics card causes such frames (UTA-0490).
- **`ut-bench frame` reports the 25th and 75th percentiles of frame time** (UTA-0482)
  Its JSON carries them beside the median and the 99th percentile, for
  each view, each move and both totals.
- **Weapons make their sounds** (UTA-0467)
  Each stock weapon is now heard: its shot, the sound of bringing it up,
  a hum while the pulse gun, the minigun or the chainsaw is held, the
  spin-down after, and the blast where a rocket, a shell or a shock
  combo goes off. Each comes from where it happens. Which sound a weapon
  plays is written in the weapons file, so a custom weapon set can name
  its own. Loading and cocking sounds, the rocket launcher's lock-on
  tones and bullet impacts are not in yet. Weapon models and muzzle
  flashes are still to come.

- **Maps hum again** (UTA-0480)
  A map's ambient sounds now play: machinery, lava, wind and the like.
  Each is heard from where it sits, louder as you walk up to it and
  from the left or the right as you turn. Doors, lifts, triggers and
  pickups stay silent until the game can open, fire and take them.

- **ut-dump says where each actor sits in the map's own actor list** (UTA-0481)
  Each exit, player start and `--brushes` entry now carries `slot`, its
  place in the level's actor list. That is the order the editor exports
  actors in, so UT_MonsterHunt's "first player start" can match the
  editor's.
- **ut-dump says how big each map exit's touch area is** (UTA-0483)
  Each exit now carries `collisionRadius` and `collisionHeight`. Some
  Monster Hunt maps make the exit far wider than it looks, and
  UT_MonsterHunt's route check needs the real size.

- **Baked maps carry their sounds, and the weapon sounds get a file of their own** (UTA-0478)
  Baking a map now copies every sound the map uses into its baked file:
  machine hums, doors, lifts, pickups. The weapon sounds go into one
  small shared file, which the launcher bakes once and hands to each map
  it opens. The game loads both when it starts and says how many sounds
  are ready. Nothing is heard yet: weapon sounds play with UTA-0467 and
  a map's own with UTA-0480. Every map is baked again the next time it
  is opened, because the baked file format changed.

- **A sound mixer that keeps the announcer audible** (UTA-0056)
  The game now opens your sound device and has a mixer behind it. While
  the announcer or a warning speaks, every other sound dips by 12 dB
  and comes back over half a second. A burst of flak shrapnel plays as
  one hit instead of eight sounds piling up. Nothing plays in the game
  yet: the sounds are loaded since UTA-0478, and playing them is
  UTA-0467's and UTA-0480's. Until then the developer tool
  `ut-mix` renders a flak-cannon-and-announcer test to a WAV file from
  your install's sounds, so the mix can be heard. If no sound device
  opens, the game says "sound is off" once and carries on silent.

- **`ut-export`: a baked map as a scene for ExperiRays' lighting lab** (UTA-0476)
  A new developer tool writes a baked map as a glTF 2.0 binary file and a
  camera-path file, in the format the ExperiRays project's EXRAY-0001
  fixes. The scene holds the level's surfaces with their zones and
  shadow-mask charts, every light, the light-to-polygon pairs and the
  movers. The camera path walks four player-sized walkers through the
  map's navigation graph, with a camera following the first. Each mover
  that can move opens and closes on a loop along its own keys, since the
  game does not play movers yet. Materials are plain white for now;
  textures are not exported.

- **Try the guns in the viewer** (UTA-0472, UTA-0019)
  Walking in a map, you now carry every stock weapon with full ammo. The
  left mouse button fires and the right one alt-fires; the number keys and
  the mouse wheel pick a weapon; the sniper rifle's alt fire zooms. T
  stands a target dummy a few metres ahead, which turns from green to red
  as it is hurt, is thrown by blasts, and goes when it is killed. A
  crosshair marks the aim, and the weapon, its ammo, your health and the
  last hit's damage show under the frame-rate counter. Shots and
  beams are plain coloured shapes for now, with no weapon models. On
  a controller, walking moves fire and alt-fire onto the
  triggers; the shoulder buttons still jump and duck.

- **Keyboard, mouse and gamepad drive one set of game actions** (UTA-0018)
  Every key and controller button now asks for a named action, such as
  jump or dodge, so all three devices control the game the same way. On a
  controller, walking gains a jump on the bottom face button and a dodge on
  the right face button. Mouse and right-stick look speeds are separate
  settings, ready for the settings menu to change.

- **A recorder for the original game's player movement** (UTA-0456)
  `ut-record` plays set keypresses in Unreal Tournament 469 and writes down
  where the player goes, every frame, at five frame rates. Our movement
  will be checked against these recordings.

- **A frame-rate counter on every map** (UTA-0452)
  The viewer's top-left corner shows frames a second and the average
  frame's milliseconds, updated twice a second, in white on a small black
  box. H hides and shows it. Screenshots taken with F12 and `ut-shot`
  images never include it.

- **Shiny surfaces catch the light: metal, polished and smooth surfaces show a glint that moves as you move** (UTA-0298, UTA-0451)
  A surface now catches one highlight toward where its lights come from,
  sharp on a smooth material and broad and faint on a rough one, using
  the roughness and metalness the materials already carry. A metal
  reflects the room's baked light in place of its own diffuse colour. A
  highlight moves light toward the glint and adds none, so no surface
  draws brighter overall; a non-metal's glint takes its texture's colour.
  Only a metal, or a material with a roughness map smoother than the
  default, shows one, so on most maps the change is faint. Drawn from
  High up, where it costs 0.1 ms a frame or less. The renderer also has
  its first per-effect switch, `Config::specular`, for the graphics menu
  to come (UTA-0297).

- **See-through glass reflects the sky or the room, faintly, as window glass does** (UTA-0272)
  The bake marks a material as a glass pane when its texture's name holds
  "glas" or "window"; a census of every map in the install found that
  neither the name nor the see-through flag alone tells glass apart. A
  pane drawn see-through reflects the sky or the room's baked light by
  Fresnel's law: faint looking straight at it, stronger at a glancing
  angle. Opaque, unlit and modulated glass draw as before, and below
  Medium nothing changes. Bundle format 34, baker revision 74: re-bake
  every map.

- **Grass floors grow real blades of grass that sway in the wind** (UTA-0293)
  The bake plants clumps of grass on upward floors whose texture is named
  for grass ("gras", "grss", "lawn", "turf" or "meadow"), thinner where
  the picture is browner or greyer than its own average, and never on a
  pickup. The renderer grows each clump into blades, coloured and lit as
  the ground under them, swaying in one wind, and shrinking away with
  distance. Drawn at High (half the clumps) and Ultra (all of them);
  below High nothing changes. Very large grass maps are planted sparser.
  Measured at 0.5 to 0.8 ms a frame on the two grassiest maps. Bundle
  format 35, baker revision 76: re-bake every map.

- **Props placed as 3D models are drawn: pipes, barrels, lamps, crates, plants** (UTA-0341, UTA-0450)
  UT99 maps place many props as models rather than as level brushes; most
  maps have some, and they were missing. The bake now reads each prop's
  model, poses it where the original game places it, in the textures it
  wears there, and the renderer draws it lit by the room's lights and
  bounce light, at every quality setting. A recipe lamp whose fitting is
  such a prop now carries a copy of it. Both of UT99's model formats are
  read, the newer and the older. Props stand still and cast no shadows
  yet. Bundle format 36, baker revision 78: re-bake every map.

### Changed

- **The graphics card starts the next frame sooner** (UTA-0653)
  The game now prepares the next frame while the graphics card is still
  drawing the last one, instead of waiting for it. Frames take about 9%
  less time at High: about 0.5 ms less on DM-CastleDeck16 and 0.8 ms less
  on DM-ArchNemesis. The pictures are the same as before.

- **Faster baking, loading and drawing** (UTA-0579, UTA-0580, UTA-0581, UTA-0582, UTA-0583, UTA-0585, UTA-0586, UTA-0589, UTA-0590)
  Maps bake faster, and the baked files come out the same:
  DM-FoT-SimpleX now takes about 3 minutes instead of over 4. A baked map
  opens faster. While a door or lift moves, its shadows cost much less to
  draw: about 2 ms less a frame on DM-FoT-SimpleX at High. The fog and the
  upscaling to your screen cost less on every frame, and so does the frame
  itself, which no longer works out motion that nothing uses yet. Moving
  and shots cost less on maps with many doors and lifts. The launcher's
  list appears in under a fifth of a second instead of about half a second.

- **Maps load faster from disk, and their files are smaller** (UTA-0512)
  Baked maps pack their textures more tightly, so a map's file is about
  an eighth smaller and loads 30 to 40 milliseconds sooner from a hard
  disk. A map loaded again soon after, from memory, takes a few
  milliseconds longer. Every map must be baked again.

- **`ut-export` marks sky and see-through surfaces for the lighting lab** (UTA-0496)
  Outdoor areas in scenes sent to ExperiRays stop being lit as if they
  had a roof, and light passes non-solid, translucent and modulated
  surfaces there as it does in our own lighting bake.
- **`ut-export` no longer lists special-lit lights as ordinary lights** (UTA-0494)
  Scenes sent to ExperiRays' lighting lab stop lighting ordinary walls
  with lamps meant only for special surfaces. Each such lamp is still
  recorded on its node.

### Fixed

- **Maps with several skies show the right one** (UTA-0700)
  24 of some 1,400 maps drew the wrong sky.

- **Lamps set right against a wall cast soft shadows** (UTA-0719)
  Their shadows had hard edges, unlike every other lamp's.

- **Playing fixes from the 2026-12-23 review** (UTA-0690, UTA-0691, UTA-0696, UTA-0703, UTA-0704, UTA-0705, UTA-0706)
  A rocket no longer hurts what stands behind a wall. A quick tap of a key
  or button always counts, however short. You no longer start inside a wall,
  or stick to one beside you. A rocket launcher loaded with your last
  rockets fires them, and ammo can no longer jump to a huge number. A weapon
  winds up again when you change triggers. An explosion's flash lights a wall once and not
  twice. `ut-ants --weapons` loads the weapons file you name.

- **Small fixes from the 2026-12-23 review's last findings** (UTA-0718)
  An explosion above a pool keeps its colours seen from under the water. A
  mirror shows its reflection from the first frame after a jump. A recipe's
  lamp past the edge of the world, and a weapon whose shots split into more
  than 4,096 pieces, are refused with the line at fault. `ut-paths` says why
  it could not use a map's name, and no longer lets two maps of one name
  overwrite each other's spots.

- **The map launcher keeps your notes when a save fails** (UTA-0709)
  It says so and stays on that map. Opening a map no longer freezes the window
  while the weapon sounds are prepared, and a map opened with smaller
  textures opens that way again.

- **Baking fixes from the 2026-12-23 review** (UTA-0701, UTA-0702)
  A brush that a recipe hides takes its flame with it. A damaged file in the
  texture cache is made again rather than used. A few maps with unusual text
  in them read instead of being refused.

- **Tool fixes from the 2026-12-23 review** (UTA-0710)
  `ut-bound-scan` counts the corners it had to leave out, as `badCorners`,
  and exits 1 when its output cannot be written. `ut-dump` prints a tag or
  event of None as empty, and stops at a limit on one map's brush polygons.
  `ut-ref`'s average leaves out views that compared nothing.

- **Typing in the map launcher no longer stalls** (UTA-0184)
  Each letter of a note or a map's name waited for the disk, which on a busy
  one took up to half a second. The launcher now saves when you pause, and
  before you leave the map or quit.

- **No more hitches where two pieces of floor meet** (UTA-0687)
  Very rarely, a player pressed hard against the ground lost an instant's
  movement on crossing the join between two floor pieces.

- **Decorations from older custom packages appear in baked maps** (UTA-0667)
  Some custom models failed to load, so
  maps with Jurassic dinosaurs, spinners, city props and other custom
  decorations baked without them. On MH-LostInTime alone 289 placed
  decorations were missing. Re-bake maps baked before this.

- **Walking works on maps with a door or lift that has no solid shape** (UTA-0462)
  On AS-Guardia and other maps, G refused to walk because one mover had
  no surface to collide with. Such a mover now blocks nothing and walking
  starts.
- **A rocket that hits you directly explodes where the original's does** (UTA-0498)
  The blast went off slightly away from where UT99's does, so its push
  was off by about 2 units a second.

- **Tool fixes from the 2026-12-03 review** (UTA-0539, UTA-0553, UTA-0554, UTA-0555, UTA-0556, UTA-0557, UTA-0524, UTA-0537)
  `ut-paths --suspect-spots` now checks maps that have no exit. `ut-dump`
  exits 1 when its output cannot be written, and `--embedded` sizes each
  monster as the game does in play, so fewer free monsters are called
  stuck. `ut-bound-scan` takes `--tolerance` anywhere on the line and no
  longer counts a broken bound as clean. `ut-export` writes valid files in
  rare cases, and a refused camera path no longer leaves a `.glb` behind.
  `ut-export`, `ut-mix`, `ut-shot`, `ut-bound-scan` and `ut-origin`
  answer `--help`. `ut-record` and `ut-compare` refuse a work folder inside
  the game's install, and never write to the install. `ut-tour` reports a
  game crash or its own fault as broken, and tidies up when it is stopped.

- **Game and viewer fixes from the 2026-12-03 review** (UTA-0547, UTA-0548, UTA-0549, UTA-0550, UTA-0551, UTA-0552, UTA-0563, UTA-0564, UTA-0565)
  `ut-ants` now keeps a log, `ut-ants.log`, in `~/.local/state/ut-ants/`
  on Linux and `%LOCALAPPDATA%\UT_Ants\logs\` on Windows, and the tools
  print their log lines on standard error. The Pulse Gun's beam stops
  humming when its ammo runs out; a shock combo spends 2 ammo on top of the
  shot, and none when fewer are left; the second gun's first shot flies
  straight. Teleporters and jump pads give the same result with every
  compiler, and a body sliding past a pillar's edge no longer stops dead.
  The launcher honours `--no-gamepad`. In the viewer, an open console
  takes gamepad input too, a minimised window still reads a typed `quit`,
  `where` no longer reports a leftover view tilt after `goto`, and an
  actor whose ambient sound is a bare name stays silent. A weapons file
  that does not read back the same, or loops its splits, is fixed or
  refused; a dead zone of 1 no longer breaks the sticks; and a broken sound
  sample plays as silence. Every map must be baked again.

- **Drawing fixes from the 2026-12-03 review** (UTA-0544, UTA-0545, UTA-0546, UTA-0562)
  Surfaces with their own special lighting now shine under highlights like
  every other surface. From under water, glass no longer shows the sky, and
  only flames standing in water fade. A lamp's glow flickers with its flame.
  A spotlight whose cone is closed no longer lights anything. Maps with very
  large sets of pictures load on graphics cards that limit how much memory
  one block may hold, and a card that cannot hold the scene's buffers is
  refused at start with a reason.

- **Baking fixes from the 2026-12-03 review** (UTA-0541, UTA-0542, UTA-0543, UTA-0560, UTA-0561)
  Cloth and water on doors, lifts and other moving parts no longer sway.
  Decorations are lit from all of their faces, a moving part's starting
  place always counts towards its shadow, and a few unusual map files that were
  misread or refused now bake. `ut-bake` refuses `--replacements` with
  `--no-replacements`, or either one where nothing is baked, and a failed
  bake now names the material that failed and why. Every map must be baked
  again.

- **Coming out of a teleporter faces you the way the map's author set** (UTA-0527)
  On the many Monster Hunt maps whose teleporter exits are the map's own
  PlayerDest, you now arrive facing the exit's own direction, as in the
  original. Before, the way you faced depended on how you went in. Every map must be
  baked again.
- **Changing your mind mid-switch puts the half-raised weapon away as in the original** (UTA-0502)
  Switch again while a weapon is still coming up, and early on it goes
  straight back down, quicker the less it had risen. Late on, it
  finishes rising first, then goes down. Before, it always went down
  the slow way.
- **Switching weapons takes as long as in the original, at every frame rate** (UTA-0501)
  A switch now puts the old weapon down, then brings the new one up,
  each for its own time, as the original does. Before, the first shot
  could come two frames early at 30 frames a second. The switch sound
  now plays as the new weapon starts to rise. A weapons file is now
  version 2, with `put-down` and `bring-up` in place of `switch-time`.
- **The flying camera stops at doors and lifts** (UTA-0342)
  In the map viewer the camera stopped at walls and flew straight
  through a closed door or a lift. It now stops at them as it does at a
  wall. On AS-Frigate a door it used to cross now holds it on both
  sides.
- **A jump against an edge no longer leaves the player hanging in the air** (UTA-0479)
  A body that brushed an edge while jumping could creep to within a
  hair of it and then stop for good, neither falling nor landing. It
  now steps back and slides on. On DM-Deck16][, 49 of 198 test jumps
  hung this way; none does now. Working out where a jump will land is
  about 40% cheaper there as a result, and its worst case a third of
  what it was.

- **A metal with no roughness setting of its own no longer shines too sharply** (UTA-0455)
  A surface with no roughness map drew at roughness 0.5 rather than the
  material generator's default of 0.75. Since highlights reach only glossy
  materials, this showed on metals without a map: their glint was smaller
  and brighter than intended.

### Security

- **A map, bundle or recipe built to cause trouble is refused, not obeyed.**
  A crafted file could make baking hang, take far more memory than its size,
  or crash; each such case found in the 2026-12-03 review now refuses the file
  or skips the one broken part, and the rest of the map bakes as before.
  (UTA-0530, UTA-0531, UTA-0532, UTA-0533, UTA-0534) The 2026-12-23 review
  found more, now closed the same way. (UTA-0692, UTA-0693, UTA-0694,
  UTA-0695, UTA-0697, UTA-0698, UTA-0699, UTA-0708)

- **Names inside map files can no longer play tricks on your terminal.**
  A name holding a hidden control sequence is shown escaped in messages, the
  log and the tools' JSON output, so it cannot change or clear what the
  terminal shows. (UTA-0535, UTA-0536, UTA-0643, UTA-0710)

- **Security problems can be reported privately.**
  `SECURITY.md` says what UT_Ants trusts and checks, and how to report a
  problem through GitHub without making it public. (UTA-0598)

## [0.1.0] - 2026-11-04

**Theme:** Bake and render.

### Added

- **ut-bench accounts for every millisecond of a frame** (part of UTA-0352)
  `ut-bench frame` now times the fire upload, the depth, solid,
  see-through and flame passes apart, the work before the GPU is given the
  frame, its recording, and what is left (submit, blit and wait). It also
  reports every pipeline's shader statistics where the driver offers them:
  registers, spills and waves per stage. The frame report's schema is 2.

- **ut-dump says when an exit's or waypoint's class was not fully read** (UTA-0409)
  Each `exits` and `waypoints` element now ends with `chainEnd`, as
  `wiring.actors` has. Anything but `root` means the class defaults were
  read in part or not at all, so a blank tag or a null position there is
  not an answer. Before, such an exit looked the same as one with no tag.

- **Bounced light no longer seeps through thin floors and walls** (UTA-0397)
  Bounced light is stored on a grid, and a surface blended in grid points
  on the far side of a thin roof or wall. In TheBoat's sand room the tops
  of the walls glowed with light from the lit hold above. Each grid point
  now records how far it can see along each axis, and lights nothing past
  that. Measured against exact light, the room's bounce error almost
  halves; one AS-Frigate view comes out slightly worse. Bundle format 32,
  baker revision 67: re-bake every map.

- **TheBoat's sea no longer shows a stone triangle** (UTA-0396)
  The map cuts a small pit through its sea floor, and the pit's wall
  showed as a triangle in open water, in the original game too. A recipe
  may now hide a brush and draw the surface it cut through over the hole
  (recipe version 8). TheBoat's recipe hides that pit. Re-bake TheBoat.

- **The map analyser tells a sky room from a sky dome** (UTA-0380)
  `ut-dump --surface-list` now names the zones each surface faces, and
  each zone's actor. `scripts/map-analyser.py` uses them to class every
  sky zone as a room, a faceted room or a dome, and to count its lit
  faces: lit flat faces are what made a sky look like a box (UTA-0345).

- **TheBoat's lower decks are lit by lanterns** (UTA-0344)
  The decks below MH-()mG-TheBoat-V2mini-BP's hull were nearly black.
  Its recipe now adds 18 lamps, copies of the cabin lantern's light,
  so those rooms are bright enough to play. A recipe lamp may name a
  lantern model of the map to wear (recipe version 6); it shows once
  the renderer draws models. Re-bake TheBoat.

- **The map launcher takes a visual name and a possible duplicate per map** (UTA-0386)
  Tab from the list reaches two new one-line fields above the notes.
  The visual name shows beside the map's file name in the list. A map
  marked as a possible copy of another shows in amber, for a later look
  at which one to keep. Both save as you type, one file per map in the
  map-marks folder beside the notes.

- **Flags, sails, curtains and water move** (UTA-0055)
  Cloth hung on two-sided or see-through surfaces sways in a breeze,
  pinned where it hangs from. Water and lava rise and fall in slow
  waves, still at their edges. Re-bake every map: bundles are now
  format 29.

- **The launcher, --help and the README carry a disclaimer** (UTA-0378)
  It says UT Ants includes none of Epic's content, needs your own copy
  of Unreal Tournament, and is not affiliated with or endorsed by Epic
  Games.
- **ut-bench says which drawing step a frame's time goes to** (UTA-0351)
  Beside each view's frame time it prints the GPU's own time for the
  shadows, the light clustering, the fog, the main draw, the bloom and
  the final image, so a slow map's cost can be pinned on one step.

- **A map's recipe can switch the map's own lights off, and MH-!SD0!ForbiddenMansion is lit by lamps at its lanterns instead of flood lights** (UTA-0308)
  Seven lights that flooded the mansion evenly are switched off, and a
  lamp at each of its lanterns lights the rooms around it. With added
  lamps turned off, the switched-off lights come back, so a map is never
  left dark. A lamp no longer needs a fitting to copy. Maps must be baked
  again.

- **The 127 maps added to the install on 2026-10-07 are baked, and MH-FAZI(V2)+ and DM-Brock get a sun where their skies paint one** (UTA-0334)

- **A map with a clear sky can have a sun** (UTA-0338)
  A map's recipe can place a sun in its sky. It lights the level and casts
  its shadows from there, lights players and moving parts where they stand
  in the open, and shows as a bright disc in the sky and in water. Maps
  must be baked again.

- **The sky lights open areas softly** (UTA-0292)
  Light from a map's sky now reaches the rooms open to it, as daylight
  would. Maps must be baked again.

- **ut-ref measures the game's lighting against exact light** (UTA-0292)
  It traces how light really travels in a map, using the same rules the
  baker uses, and scores the renderer's picture against it view by view, so
  lighting changes are judged by numbers. `ut-bake --light-materials` and
  `ut-shot --light-terms` give it what it reads.

- **ut-dump lists a map's MonsterWaypoint actors with their Position** (UTA-0332)
  For UT_MonsterHunt, which reads the order a map's monsters are meant
  to be hunted in.

- **ut-bound-scan lists the spots in a map where the original game can fail to draw part of the picture** (UTA-0328)
  It finds walls and floors left outside the box the game uses to decide
  whether to draw them, one JSON line per spot, for UT_MonsterHunt's map
  checker.

- **map-pic saves the picture a map ships with as a PNG.** (UTA-0316)
  `map-pic <install> <map.unr> <out.png>` reads the map's LevelInfo
  Screenshot texture, in the map or in another package, and prints
  `preview`; a map with none prints `none` and writes nothing. For
  UT_MonsterHunt's server launcher and our own map browser.

- **A developer's tool, ut-compare, that puts the original game's frame beside ours from the same camera.** (UTA-0306)
  It runs the original client headless from a read-only copy of the
  install, then draws ours with ut-shot at the same camera and size.

- **Natural textures (rock, dirt, plaster) no longer show the same patch repeating in a grid** (UTA-0277)
  The bake judges each texture from its picture: natural ones are drawn
  so their repeats do not line up, from the Medium tier; bricks, planks,
  panels, trims and signs stay exactly where the mapper put them. A
  texture it cannot judge is drawn as before and listed in the bake
  report; scripts/tile-questions.py makes a picture of it and of where
  it sits, and the answer goes in tile-kinds.txt in the data folder,
  read each time a map loads. Bundles are format 22, baker revision 40,
  so every map bakes again.

- **Map recipes: a small hand-written file of our own changes to a map, which the baker applies** (UTA-0113)
  A recipe sets which of a map's surfaces are metal or glow, how rough
  they are, how much to enlarge them, and a friendly name. `ut-bake`
  takes one with `--recipe`, else from your own recipes folder, else
  from the game's. Its settings apply after the built-in material
  library, and the bake is named apart from one without it. A misspelt
  line stops the bake and names the line.

- **Walls show the original's fine grime and scratches up close (UT99 detail textures)** (UTA-0275)
  The bake stores each texture's DetailTexture as `<id>:detail`, and the
  renderer multiplies it in near the camera, fading out by 520 units, with
  grain size and fade fitted to paired captures of the original. Maps need
  re-baking (baker revision 37).

- **Glowing plasma and warp effects churn as in the original instead of sliding** (UTA-0270)
  Ice-style effects now draw their second, rippled layer, which bends the
  picture beneath it as it slides, measured from the original game. Maps
  are baked again (format 20).

- **Specks drift in the water around you** (UTA-0215)
  Under water, faint specks float and rise slowly around the player and
  stay put in the world as you swim past them, from the Medium quality
  setting up.

- **Shafts of light fall through the water** (UTA-0215)
  Under water, lamps above the pool now scatter in the water as soft
  upright beams that drift slowly, cut by the shadows of anything in their
  way, from the Medium quality setting up.

- **Light ripples across floors and walls under water** (UTA-0215)
  Surfaces in a water zone now carry a moving net of bright lines, the
  caustics a rippling surface casts, from the Medium quality setting up.
  They show from above the water as well as from below.

- **Under water the view takes the zone's own tint, fades with distance, and wobbles gently** (UTA-0215)
  Zones now record whether they are water and the original's view tint.
  With the camera's head in one, the frame is tinted exactly as UT99
  tints it, far things fade into the water's colour, and the picture
  wobbles faintly. Bundles are format 19, so every map is baked again.

- **Large walls and floors vary gently in brightness across a room, so a repeated texture no longer reads as one patch stamped in a grid.** (UTA-0180)
  Panels, trims and signs stay exactly where the map's author put them.
  Drawn at the Medium quality setting and above. No map needs baking again.

- **Glowing pools of lava, acid and waste, and glowing screens and lamps, now cast their colour onto the walls and floors near them.** (UTA-0161)
  The light is worked out when a map is baked, so it costs nothing while
  playing. Maps lit mostly by full-brightness surfaces are not flooded.
  Baker revision 33: every map must be baked again.

- **Rivers, conveyor belts and scrolling signs that slid along in the original slide again, each at its own area's speed.** (UTA-0269)
  A surface the original panned by itself now pans at the same rate,
  faster or slower where the map's author set its area's speed.
  Bundle format 17 and baker revision 32: every map must be baked again.

- **Water reflects the sky or the room around it, faint looking straight down and strong across it, and its picture no longer repeats in an exact grid.** (UTA-0089)
  Water and slime under an open sky reflect the sky; elsewhere they
  reflect the room's own bounced light. Far off, the water's picture fades
  to its average colour. Drawn at the Medium quality setting and above; on
  Low, water looks as it did. No map needs baking again.

- **Water, slime, lava and the other textures that moved by themselves in the original move again.** (UTA-0105)
  Rippling textures drift and ripple, and on lit surfaces the light on
  them ripples too; glowing lasers and plasma slide and swirl the way the
  original moved them. Each texture moves by its own original settings.
  Bundle format 16 and baker revision 31: every map must be baked again.

- **Fires are drawn the modern way: moving shader flames that face the player, glow, and flicker the light beside them.** (UTA-0263)
  Torch sheets become upright camera-facing flames, so they are never
  paper-thin edge on; large fire-covered surfaces get the same moving flame
  on the surface. Flames feed bloom. Bundle format 15 and baker revision 30:
  every map must be baked again.

- **ut-bench also times frames: still at each camera, and moving between them.** (UTA-0129)
  It draws a baked map with no window and prints each view's and
  each move's frame time, beside the graphics device, the machine and
  the build. A developer's tool; nothing a player sees changes.

- **A developer's tool, ut-bench, that says which step of baking a map takes the time.** (UTA-0129)
  It bakes each map several times and prints each step's time beside
  the machine and the build it was measured on, and checks that every
  run made the same bundle. A bake now records how long each of its
  steps took. Nothing a player sees changes.

- **ut-bake --texture-cache keeps made textures between bakes** (UTA-0148)
  Baking a map again takes about half the time, byte for byte the same
  bundle. Off unless asked: maps share few textures, so a new map gains
  little.

- **A map whose textures exceed the memory budget can be opened with smaller textures, on request** (UTA-0245)
  ut-bake --fit-budget, or Ctrl+F in the launcher after a refusal, shrinks
  the textures until they fit: invented upscale detail goes first, original
  detail only after. The default still refuses, and a fitted bake is named
  apart from a full one. MH-RiseOfEvil_V2 now opens at 476 MiB, losing no
  original detail.

- **ut-dump --surface-list lists every BSP surface with its built flags, owning brush and position.** (UTA-0213)
  A new option makes the map-reading tool list every wall and floor face on its own, so the sister project can check whether one particular wall is solid.

- **ut-dump's exits report how each is triggered; no exit in the reference library is won by shooting it** (UTA-0130)

- **The navigation library names each bot path's reach flags and decides whether a given pawn may take it** (UTA-0085)

- **ut-bake --check names the install's Unreal Tournament version and warns unless it is 469** (UTA-0117)

- **The renderer's device tests run under the Vulkan validation layer and fail on any error it reports** (UTA-0138)

- **ut-bake warns when a package name two install files share hides an object the map asks for** (UTA-0141)

- **ut-dump gives each navigation node its own Paths, upstreamPaths and PrunedPaths, and each edge its reach-spec index** (UTA-0198)

- **ut-dump gives each navigation node its location, and lists each map's MonsterEnd-family exits** (UTA-0189)

- **The local push check runs GitHub's three legs: GCC 14, Clang 19 and MSVC** (UTA-0207)
  scripts/ci-matrix.sh runs scripts/ci.sh once per leg, MSVC on the
  Windows test machine over SSH. An unreachable machine is reported,
  not blocking.

- **ut-dump's output has a written contract, and each map now reports how many of its actors belong to a class that could not be traced.** (UTA-0012)
  docs/specs/UTA-0012-ut-dump-output-shape.md names every key and its
  meaning. packages[] stays in path order: key on `file`. `schema` moves
  only when a key is removed, renamed or retyped, or its meaning changes.
  The new level.chainsUnresolved needs no flag. Such actors silently drop
  out of the navigation graph, so a map with a broken network no longer
  just looks small.

- **ut-dump can list which switches and triggers in a map fire which others** (UTA-0172)
  `ut-dump --wiring-graph` now writes out every actor in a map with its
  class family, its tag and the events it fires. That is enough to work
  out, from the map file alone, whether anything in the map can ever open
  its exit -- a question that previously needed the old map editor, and
  could not be asked at all about the eleven maps that have no editor
  export. Checked against a full library sweep: of 1332 maps with an exit,
  four can never open theirs, matching an independent survey done the old
  way.

- **ut-shot can redraw a saved capture exactly as it was taken** (UTA-0199)
  A capture folder already wrote down the quality tier, the picture size
  and the moment in time it was drawn at. The screenshot tool had no way
  to be told any of them, so drawing that view again gave a different
  picture. `--from-capture <folder>` now takes the lot from the folder
  itself, and `--tier`, `--render-scale` and `--light-time` set them by
  hand -- so the same view can be drawn deliberately at another quality
  to see what that changes.

- **ut-dump lists a map's surfaces by texture and flags** (UTA-0201)
  Each map now reports which textures its walls, floors and water use, how
  each surface is flagged, and how many are actually drawn. A surface
  nothing draws shows as zero -- which is how the water fault above was
  found.

- **F12 in the viewer saves a capture folder** (UTA-0191)
  Press F12, or the pad's left face button, and the viewer writes one
  folder per press beside its notes: the frame exactly as shown, the same
  view drawn without exposure or the tone map so it can be measured, the
  camera on its own in the form ut-shot reads, and a text file naming the
  map, the bundle's hash and format, the baker that made it, the build's
  commit, the quality tier, the sizes and the light time. The screen
  flashes once as the second image is drawn.

- **Baked ambient occlusion: corners and creases get a soft shadow, at every quality tier.** (UTA-0164)
  The bake measures how enclosed each patch of every lit surface is and
  stores it in a new AOCC section. The renderer darkens indirect and
  ambient light by it, never a lamp's own. Bundle format 14: bake maps
  again. Spec docs/specs/UTA-0164-ambient-occlusion.md.

- **Press P in the viewer to write down exactly where the camera is** (UTA-0190)
  The controller's Share, Create or View button does the same. From the
  launcher the line lands in that map's notes; it is the camera line
  ut-shot reads, so a problem seen while flying can be drawn again.

- **The controller's Options button closes a map** (UTA-0183)
  Options on a PlayStation controller, or Menu on an Xbox one, closes the
  map as Escape does, returning to the map launcher when it opened the map.

- **Outdoor maps show the sky their author built, not a flat tiled texture** (UTA-0163)
  In UT99 a sky surface is a window onto a separate sky room built into
  the map. When a map loads, the renderer now draws that room once, in
  six directions from its SkyZoneInfo, and each sky surface shows it in
  the direction you look, so the sky turns with you and never moves. 1,037
  of the reference install's 1,436 maps have a sky zone. For now the sky
  is still: panning clouds hold their place, and a SkyZoneInfo's own
  rotation is not applied. On AS-Frigate the sky draws about twice as
  bright as in UT99. UTA-0178 fixed the haze part of that; the sky's own
  part is UTA-0187.

- **`ut-ants <install>` opens a launcher listing every map in the install** (UTA-0170)
  Type to filter, Enter bakes the picked map (kept for next time in
  the per-user cache) and flies it in a second ut-ants. A map that
  fails to bake is listed as failed with the baker's reason. Each map
  has a notes box, saved as you type to one text file per map in
  ~/.local/state/ut-ants/map-notes. A gamepad's pad picks and its
  bottom face button opens.

- **Fly the camera with a gamepad, such as a PlayStation or Xbox controller.** (UTA-0167)
  The left stick moves and the right stick looks. The right trigger or
  shoulder goes up and the left goes down, pressing the left stick flies
  faster, and the top face button turns the flashlight on and off.

- **Volumetric fog, light shafts and a flashlight** (UTA-0015)
  From the Medium tier every map draws a light haze that shadowed
  lights scatter through, so walls cut visible beams. A light its
  author made volumetric glows and thickens the air when the camera
  and the light are in a fog zone, as in UT99. F toggles a flashlight
  on the camera. Bundles are format 12: bake maps again.

- **Glowing surfaces glow past their edges: emissive bloom on every quality tier** (part of UTA-0053)
  Only a surface's emission feeds the glow, so lit walls do not bloom.
  The renderer shrinks the emission through five half-size levels and
  blurs it back up, as LearnOpenGL's physically based bloom does after
  Jimenez's Call of Duty: Advanced Warfare talk, and adds 0.04 of it
  before exposure. Colour grading, anti-aliasing and sharpening from the
  same roadmap item are still to come.

- **Strip lights: a row of identical lights along one fixture lights a band, not a string of round pools.** (UTA-0162)
  The bake marks each row as one strip, led by its lowest-numbered light.
  The light model, cluster culling, shadows and the probe bake light
  from the strip's nearest point. Bundles move to format 10, so every
  map must be baked again. Exposure is re-fitted to 3.0 against the
  original game's frames, since strips drew the map darker.

- **Parallax occlusion: baked surfaces show recessed depth from Medium tier up** (UTA-0040)
  Make flat walls actually look deep. A brick wall stops being a picture of bricks and gains real recesses you can see into as you move past it.

- **ut-ants' flying camera stops at the level's walls and slides along them** (UTA-0158)
  The camera can fly around the map freely but can no longer pass through walls or leave the map, just like watching before a match in the original game.

- **AMD FSR 1 upscales the dynamic-resolution picture, replacing the bilinear stretch** (UTA-0154)
  When the game lowers its internal resolution to keep frames smooth, the picture is enlarged with AMD's sharper upscaler instead of looking blurry.

- **ut-ants opens borderless fullscreen at the desktop's resolution; --windowed opens a resizable window** (UTA-0153)
  The game fills your whole screen at its real resolution instead of opening in a small window.

- **Quality tiers and dynamic resolution: the renderer picks low, medium, high or ultra and lowers its resolution to hold 60 frames a second** (UTA-0051)
  The tier comes from the graphics card's memory, or from `ut-ants --tier`.
  Below 60 frames a second the scene draws into a smaller region and is
  stretched to the window, down to 50%, 60% or 75% of full size by tier;
  ultra never scales. Later effects declare the tier that switches them on
  in one table (docs/specs/UTA-0051-quality-tiers.md).

- **ut-ants, the game client: open a baked map and fly through it** (UTA-0016)
  `ut-ants <install> <bundle>` checks the install with ut-bake, opens the
  map at its first PlayerStart, and flies a free camera through it: the
  mouse looks, W A S D fly, Space and Ctrl rise and sink, Shift is
  faster. There is no gravity or collision yet. SDL3 is now fetched for
  the window and input, and the build asserts that ut-ants links no
  package reader, material generator or baker (design rule 2).

- **ut-dump --ndjson writes one package per line, so a script can read a map library one map at a time** (UTA-0145)
  The first line is a header holding the schema; each following line is
  one package's object, as in the default output's packages[], in the
  same order. The default output is unchanged.

- **ut-paths: each exit with no route now says what its walk graph meets** (UTA-0139)
  The per-map JSON gains `noRoute` on every exit: `null` when a route
  was found, else `startOffGraph`, `exitOffGraph`, `teleporter`,
  `mover` or `walled`. It names what the tool's walk model meets, not
  the map's cause. `schema` stays 1; the run summary is unchanged.

- **`upkg` answers which packages a package imports, as a supported call.** (UTA-0070)
  `upkg::importedPackages` returns each package once, in import-table
  order. Its rule is part of the contract: an import whose outer is null
  names a package; one with an outer names an object inside a package.
  The baker's bake-name closure and `ut-dump` now call it instead of each
  keeping a copy of the walk. Neither output moves: `ut-dump`'s lists are
  identical across the reference map library, and bake names are
  unchanged.

- **`ut-dump` reports each map's Title, Author and whole-map monster capacity.** (UTA-0101)
  Every map gains `levelInfo` and `levelSummary`, each with the map's
  own `title` and `author` (null where the map sets none). The LevelInfo
  is the one the level's actor list names, not merely the first in the
  file. Text that is not UTF-8 is decoded as Windows-1252. A new
  `monsters` object sums factory capacity through each class's
  defaults, and counts separately factories with no limit, placed
  monsters, and actors whose class could not be resolved. The schema
  number stays 1: these keys are added, nothing is changed.

- **`ut-dump --nav-graph` writes every bot-path node and link, with each link's reach flags and collision size.** (UTA-0136)
  Each map's `nav` object gains `nodeList` and `edgeList`. A node is
  named by its actor name, as a T3D export names it; an edge carries
  from, to, distance, collision radius and height, reach flags and the
  pruned byte, unfiltered. A walking-bot rule applied to those rows
  reproduces the edges `ut-paths` keeps. Without the flag the output is
  unchanged.

- **The quarantine guard refuses a committed map bundle that is not marked authored.** (UTA-0013)
  A new `ut-origin` tool reads each tracked `.utab`'s staged header, and
  the full gate runs the check after the build. A documentation-only run
  skips it and says so.

- **The renderer draws a baked map with Vulkan 1.3, with no display or into a window.** (UTA-0014)
  Lit per pixel with clustered lights, baked probes and cached shadow maps,
  movers placed as the game places them, and a fixed exposure with a neutral
  tone map. Its tests draw real frames on Mesa's software driver, so they run
  on a machine with no graphics card; drawing into a window is checked by hand.

- **`upkg` reads a level's BSP tables, the shape a map is really built from** (UTA-0069)
  Work out the file layout of a level's shape, so the baker can read which surfaces are really solid instead of guessing from the brushes.

- **`ut-paths` says when a map's exit is parked outside the world.** (UTA-0127)
  27 of the 297 maps in the route census have their only MonsterEnd at
  the world corner, where no route to it exists for UT either. The
  per-map JSON reported those exactly like a map whose route we simply
  failed to find -- both read `none` -- so every measurement over that
  set carried them as noise. Each exit now carries an `offWorld` mark
  beside its route, decided on the exit's resolved position and
  independent of the route word, so a consumer can set these aside and
  the remaining `none` rows mean what they say. The file's `schema` is
  unchanged, so UT_MonsterHunt's census keeps reading it.

- **Maps bake the light that bounces off their surfaces** (UTA-0112)
  A bake now writes LPRB: light probes on a 128-unit lattice near the
  level's surfaces, each an ambient cube of one bounce of the level's
  static lights. The probes light walls and moving bodies alike, with no
  second texture coordinate set. The spec also fixes the light model the
  renderer (UTA-0014) will share with the bake: how a light's UT99
  numbers become colour, falloff and a spotlight's cone.

- **`ut-paths` proposes extra bot path nodes for UT99's old maps.** (UTA-0121)
  It reads each EXIT_OFF_NET and PARTITIONED map of UT_MonsterHunt's
  route census from the install, finds where a player can stand from
  the level's collision, and writes one JSON file per map: PathNode
  positions from the part of the network the start reaches toward each
  exit, for UT_MonsterHunt to add (their GAME-0095). Core gains RFC 1321
  MD5, which names each map in the file, and the tools share one JSON
  string escaper.

- **A baked map carries what is solid, for the level and each mover.** (UTA-0111)
  A new section, `COLL`, holds Unreal Tournament's own collision tree
  from the level's world and from each mover's brush, with each
  surface's outline and the game's hull boxes. The movement model and
  the physics world will both read it, so they cannot disagree about a
  wall. A mover's tree sits in the same space as its shape.

- **A baked map carries its doors, lifts and other movers.** (UTA-0119)
  A new section, `MOVR`, holds each mover's shape in its own space, with
  the position, rotation and second scale that place it, so the renderer
  can draw it where the level puts it and a later item can move it. A
  texture only a mover wears now gets its material made.

- **A baked map carries its lights, and where every actor stands.** (UTA-0110)
  Two new sections. `PLAC` holds each placed actor's own settings, and a
  table of the classes they belong to, each with its parents and merged
  defaults. `LITE` holds each light with UT99's own light numbers, taken
  from the actor and then its class. `upkg` gains `resolveClass`.

- **A bake now carries each level's walls, floors and ceilings as triangles** (UTA-0109)
  A new `GEOM` section holds every surface Unreal Tournament draws, as
  triangles with positions, normals and texture coordinates, grouped by
  material and by the game's own surface flags, which pass through
  untouched. Polygons wound the wrong way are turned round and ones with no
  area are dropped. A texture's `DrawScale` sets how large it tiles.

- **`ut-bake` bakes a map from your install into a bundle, and checks an install** (UTA-0011)
  `ut-bake --check <folder>` says whether a folder holds Unreal Tournament,
  and what is missing if not. `ut-bake --install <folder> --out <dir> <map>`
  bakes one map into a `.utab` holding its room map, both bot graphs and
  its materials. A bake is named by the SHA-256 of the map, the packages it
  draws on and the baker version, so an unchanged map is found in the
  cache rather than baked again. Standard output is one JSON object. The
  level's shape, lights, collision and baked light come in later items.

- **umat: a curated material library, found by a fingerprint of each texture's picture** (UTA-0010)
  An entry marks a texture metal or glowing, and reaches every copy of
  its picture, renamed or not. It ships with a seed derived from what
  the textures say about themselves. Its digest is the baker version's
  share (UTA-0011).

- **umat turns a 1999 texture into a modern material** (UTA-0009)
  Each texture is enlarged with a Lanczos filter and gains normal,
  roughness and height maps derived from it, plus a glow map where marked,
  all with full mip chains and block-compressed. The same input gives the
  same bytes on every compiler and thread count. Masked textures get a
  separate see-through variant, and materials are named by package and
  group so two creators' textures never clash.

- **Textures are block-compressed, and a map's texture memory is measured against a budget.** (UTA-0052)
  The baker's texture step can squash a texture into the compressed
  formats a graphics card reads directly (BC4, BC5 and BC7), limit how far a
  small texture is enlarged, and add up the video memory a map's textures
  need. A map over the budget is refused with its textures listed largest
  first; nothing is quietly shrunk to make it fit. Nothing calls this yet:
  the baker that will is UTA-0011.

- **`ubundle` defines the `.utab` container and the origin field that travels with it** (UTA-0008)
  Our own file format for a finished level -- and the one field that
  records whether any of its content came out of somebody's copy of
  Unreal Tournament. A tool that must not link the engine can read the
  first sixteen bytes and answer that question alone.

- **`umap` partitions a level into rooms and answers which room a point is in** (UTA-0007)
  A level's own zones become rooms, each with a traced 2D outline and a
  floor band, plus a lookup that answers which room any point falls in.
  The map screen has something to draw and the server has something to
  record exploration against; neither needs the package reader.

  Outlines are traced from the level's own geometry rather than drawn as
  rectangles, and rooms are split into floor bands, so a tower reads as
  floors rather than as one flattened blur. A zone occupying two separate
  volumes is one room with two parts. A room too thin to catch a sample is
  kept and reported rather than dropped silently.

  Two libraries from one directory: the runtime links the room types and
  the lookup alone, and the builder that reads packages is bake-side only.
  Both link closures are asserted when the build is configured, because a
  convenience dependency added later is how that boundary stops being
  checkable with nothing else failing.

- **`unav` extracts a level's navigation graph and its event-wiring graph** (UTA-0006)
  Two graphs every UT99 level already contains, pulled out as data: where
  a player can walk, and which switch opens which door. The first joins
  the level's reach specs onto the navigation points a designer placed;
  the second matches an actor's `Event` onto every actor carrying that
  `Tag`. Neither needs the original engine running.

  An event reaches EVERY actor carrying the tag, not the first -- one
  switch commonly opens a bank of movers, so a single target would be
  wrong about most of the map library. An event naming a tag no actor
  carries is kept and reported rather than dropped, because it is the only
  record that an author wired something and the target went away.

  It ships as two libraries. The graph types and their queries link
  nothing but the core, so the game can hold a graph without the package
  reader; the builders link the reader and run at bake time only. Both
  link closures are checked when the build is configured, which is what
  keeps that boundary honest rather than aspirational.

- **`upkg` reads a level's bot path graph** (UTA-0057)
  `readLevel` returns a map's actors and its reach specs -- the directed
  connections between navigation points, each carrying the collision size
  it was built for. A navigation point's `Paths` entries index that array,
  which is what lets the connections between waypoints be read without
  running the game.

- **upkg reads class tables, default properties and ancestry across packages** (UTA-0005)
  Works out what a custom actor IS -- what it descends from, and the
  values its author set on it -- by reading the class table rather than
  by running any of its code. The parent chain is followed across
  package boundaries, so a monster defined in one file can be walked to
  a base class in another, and the defaults are merged down that chain
  the way the engine itself resolves them.

  Reaching those defaults meant walking each class's compiled script
  instruction by instruction, because the only length the file records
  is the size the script occupies in memory rather than on disk. Nothing
  is executed: each instruction's operands are read only to learn how
  wide it is.

  Proven against a full Unreal Tournament install: 18,428 class exports
  across 889 packages, every one consumed exactly, and 13,814 ancestry
  chains walked. A package whose content is missing ends the walk
  saying which file or class it wanted, rather than failing.

- **upkg reads typed level content: polygons, palettes, textures and sounds** (UTA-0004)
  Reads a package's brush polygons with their textures and surface flags,
  its palettes, its textures -- including the second block-compressed image
  set later packages carry -- and its sounds. Every reader either consumes
  its object's bytes exactly or reports the file as malformed; it never
  returns half an answer. Proven against a full Unreal Tournament install
  on Linux and Windows.

- **upkg: read the Unreal Engine 1 package container.** (UTA-0003)
  Open a UT file and work out what is inside it -- the index of names and objects. Nothing is drawn yet; this is learning to read the format.

- **Prove the numeric contract holds across GCC, Clang and MSVC.** (UTA-0049)
  The build now sets floating-point contraction and fast-math off on every
  compiler, and refuses to configure if a conflicting flag is passed in. A
  test locks the result by exact bit pattern on GCC, Clang and MSVC, so a
  map baked on one machine cannot quietly differ from the same map baked on
  another.

- **core: the error type, the logger, the filesystem and the job system** (UTA-0002)
  The shared foundation every other part is built on. Failures cross a
  module boundary as std::expected<T, Error>; one logger carries a
  category per part; configuration, cache and logs resolve to where the
  platform puts them; and one job system spreads work across cores while
  the simulation stays single-threaded. The build gains a ThreadSanitizer
  step, which is how the job system's thread-safety is measured.

- **Queued: the game updates itself, signed and opt-in** (part of UTA-0042)
  Filed as planned work, not shipped. Modelled on finbreak, whose post-mortems record four releases lost to the relaunch step alone.

- **A quarantine guard, so nothing of Epic's can be committed**
  Refuses any tracked path under content/ or matching a quarantined Unreal format. Its extension list is parsed out of .gitignore rather than copied, so the guard cannot pass what git was quietly ignoring.

- **A CI pipeline and a local gate that share one list of steps** (UTA-0041)
  scripts/ci.sh owns the steps; the GitHub workflow calls it and duplicates none of them, so a green run locally means a green run there. It runs before every push via the hook, over the commits being pushed rather than the working tree. A documentation-only push runs the documentation checks -- not nothing, and not the full build.

- **Build system, test harness and the synthetic-package fixtures.** (UTA-0001)
  CMake + Ninja, C++23, Catch2 v3.16.0 fetched by the build rather than installed. The suite passes on a clone with no Unreal Tournament present, which is what S7 is measured on; a second tier behind UTA_REAL_ASSET_TESTS runs against a real install and refuses to configure without a path.

### Changed

- **Haze costs up to a millisecond less a frame** (part of UTA-0352)
  The fog pass lights half its volume each frame, in turn, and keeps last frame's light for the rest. Still pictures move by at most 3 levels out of 255. Average over 8 views on an RX 6600 at High, 2560x1440: DM-ArchNemesis 2.25 to 1.27 ms, DM-FoT-SimpleX 1.88 to 1.07 ms, DM-CastleDeck16 0.56 to 0.37 ms.

- **Haze costs up to half a millisecond less on maps with many lights** (part of UTA-0352)
  The fog pass stops working on a light as soon as it adds nothing at a point, and the picture is unchanged. Average over 8 views on an RX 6600 at High, 2560x1440: DM-FoT-SimpleX 2.40 to 1.88 ms, DM-ArchNemesis 2.57 to 2.26 ms, DM-CastleDeck16 0.63 to 0.56 ms.

- **Shadow planning takes 12 microseconds a frame, not 660** (UTA-0443)
  Measured on DM-48SC-InversalLiandri's 859 lights. The plan is kept until the
  lights change.

- **Movers a map can never move are lit like walls** (UTA-0439)
  Some maps build fixed glass and decoration from movers, the parts used
  for doors and lifts, and never let them move. Those now get baked light
  and shadow, as the level does, and cast baked shadows on it, instead of
  working out every light per pixel. Maps must be re-baked (format 33,
  baker revision 72).

- **High may draw at two-thirds of the screen and upscale** (part of UTA-0039)
  The target on the development machine is now 2560x1440 upscaled to its
  4K screen, so High's lowest render scale is 2/3 instead of 0.75. Dynamic
  resolution can drop that far to hold 60 fps.

- **class-census names an over-long ancestry chain "too deep", not "cycle"** (UTA-0424)
  A chain still going after 64 classes with no repeat was counted as a
  cycle. It now has its own line, as upkg's walker refuses it. The
  reference install has no such chain, so its census is unchanged.

- **Light bounces more than once** (UTA-0254)
  Bounced light now carries on bouncing: a lit wall lights the next
  one, which lights the one after. Open, sunlit areas gain the most,
  and rooms lit only by bounced light get brighter too. Re-bake every
  map.

- **Shadows on doors and lifts are finer on busy maps** (UTA-0322)
  The shadow map's room now goes first to the lights that shine near a
  door, lift or other moving part, since only those shadows are drawn
  from it up close. Lights that only light the haze take what is left.
  Uses no more video memory.

- **Baked shadows stay sharp on large maps** (UTA-0322)
  A map's stored shadows may now take up to 64 MiB of video memory
  instead of 16, so big maps no longer fall back to coarser shadows.
  The graphics card must handle images 8192 pixels wide, which the
  Medium setting already needed. Re-bake every map.

- **Bounced light is four times stronger, the sky lights the level, and the flat zone fill is gone** (UTA-0292)
  A surface now sends on four times its texture's brightness, capped at
  0.9, because UT99's textures are stored about four times darker than
  the materials they show. A probe ray that meets the sky carries on
  from the sky view, so open areas get sky light. The flat zone ambient
  no longer lights anything: measured against a path tracer it added up
  to 1.6 times the true light. Baker revision 45; every map must be
  baked again.

- **Large maps draw faster: a light that cannot reach a point no longer has its shadow checked there.** (UTA-0323)
  On DM-Bishop at 4K this took a frame from about 80 ms to 65 ms
  with no change to the picture; the baked shadow mask (UTA-0326) then
  brought it to about 18 ms.

- **Shadows on a map's walls and floors are baked ahead of time, so frames draw faster** (UTA-0326)
  The baker now records, for each light, which parts of each surface it
  reaches. The renderer reads that instead of working shadows out every
  frame; moving parts such as doors and lifts still use the live method.
  A surface seen from both sides, such as DM-Crane's sky clouds, is lit
  from whichever side its light is on. Maps must be baked again.

- **ut-paths no longer follows pruned reach specs** (UTA-0266)
  UT's route search does not use them, and on 38 of 861 census maps a
  pruned walking spec has no walking replacement.

- **The mutation probe reports per spec invariant and covers ut-paths** (UTA-0083)
  Each subsystem's mutations live in scripts/mutations/; --coverage
  names the invariants no mutation reaches.

- **ut-bake's report lists only the ten largest textures after a successful bake.** (UTA-0264)
  The rest are counted in a new `byTextureOmitted` field. An over-budget
  bake still lists every texture, and `--full-budget` asks for the whole
  list after any bake. A developer's tool; nothing a player sees changes.

- **Frames indoors draw about twice as fast, and look exactly the same.** (UTA-0260)
  The renderer used to light walls that ended up hidden behind nearer
  walls. It now works out what is in front first and lights each
  pixel once. At 3840x2160 on the highest tier AS-Frigate's indoor
  views went from about 25 to about 13 milliseconds a frame.

- **Baking a map is several times faster, and bakes exactly the same map.** (UTA-0259)
  The soft corner shadows and the bounce light are worked out with
  far fewer wasted steps. No baked map changes, so nothing is baked
  again because of this.

- **Haze is refitted to today's brightness and doubles, to 5e-5** (UTA-0197)
  Measured against the original game on DM-Deck16][, AS-Frigate and
  DM-Fetid at EXPOSURE 5.03. The volumetric glow and fog were rechecked
  and stay where they were.

- **The renderer reads its per-frame light statistics back from cached memory, saving about a third of a millisecond of CPU time every frame.** (UTA-0209)

- **ut-bake makes several texture variants at once, a fifth to a quarter faster, with identical bundles** (UTA-0148)

- **ut-paths builds its walk graph on every core, about five times faster, with identical output** (UTA-0149)

- **Game packages are mapped read-only rather than copied, so the tools hold less memory the system cannot reclaim** (UTA-0144)

- **Test files compile unoptimised, cutting GitHub's gate step by a fifth to a quarter on each leg** (UTA-0150)

- **Lights take UT99's own colour and brightness** (UTA-0165)
  A light's colour and brightness now follow the curve UT99's engine
  uses, read from its binary, instead of a straight line. Dim lights
  draw much brighter than before, so maps lit mostly by dim lights no
  longer look far darker than the original game. Maps must be baked
  again.

- **Each area of a map gets the background light its author set, so dark corners are lit as in the original game** (UTA-0156)
  The bake writes each zone's ambient brightness, hue and saturation into
  a new ZONE section, taking the level's own values for a zone that sets
  none, and tags every drawn surface with its zone. The renderer adds that
  light to every lit surface. Bundles move to format 11, so every map must
  be baked again.

- **Cylinder lights fade out over the edge of their reach, so floors no longer show hard-edged circles of light** (UTA-0156)
  The fade covers the last tenth of the light's radius, in the bake and the
  renderer alike. That width is the widest whose match against the
  original game's frames on DM-Deck16][ was no worse than no fade. Exposure
  is re-fitted to 3.2 to match. Baker revision 13, so maps must be baked
  again.

- **Maps draw far closer to the original game's brightness: lights reach as far as UT99's did, and the frame is exposed to match** (UTA-0156)
  Lights now use UE1's own falloff, full strength out to half their radius,
  and its cylinder and non-incidence shapes. Exposure is measured
  against the original game's frames from the same cameras on
  DM-Deck16][. Baker revision 11, so maps must be baked again.

- **ut-bake needs much less memory to write a large map's bundle.** (UTA-0143)
  Writing a bundle no longer holds the whole file in a growing buffer
  beside a second copy of every texture. On the install's largest map the
  bake's peak memory falls from about 2.1 GB to about 1.2 GB, and the file
  it writes is byte-for-byte the same.

- **`ut-paths` says where a skipped census map may have gone, and still reads nothing it finds.** (UTA-0137)
  A census map with no file in `Maps/` is still skipped. Its summary
  entry now also lists, when there are any, files of that name elsewhere
  in the install (`elsewhere`) and `Maps/` names that differ from it only
  in punctuation (`differentNames`). Neither is read. A near name is
  often a different map rather than a misspelling, and only content tells
  the two apart. A skipped map with nothing to report prints exactly what
  it did before.

- **Bundle format version 8, and baker revision 6** (UTA-0112)
  LPRB is appended after COLL. A version-7 bundle is refused and baked
  over; none exists, 0.1.0 not having been cut.

- **Bundles are format version 7.** (UTA-0111)
  `COLL` raises the `.utab` format version from 6 to 7, and the baker's
  revision from 4 to 5. A version-6 bundle is refused and baked again.

- **Bundle format version 6 and baker revision 4; placements are baked before materials.** (UTA-0119)
  A version-5 bundle is refused and baked over. The bake finds its movers
  from the placements, so that step now runs before the materials.

- **Bundle format version 5 and baker revision 3.** (UTA-0110)
  A version-4 bundle is refused and baked over. No released file is
  orphaned, since 0.1.0 has not been cut.

- **The bundle format is now version 4, and the baker revision 2** (UTA-0109)
  `GEOM` follows `MATS`. A version-3 bundle is refused and baked again, and
  every bake is renamed. No release has shipped, so nothing a player holds
  is orphaned.

- **Every cached bake is invalidated: the map bundle format moves to version 3.** (UTA-0011)
  A `.utab` now records each material's metallic value in a new `MATS`
  section, so the format version moves from 2 to 3. A reader accepts
  version 3 and nothing else, so a bundle baked before this is refused
  and baked again.

  No released bundle is orphaned. `0.1.0` has not been cut.

- **Every cached bake is invalidated: the map bundle format moves to version 2.** (UTA-0052)
  A `.utab` can now carry block-compressed textures, in a new `TEXS`
  section, so the format version moves from 1 to 2. A reader accepts
  version 2 and nothing else, which is deliberate — so any bundle baked
  before this must be baked again. Nothing is lost but the time: a bundle
  is a bake output, and the format version is one of the baker's own
  inputs, so a version change renames every bundle anyway.

  No released bundle is orphaned. `0.1.0` has not been cut.

- **Make the build faster on a memory-limited machine.** (UTA-0050)
  The build now uses ccache and the mold linker when they are installed,
  and ignores them when they are not, so nothing is required to build. With
  ccache configured as the build docs describe, rebuilding after wiping the
  build folder is close to instant instead of recompiling the test
  framework from scratch.

- **A job that fails can be seen to have failed** (UTA-0047)
  JobHandle::failed() reports whether the work threw, and parallelFor
  returns how many of its bodies did. Previously a job whose body threw was
  caught, logged and then marked complete exactly like a successful one, so
  a batch in which everything failed reported success. That matters for the
  map baker: a half-failed bake reported as good is a wrong map file
  presented as a correct one.

- **Windows is now a first-class target alongside Linux**
  Both are built and tested on every run, Windows with MSVC. The design previously said Windows would not be tested before 1.0; it now says the opposite, and the compiler floor gains MSVC.

### Fixed

- **A wall near a moving part could be lit by a lamp behind it** (UTA-0446)
  A lamp with no angle falloff, behind a one-sided wall, lit that wall through
  the shadow map. The original game never does this. Fixed in baker revision 73.

- **A rolled mover's baked shadow reach turned the wrong way** (UTA-0439)
  The bake placed a mover rolled about its long axis mirrored from where
  the game draws it, so the light it could block was marked on the wrong
  side. Fixed in baker revision 71.

- **Specially lit surfaces take only their own lights** (UTA-0438)
  A UT map can mark a surface to be lit only by lights flagged for it, and
  those lights light nothing else. The renderer lit such surfaces, such as
  DM-48SC-InversalLiandri's big glass panels, with every light nearby and
  left the flagged lights out. Now each kind of light reaches only its own
  surfaces. Maps must be re-baked (baker revision 70).

- **Water and other see-through zone boundaries cost far less to draw** (part of UTA-0352)
  A water sheet is often also a zone portal. The baker left portals out of
  its baked shadows, so the renderer lit each one by reading every nearby
  light's shadow map nine times a pixel. They are now charted like any lit
  surface. At 4K High, DM-Fool'sBravado's worst view went from 20-21 ms to
  12 ms and DM-[JAPAN]-AerialAct's from 17 ms to 14-15; both now hold
  60 fps. Under 1.1% of a view's pixels move by more than 2 levels, at
  water's shadow edges. Baker revision 69: re-bake every map.

- **Outdoor maps draw up to 3 ms faster again** (part of UTA-0352)
  The distant haze added on 2026-10-21 read the light probes for every
  pixel of an outdoor area, even where it adds no haze. It now reads them
  only where the haze shows. DM-Siberia][ and MH-UM-DeadCity are back
  under 60 fps at 4K High; every picture is unchanged.

- **The gate's link check no longer reads code as a link** (UTA-0411)
  `scripts/ci.sh` took `[&](const T& x)` inside a quoted code span for a
  markdown link to `const` and failed the push. Fenced blocks and inline
  code are now dropped before links are read.

- **ci.sh --help and ci-matrix.sh --help print their whole header** (UTA-0411)
  Each printed a fixed range of lines, and both had drifted to stop
  mid-sentence. They now print the comment block up to the first line of
  code.

- **A push carrying a bundle under docs/ now runs the full gate, so its origin is checked** (UTA-0411)
  `scripts/docs-only.sh` classed `docs/<name>.utab` as documentation, so
  both gates took `ci.sh --docs`, which skips the quarantine guard's
  bundle-origin check. `*.utab` is now on its never-list.

- **map-analyser reports a map ut-dump cannot read, instead of stopping** (UTA-0410)
  ut-dump exits 0 and marks such a package not ok. The analyser read on
  and stopped the whole batch with a KeyError; that map now prints its
  error line and the rest are analysed.

- **tile-questions reads only the answers file the viewer reads** (UTA-0410)
  With HOME relative or unset, the script read a file the viewer
  ignores and skipped questions as answered. It now ignores those
  values as the viewer does, and asks every question.

- **ut-compare reads the bundle path from ut-bake's report as JSON** (UTA-0410)
  A bake folder whose path held a quote or a backslash came back cut
  short, so the comparison drew from a path that did not exist. The
  report is now parsed rather than split.

- **ut-bench frame refuses a size no device can draw** (UTA-0409)
  `--size` past 16384 a side used to time frames drawn through invalid
  Vulkan calls and report them as if they were real. It is now refused,
  as ut-shot refuses it.

- **Baked bounce light now stops at thin floors and walls too** (UTA-0400)
  UTA-0397 taught each light-grid point how far it sees, but only the
  renderer used it. The baker's own later bounces still blended in
  grid points behind a thin roof, so light from a lit room leaked into
  the one below it before the renderer ever saw it. The bounces now
  respect the same limit. Baker revision 68: re-bake every map.

- **TheBoat's sky no longer looks painted on a box** (UTA-0389)
  The sea stopped at a straight edge, with a flat pale wall beyond it,
  and the clouds were flat cut-outs. Below a painted sky's horizon a
  calm sea now runs to the horizon, mirroring the sky, and clouds have
  soft edges and darker cores. TheFortress's views are unchanged.
  Re-bake both maps: the baker is now revision 66.

- **TheFortress's castle stands clear of the distance mist** (UTA-0391)
  The mist turned the castle wall and the cliffs before it pale
  blue-grey, though they stand fairly near. A map's recipe can now say
  where its mist begins, and TheFortress's starts further out; its far
  edges still fade. Other maps are unchanged. Re-bake every map:
  bundles are now format 31.

- **A corner of TheBoat's bow no longer stands out brown from a distance** (UTA-0390)
  One small triangle at the bow was recorded in the map as belonging
  to no area at all, so the distance mist skipped it while it greyed
  the hull around it. The baker now finds such a surface's area by
  looking just in front of it. Re-bake every map.

- **The distance mist stays out of rooms the sky cannot reach** (UTA-0387)
  Inside TheBoat's hull the mist meant for the open air filled the
  holds and made them glow blue-white. Each map now records how much
  sky can be seen from each spot, and the mist shows only as far as
  the sky does. Re-bake every map: bundles are now format 30.

- **No more black wedge of shadow on walls with nothing to cast it** (UTA-0343)
  A wall whose outline has a tiny kink, such as one in
  MH-()mG-DeathcourseV2, was baked as if every point on it sat at its
  nearest edge. Points near a corner then took the corner's shadow. The
  baker now places each point where it lies, for both the shadows and
  the soft darkening near walls. Re-bake maps baked before baker
  revision 61.

- **A row of lamps casts straight, soft-edged shadows** (UTA-0381)
  A row of lamps along one fixture lights as one long light. Its baked
  shadows were worked out from the single point of the row nearest each
  spot, so a straight wall cast a curved shadow with a blocky edge. Each
  spot now looks at points along the whole row. Re-bake every map: the
  baker is now revision 58.

- **A damaged map whose imports point at each other in a circle is refused instead of silently losing path points** (UTA-0376)
  Opening the file now names the import whose chain loops. Before, the
  path builder gave up on such a chain and quietly treated the actor as
  no path point.

- **The baker no longer uses the compiler's maths library, so a compiler cannot change what it writes** (UTA-0364)
  Lamps are turned, flames measured and the sun's disc sized with the
  project's own exact maths. A surface that overlapping invisible portals
  cover only in part is now drawn. No map in the 469 install has one
  (1610 of its 1611 maps read, 2026-10-16). The baker moves to revision
  54, so maps baked before it must be baked again.

- **A sky kept in a lit sky room no longer looks like the inside of a box** (UTA-0345)
  While the sky is captured, the sky room's lights reach each point by
  distance alone, so faces turned toward and away from them draw alike.
  On MH-Flies-BP the sky is one cloud layer again, and brighter, since
  the faces turned away had drawn near black.

- **DM-Phobos no longer shows a glowing white panel between two wall lights: a secret door whose surfaces name no texture now wears its brush's texture** (UTA-0318)
  The baker moves to revision 49, so maps baked before it must be baked again.

- **Shadow edges no longer step in a jagged saw-tooth up close** (UTA-0307)
  A lit surface now reads its light's shadow map nine times, weighted
  in a smooth hill, instead of once, so a shadow edge slanting across
  the map's coarse squares is a soft straight line. Seen on
  DM-Deck16]['s slime under the catwalk. It costs about 1 ms a frame
  at 1920x1080 on an RX 6600.

- **Hanging vines and other textures the original marks see-through no longer draw as black sheets** (UTA-0314)
  A texture's own masked flag now applies to every surface wearing
  it, as in the original. Maps baked before baker revision 42 need
  baking again.

- **A moving part lying flush with the floor or a wall no longer flickers against it** (UTA-0311)
  The level's surface now wins, as in the original game; DM-HealPod]['s
  floor plate shows plain from every angle.

- **Fire textures that are not flames now move: sparks, sprays and lightning replay UT99's own animation instead of standing frozen** (UTA-0286)
  CTF-Beatitude's blue fire basins are the plain case. The bake keeps
  each such texture's sparks and settings, and the renderer runs the
  original animation from them as the clock advances.

- **Small black specks no longer appear in the sky and on surfaces at the edge of a light's reach** (UTA-0288)
  A light's fade-out could round to a hair below zero just inside its
  reach, and the renderer turned that into broken black pixels.
  AS-Overlord's sky showed it most.

- **Skies no longer look like embossed plaster** (UTA-0281)
  The sky is now captured flat, with no generated bumps or depth, as
  UT99 paints it; its lighting is unchanged. Seen on AS-Frigate.

- **Large walls no longer show pitch-black patches from the baked shading** (UTA-0284)
  The occlusion bake now places each sample on the face itself rather than
  on one plane per face, which on uneven or slightly misaligned faces sat
  behind the wall. Seen on MH-()mG-TheBoat-V2mini's hull. Maps need
  re-baking (baker revision 38).

- **Under water, the view mixes in the water's colour as the original does** (UTA-0278)
  Pools seen from inside drew at about half the original game's
  brightness. Under water the view now takes the water's colour as a veil
  over what it shows, on a curve measured in the original game itself;
  the temple pool and the conveyor's lava now read close to the original.
  Only very distant things fade out.

- **Water's surface seen from below shows its colour instead of black with bright patches** (UTA-0215)
  From under water the surface was lit as if facing down, so it went
  nearly black, and its ripples reflected patches of bright sky. It is now
  lit as from above, as the original shows it, and from under water it
  never reflects the sky.

- **Self-moving textures such as conveyor belts now slide at the original game's speed, which depends on the area you are standing in.** (UTA-0276)
  They had moved almost twice as fast. The speed was measured in the
  original game. Bundle format 18 and baker revision 34: every map must
  be baked again.

- **On the sewer map the fog glows green and thickens with distance, instead of laying a flat grey mist over everything.** (UTA-0262)
  Walls close to you stay clear and the far end of a room fades into
  green, as in the original. No map needs baking again.

- **See-through overlays that tint what lies behind them now do so, instead of drawing as solid pictures.** (UTA-0271)
  The ripple rings over the temple pool no longer show as a white slab.
  No map needs baking again.

- **ut-dump warns when it cannot find Engine.u** (UTA-0265)
  Pointed at a folder holding other packages but not Engine.u, such as
  UT 469's System64, it printed an empty path network in silence.

- **ut-shot's help says --linear writes sRGB-encoded bytes** (UTA-0257)
  It used to claim linear light. The bytes skip exposure and the tone
  map only; decode them before reading light.

- **ut-paths keeps its suggested bot paths off slopes too steep to stand on, so its fix for MH-NivenSB now routes in the game.** (UTA-0267)

- **A lamp is no longer joined into one strip light with alike lamps behind a wall or on another deck.** (UTA-0255)
  A wall lamp in AS-Frigate glowed and lit nothing: it had been
  joined with two alike lamps on other decks, and its shadow was
  cast from a deck below. A row of lamps now ends at a wall. Every
  map is baked again when next opened.

- **The launcher removes baked maps an older baker made.** (UTA-0251)
  A baked map made by an older baker is never opened again, and until
  now it stayed on disk. On start the launcher deletes each such file
  from its bake folder, and says how many it removed. It deletes
  nothing when ut-bake does not report its version.

- **Bounced light no longer all but vanishes in a dark room beside a lit surface** (UTA-0253)
  It was dimmed twice on its way to the screen. Every map is baked
  again when next opened.

- **The hidden room a map keeps its sky in no longer shows in the sky** (UTA-0252)
  AS-Frigate showed it as a dark slab overhead. A sky surface now hides
  whatever lies behind it, as any wall does.

- **One damaged actor no longer hides a map's whole wiring graph** (UTA-0244)
  The graph skips an actor whose properties do not read and counts it,
  so ut-dump shows every other switch and trigger. A bake still refuses
  such a map at actor placement; that is filed separately.

- **A missing standard header now fails every leg, not only MSVC**
  scripts/std-includes.sh, run by scripts/ci.sh, fails when a file calls a
  standard function without including its header. GCC and Clang find
  those headers indirectly and MSVC does not, so with the Windows machine
  unreachable only GitHub caught it (runs 36574630875, 36575289692).

- **ut-dump survives unreadable files and says which actors it could not read** (UTA-0224)
  A folder it may not list, or a file it may not open, is reported as
  one failed entry instead of ending the run; a large stray file is
  mapped, not read whole. New `level.propertiesUnread` counts actors
  whose settings do not read, and each exit carries `propertiesRead`.

- **ut-paths refuses one failing map instead of ending the library run** (UTA-0224)
  A census that does not read now exits 1 (a failed run), not 2 (bad
  arguments).

- **ut-shot refuses an unusable field of view or frame size, and catches a failed write** (UTA-0224)
  A field of view outside 0-180 degrees, or a width or height above
  16384, is refused; a full disk is caught when the image file closes.

- **The map list no longer says a map is baked when its baked copy was cleared or the map file changed.** (UTA-0220)
  The detail pane now says why a map must be baked again: an older baker,
  a missing baked copy, or a changed map.

- **On Windows, an install folder or user name with non-English letters reaches the baker intact.** (UTA-0221)
  Every program now runs with UTF-8 text on Windows 10 1903 and later.

- **Bot routing counts players-only paths as usable by bots, as the game does, and reads map names without regard to case.** (UTA-0219)

- **The renderer orders its light culling, fog and translucent passes against the passes that read them.**
  Missing GPU synchronisation could show wrong or lagging lighting and
  fog. Found by a peer session's review on 2026-09-26.

- **Map notes that cannot be read are never overwritten by the launcher or the viewer's note key.**
  A read error used to look like empty notes, and the next keystroke
  replaced them.

- **Two captures in the same second keep both folders, and a start tilted down no longer opens looking up.**
  Found by review-code on 2026-09-26.

- **ut-dump reports a missing package as packageMissing, counts a refused class chain, and writes null for a number that is not finite.**
  One corrupt map could make a whole dump invalid JSON. ut-paths also
  refuses a census map name that is a path.

- **A re-bake that changes only a material's parallax depth is re-uploaded, and a texture claiming more than 8192 texels a side with no picture is skipped rather than failing the bake.**
  Found by review-code on 2026-09-26.

- **Two job-system tests now assert parallelFor's failure count instead of discarding it.**
  Found by check-code (clazy) on 2026-09-26. A body that threw would
  have passed both tests unnoticed.

- **Baking a very large map no longer runs out of memory: light probes stay within reach of the play area.** (UTA-0212)
  Baking one map ate half the computer's memory; find what grows and bound it.

- **ut-paths walks a staircase instead of reading it as a wall** (UTA-0123)

- **The real-asset tests no longer fail on an install other than the one their figures were measured on** (UTA-0132)

- **The map launcher no longer calls a map baked when a newer baker would bake it again** (UTA-0208)

- **Stock items that older maps name under UnrealI now resolve, as the game resolves them** (UTA-0206)
  ut-dump also gains --install, which finds classes kept in texture
  packages. The baker revision is 22, so older bakes are stale.

- **ut-paths no longer follows a link out of a teleporter that starts switched off and that nothing in the map switches on.** (UTA-0142)
  A teleporter that some trigger, counter, dispatcher, mover or monster
  switches on keeps its links, as the game's own route planner does. On
  UT_MonsterHunt's census no map's output changes.

- **Maps whose names use accented letters no longer make the developer tools' output unreadable** (UTA-0202)
  A texture called `Telaraña` used to be copied out byte for byte, which
  made the whole file invalid JSON -- a strict reader failed on it before
  reading anything, losing an entire run over one map. Eleven maps in a
  1441-map install did this. Names are now re-encoded properly, so those
  maps read correctly and the accented letters survive. ut-bake and
  ut-paths are fixed by the same change, and output that was already
  readable is untouched.

- **Water surfaces draw again, instead of showing what is behind them** (UTA-0188)
  A map's water is often the same polygon that divides the air from the
  water, and the renderer threw every such surface away as an invisible
  marker. On AS-Frigate that meant the sea vanished and you saw the ship's
  hull through it. Only surfaces the original game also hides are dropped
  now. Measured on AS-Frigate: the sea reads cyan again rather than grey,
  and nothing else in the frame moved.

- **Dim surfaces keep their detail instead of being crushed darker than the original** (UTA-0192)
  The final brightness squeeze opened by subtracting a little from every
  colour. UT99 does no such thing, so every dimly lit surface the original
  leaves alone came out darker here. Removing that step matches the
  original more closely than copying UT99's own hard cut-off at white
  would, and keeps the soft roll-off that stops bright lamps, fog glow and
  bloom flattening into a white blob. Measured on DM-Deck16][, AS-Frigate
  and DM-Fetid; the screen brightness and the amount of general fill light
  were re-measured with it.

- **Dimly lit surfaces are lit the way UT99 combines light and texture** (UTA-0187)
  Light now meets texture on display values rather than linearly, as
  UT99 multiplies its lightmap into the texture, and the baker takes
  UT99's own falloff. A surface lit by one distant lamp no longer looks
  far brighter than in the original: AS-Frigate's sky falls from 2.36
  times the original's brightness to 1.29.

- **Outdoor maps no longer glow with far too much haze** (UTA-0178)
  The thin haze in the air was tuned on one indoor map. On a map lit by
  large outdoor lights, such as AS-Frigate, it filled the whole view and
  drew it far brighter than UT99. It is now a quarter as strong, the
  strongest that costs nothing against the original on all three
  reference maps. AS-Frigate's sky is still too bright for a separate
  reason, UTA-0187.

- **Walls on the map grid no longer lose their bounce light in stepped patches** (UTA-0185)
  A wall or floor lying exactly on the light-probe grid, common in UT99
  maps, could read no bounce light in blocky patches, as in
  MH-!SD0!ForbiddenMansion's rooms. The renderer now reads the probes
  half a grid step off the surface, on the room's side.

- **Walls no longer show black wedges near a lamp that grazes them** (UTA-0182)
  A wall close to a far-reaching light, and almost edge-on to it, could
  shadow itself in straight-edged black or dark wedges, as in the tall
  stone rooms of MH-!!![2-Much-Health-FIXED]. The shadow lookup now pulls
  the compared depth a hair toward the light.

- **The map launcher lists only playable maps** (UTA-0179)
  UT99's opening movie, menu backdrop, credits and end-of-tournament
  scenes no longer appear, since they open to a black screen. The rule is
  the original game's: a map is listed when its name starts with an
  installed game type's MapPrefix. `ut-bake --game-types` reads those from
  the install's .int files and packages.

- **ut-dump's monster count leaves out spawners that make weapons, health or friendly creatures** (UTA-0173)
  A factory counts only when its prototype descends from ScriptedPawn and
  not from Nali or Cow, the rule UT_MonsterHunt's MHMonsterCount applies.
  Placed Nali and Cows leave `placedPawns` too. A capacity of 0 or below
  counts as one monster, as the engine sends one.

- **Sharper shadows, and no light through the wall under a ledge, on Medium quality and up** (UTA-0175)
  One shadow-map texel covered 64 world units, so a thin occluder such
  as the ledge over AS-Frigate's cabin doors fell between texels and the
  wall under it stayed lit, and shadow edges stepped. Medium, High and
  Ultra now use a shadow texture twice as wide at half the texel, which
  costs about 190 MB more video memory and gives every map the same
  share of it as before. Low keeps the old size. Against a reference
  eight times finer over 135 views of three maps, the error fell by
  about a third on each; less depth bias and a wider filter both
  measured worse.

- **Torch flames and other fire textures show as flames, not bright pink blocks** (UTA-0176)
  The baker found a texture by its name alone, and a fire texture shares
  its name with its own colour table, so the baker took the table and
  skipped the flame. It now matches the kind of object too, as UT99
  does -- 1,924 fire and 55 wave-texture references across the install
  were being found wrongly. A fire texture stores no picture, so the
  baker now runs UT99's fire simulation from its sparks and keeps a
  still frame; moving flames are UTA-0105. The simulation is adapted
  from SurrealEngine under the zlib licence. Maps baked before this
  must be baked again.

- **The flying camera no longer slips into floors and walls or out of the map** (UTA-0174)
  It stopped only at a surface it flew straight at, so gliding past a
  corner left it close enough for the view to cut the wall open, and
  from there it could round into solid and fly free. It now keeps its
  distance from every surface near it, and a move from open space never
  ends inside a wall. Over 1,500 random flights through AS-Frigate none
  ended in solid, against 15 before.

- **Lights switched off in a map no longer crowd out the lights that are on** (UTA-0169)
  A light saved at brightness 0 took space in the renderer's light
  lists and shadow atlas while lighting nothing. On DM-Fetid the lists
  overflowed. Such a light is now skipped, unless it carries a fog
  volume, whose fog does not depend on brightness.

- **Lamps no longer shadow their own light: surfaces a player can walk through cast no shadow, as in UT99.** (UTA-0168)
  AS-Frigate's lanterns blacked out their own lights. Measured against
  UT99's lighting, non-solid surfaces now let light through and unlit ones
  still block it, and the exposure is refitted to 5.4. Re-bake a map to
  update its baked light probes.

- **Maps are lit as brightly as their author set them: every light takes the map's own brightness multiplier.** (UTA-0165)
  UT99 multiplies every light by the level's LevelInfo.Brightness, which
  the engine never read: DM-Fetid sets 1.4 and DM-Deck16][ 0.8, so DM-Fetid
  drew at about a quarter of the original's brightness. Each light now
  carries it (bundle format 13; bake maps again), and exposure, zone
  ambient and the fog were refitted against the original game. The three
  test maps now agree on one exposure within a tenth, where they
  differed 2.4 times.

- **Light shafts and haze no longer switch off as the camera turns** (UTA-0166)
  A light's shadow map was sized from how big it looked on screen, so every
  camera movement re-dealt the shadow atlas and a different few lights held
  one. Fog scatters only from a light that has a shadow map, so the rest
  drew none, and shafts and haze blinked on and off. A tile is now sized
  from the light's own reach, which the camera cannot change: on
  DM-Deck16][ all 141 lights keep one where between 3 and 11 did, and a
  static level's tiles are drawn once rather than every frame.

- **Maps keep textures whose colours or picture live in another package, among them DM-Deck16]['s acid** (UTA-0155)
  A texture whose palette is imported from another package, and an animated
  texture that stores no pixels of its own, used to be skipped. The acid
  pools, and hundreds of water, ice and screen textures across an install,
  now bake -- the animated ones as a still picture of their source, until
  they move again.

- **ut-paths no longer runs out of memory or time on maps whose geometry reaches far outside UT's world.** (UTA-0140)
  Its walk grid now stops at the world's edge, ±32768 on X and Y. The
  maps that were killed or timed out now finish in seconds, and every
  other map's output is byte-identical to before.

- **`ut-paths` aimed its bot paths at a substitute target instead of the real exit.** (UTA-0133)
  On a map split into disconnected parts, the tool may stop its chain of
  proposed nodes early and let the map's own path network finish the
  journey. It decided that was safe whenever the network reached the
  navigation point NEAREST the exit -- without checking that point is
  actually AT the exit. Where it was not, the chain was built to a
  substitute, no node was ever proposed near the exit, and the map still
  could not be finished, even though a walkable route to the exit existed
  and the same code found it once the shortcut was switched off.

  The shortcut is now offered only where a navigation point really touches
  the exit, and it aims at that point rather than the nearest one. Those
  are different tests -- one a plain distance, one the exit's cylinder --
  and one map in the corpus has them naming different points.

  Measured over the 125 split maps the census covers, before and after,
  each built from its own commit: 17 maps changed. Five gained something
  real -- MH-GardenOfDeath_DotD and MH-GardenOfDeath_Hell became routable
  at all, MH-'Z-FALKENSTINE's chain now ends inside its exit, and
  MH-Bridge and MH-UM-SpaceBeacon-V1 each gained a node at the exit where
  they had none. Twelve stopped claiming a route they never had, which is
  the truthful answer for an exit that needs a lift or a door: 26
  proposals were withdrawn from three maps that could never route,
  MH-Skaarj_ReactorTest-v1 and MH-ZenithWarsTorus among them.

- **Maps that name one actor in two slots bake instead of being refused** (UTA-0124)
  UT99's own maps, CTF-November and DM-Grinder among them, list some
  actors twice in their level. The baker now skips a repeated slot and
  places the actor once, and ut-paths no longer counts such a map's exit
  twice.

- **`ut-paths` follows only the bot paths a walking bot can use.** (UTA-0125)
  It treated every existing bot path as usable, including ones only a
  flying monster can take, so its proposed nodes could start from a part
  of a map a walking bot never reaches. It now keeps a path only where a
  walking bot fits it and can make every move it needs, as UT itself
  decides. Found by UT_MonsterHunt testing the first proposals.

- **Test fixtures write a BSP node's two children in the order the reader reads them.** (UTA-0122)
  The test helper that writes a level's Model put a node's front child
  where the package reader reads its back child, so a fixture could
  describe one layout of a level while building another. It now writes
  them in the reader's order, and a test holds the two together.

- **A BSP node's front and back children were read the wrong way round** (UTA-0078)
  The package reader took a level's two branch links in the opposite order
  to the one the file stores them in, so every "which room is this point
  in?" answer was wrong. Shipped since the BSP tables landed and invisible
  until now.

  Nothing could have caught it earlier. That layout was verified by
  checking the file parses cleanly, and swapping two neighbouring fields of
  the same width changes nothing about parsing -- the order came from the
  field names, which is the one thing that check never tests. No unit test
  can see it either, because the test package writer writes what the reader
  reads and a round trip agrees with itself whichever order both use.

  What found it is UTA-0007's new check against the real game install,
  which holds the lookup against what each node of the level file itself
  records. Before the fix, 0 of 11451 probes on one map agreed; after,
  11406. Across the reference install, 21803383 disagreements of 24304564
  became 30399 of 11126404.

- **fileSink says why it could not open its log file** (UTA-0048)
  It returned a sink that silently did nothing, so a first run with no log
  directory left the game running with logging switched off and no way to
  find out. It now reports the reason, with the error code chosen for the
  cause rather than one code standing for every failure.

- **A dead pattern in the commit hook's link check**
  Found by the new gate on its first run.

### Security

- **A map with no navigation points and one huge sloped surface no longer makes the baker run for days.** (UTA-0375)
  Such a map's bounce-light probes now stay inside the level's own
  bounding box, and none lies more than 262,144 units along any axis
  from the map's origin.
  Each surface is searched only near its own plane, so its cost follows
  its area, not the volume of the box around it. The baker moves to
  revision 55, so maps baked before it must be baked again.

- **A map with impossible coordinates is refused instead of crashing the baker.** (UTA-0217)
  A drawn point that is NaN, infinite or past 2^24 units, and a mover's
  MainScale or PrePivot that is not finite, now refuse the bake with the
  node or actor named. A light's flicker no longer misbehaves at a
  negative or huge pinned time.

- **The quarantine guard refuses a file whose name has an accented character or an upper-case extension.**
  git quoted such a path, so it matched none of the guard's checks and
  could be committed. Found by review-code on 2026-09-26.

- **CI no longer leaves the checkout token in the repository for later steps, and a release-tag build no longer restores the shared compiler cache.**
  Found by check-code (zizmor) on 2026-09-26. A release now builds only
  from its own source.

- **resolveUnder refuses names that are unsafe on Windows, on every platform** (UTA-0046)
  A downloaded file called COM1 opens a serial port rather than a file, and
  can block with no timeout; "a." and "a" are one file on Windows after a
  check has passed on two names; and "a.txt:s" writes a hidden data stream
  an extension check cannot see. All three are now refused by name, before
  any filesystem call. The rule is enforced on Linux too, deliberately: a
  rule that holds on one platform and not the other means a server and a
  client disagree about which content is safe.
