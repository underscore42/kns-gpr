# KNS : GPR — Generic Polygon Racer (build B: gearbox + dash)

Formerly "KNS : Drift Racer". Renamed so the title doesn't promise a drift you can't always pull off. The repo keeps its name.

A Ridge Racer-style polygon racer for the Neo Geo Pocket Color.
Studio So Not Kansai. All code, models and the track are original.

One track, **Tamaki Drive**: 1.9 km of Auckland-ish waterfront, a city canyon,
a hairpin and a tunnel. Eight cars, three laps, and you start at the back.

![contact sheet](screenshots/contact.png)

## The show

- **The grid:** the grid girl walks down the middle of the grid with the
  board, past your car. Then the light tree on the right counts up, lamp by
  lamp, to GO.
- **Launch control:** rev with A while the lights come on. Launch in the green
  and you get away clean ("GREAT START"). Too many revs spin the wheels,
  too few bog it down.
- **The TV helicopter** holds formation ahead and to your left, filming.
- **The ski plane** from SKI PLANE crosses the sky every 40 seconds,
  towing a banner.
- **Drift:** tap B mid-corner at speed to kick the tail out, then steer
  through it.

## Controls

| Button | |
|---|---|
| A | Accelerate (rev on the grid) |
| B | Brake; tap it mid-corner to drift |
| Left / Right | Steer |
| Option | Chase or cockpit view |

## How it works

It runs on the SKI PLANE polygon engine (`src/engine.c`): a 160×80
double-buffered framebuffer in tiles, a reciprocal-table perspective, edge
walk and span fill. On top of that:

- **The track:** a ribbon of 204 sections (`tools/mkdrift.py` bakes it). The
  nearest 10 sections draw one by one, then 6 more at every other section,
  farthest first. Each section draws its scenery, road, centre dash and
  barriers (red and white), then the cars on it.
- **The sky:** colour 0 is sky above the horizon and grass below, with a sea
  band at the horizon, set by the per-row palettes.
- **Everything is polygons.** Your car is a polygon model rasterised into a
  6×4 block of sprite tiles, so it can be true red and white over the
  track's four colours.
- **Physics:** your car runs in world space, with drift as a velocity
  direction that lags the heading. The rivals run in track coordinates, at the
  baked corner speeds times a skill factor, with a little rubber band. The
  physics steps once per V-blank, so a slow frame doesn't slow the race.
- **Sound:** the engine drone (six pitches, by rpm) and the effects share
  the one-request-a-frame mailbox; a waiting effect wins.

The sim estimates **4–7 fps**, a little under SKI PLANE, since this is a
busier scene. Check the FPS on the HUD in Mednafen. The speed-ups planned
for the engine (span fill in assembly, inline multiplies) apply to both.

## Build

```
python3 tools/mkdrift.py    # regenerate src/drift_data.c/h (already included)
make                        # bin/drift.ngp
tools/sim/build.sh          # PC harness; AUTO=1 PLAN="frames:buttons;..." AT=vb,vb,...
```

Checked: `check_init.py` clean (no initialised data), `check_sound.py` OK
(const table), gcc syntax against the real headers, gcc `-std=c89 -pedantic`,
no ternaries, unsigned divisions only. Not yet built with cc900.

## Build B: what changed from A

- **Real gearbox.** Five gears, redlines at 60/95/130/165/200 km/h. Pull comes
  from a torque curve (peak about 70% revs) times the gear, minus drag, with a
  rev limiter and engine braking per gear. Top speed is about 200 km/h in 5th.
  Sim times: 0-100 in 2.4 s, 0-160 in 5.6 s.
- **AUTO or MANUAL**, picked on the title with the d-pad (Left/Right/Up/Down).
  AUTO shifts up near the redline and down below 40% revs. MANUAL: Up shifts up,
  Down shifts down; throttle cuts briefly on each shift. Hold 5th too low and it
  bogs; sit on the limiter and the tacho bounces.
- **Cockpit dash.** Two polygon dials in the cockpit view: speedo 0-240 km/h on
  the left, tacho with a red redline band on the right. The HUD shows the gear
  and A or M. The dials are in both views (chase: bottom corners, no panel), so the
  text speed is gone and the rev bar only shows on the grid (it marks the
  launch window); row 15 becomes a
  **track strip** mid-race in both views: a line for the lap (start/finish at the right end),
  a red diamond for you and a white tick per rival, as 8 sprites (24-31).
- The engine drone follows the real revs now, so shifts are audible.

Build A (`kns-drift-racer-A.tgz`) keeps the simple one-speed model and the bonnet.

### Front end (build B)

- **Attract:** the title runs a full demo race behind the text, swapping
  between the chase and cockpit views every 9 seconds, and restarts from the
  grid when the demo car finishes.
- **Track select:** the circuit drawn as a map from the section data
  (`MAPX`/`MAPY`, baked by `mkdrift.py`), with a car lapping it. One track
  for now; Left/Right just bumps.
- **Gearbox select:** the showroom. `M_SHOW` is the most detailed model the
  engine takes (102 of 104 vertices, 51 of 64 sorted faces): wedge hull, glass,
  octagon wheels with hubs, rear wing, headlights, turning on a turntable.
  Up/Down/Left/Right picks AUTO or MANUAL, A races, B goes back.
