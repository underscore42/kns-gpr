# KNS : GPR — Generic Polygon Racer

**A proof of concept:** how far a 6 MHz Neo Geo Pocket Color can be pushed
into a Ridge Racer-style polygon racer. It's playable, but it's a tech demo
first. Expect 2–7 fps, one track, and rough edges. Studio So Not Kansai.
All code, models and the track are original.

(Formerly "KNS : Drift Racer". Renamed so the title doesn't promise a drift
you can't always pull off.)

| | | |
|---|---|---|
| ![title](screenshots/title.png) | ![track select](screenshots/track-select.png) | ![showroom](screenshots/showroom.png) |
| Title, with the demo race behind | Track select | Gearbox select: the showroom car |
| ![grid](screenshots/grid.png) | ![race](screenshots/race.png) | ![dials](screenshots/race-dials.png) |
| The grid, the helicopter filming | Racing: dials and track strip | Mid-race |

Screenshots are from the PC simulator (`tools/sim`), at the NGPC's real
160×152, doubled.

## What's in it

- **One track, Unnamed Road Course No.1:** 1.9 km of waterfront, a city canyon,
  a hairpin and a tunnel. Eight cars, three laps, and you start at the back.
- **The grid:** the grid girl walks down the grid with the board, then the
  light tree counts up to GO. Rev with A: launch in the green for a clean
  start, too many revs spin the wheels, too few bog it down.
- **The TV helicopter** films the grid and the start, peels off, and comes
  back for a fly-past half way round each lap.
- **The ski plane** from SKI PLANE crosses the sky towing a banner.
- **Five-speed gearbox,** AUTO or MANUAL (chosen in the showroom; Up/Down
  shift in MANUAL). Speedo and tacho dials in both views, and a track strip
  showing everyone's place on the lap.
- **Drift:** tap B mid-corner at speed. If you can.

## Controls

| Button | |
|---|---|
| A | Accelerate (rev on the grid) |
| B | Brake; tap mid-corner to drift |
| Left / Right | Steer |
| Up / Down | Shift (MANUAL) |
| Option | Chase or cockpit view |
| B + Option | Cycle the draw mode: FILL, WIRE, EDGE, XFRM (see below) |

## How it works

It runs on the SKI PLANE polygon engine (`src/engine.c`): a 160×80
double-buffered framebuffer in tiles, a reciprocal-table perspective, edge
walk and span fill. The track is a ribbon of 204 sections baked by
`tools/mkdrift.py`; the nearest 10 draw one by one, then 6 more at every
other section, farthest first. Your car is a polygon model rasterised into
sprite tiles. Physics steps once per V-blank, so a slow frame doesn't slow
the race; the rivals run on rails in track coordinates.

**The profiler:** the bottom HUD line shows `R` and `P`, the V-blanks out of
the last 60 spent drawing and in physics. The rest is waiting.

## Draw modes (wireframe)

Hold **B** and press **Option** during a race to cycle the draw mode. The
mode shows on the bottom HUD line next to `R` and `P`; Option on its own
still changes the view.

| Mode | What's drawn |
|---|---|
| FILL | Normal |
| WIRE | Polygon outlines only |
| EDGE | Edges worked out, no pixels written |
| XFRM | The 3D maths only: transform, project, clip, cull. Nothing drawn |

Watching `R` (V-blanks per second spent drawing) across the modes shows
where the time goes. The PC sim's estimate on the start straight: about 53%
transform and projection, 32% edge walking, 15% writing pixels. So the
maths, not the bitmap. Next: the native 16×16 MUL instead of the library
multiply, and fewer divides.

![wireframe](screenshots/wireframe.png)

*Screenshot from the real ROM in an emulator.*

## Build

```
python3 tools/mkdrift.py    # regenerate src/drift_data.c/h (already included)
make                        # bin/gpr.ngp
tools/sim/build.sh          # PC harness; AUTO=1 PLAN="frames:buttons;..." AT=vb,vb,...
```

Needs the T900 toolchain and `system.lib` from an NGPC SDK in `../ngpcbins`
(not included).
