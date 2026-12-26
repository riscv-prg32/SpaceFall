# Changelog

## 2.0.0 - 2026-12-25

- **Levels:** four sectors of five stages (two fights, a bonus star gate, a
  fight, a boss), each with its own sky, nebulae, planet and alien liveries.
  Four formation shapes, meteors from sector 2, an ending bonus after stage 20
  and harder rounds after it. The bonus stage is now the third of each sector
  (it was every fourth stage).
- **Bosses:** Hive Queen, Crimson Claw, Frost Eye and Gate Tyrant, with aimed
  volleys, fans, spirals, a dash and a telegraphed laser; faster below half
  strength.
- **Multiplayer:** NET SQUADRON (co-operative, shared bosses, revival, drop-in)
  and NET DUEL (kill chains send meteors) for up to eight consoles.
- **Playability:** rapid, spread, shield and bomb capsules; smart bomb on B;
  chains up to x4; CADET, PILOT and ACE levels; a moment of safety after each
  launch; proportional steering with an analog stick; a snare on most stages.
  Extra ships come at 30,000 and 120,000 points and every 180,000 after.
- **Graphics:** boss sprites up to 48x40, sparks, engine trails, screen shake,
  bomb flash, shield, parallax nebulae.
- **Audio:** a second battle theme and a boss theme (eleven songs), four new
  effects, snare, laser and dive sounds that pan and bend with their source,
  and music that ducks under the big explosions.
- **PRG32:** built for the 128 KiB profile (`--cart-ram-kib 128`) against ABI
  1.20, with the voice-handle, analog and multiplayer calls.
- The attract mode tours all sectors and bosses.
- Fixed: accuracy could exceed 100% with a twin ship.
- Save data of 1.0.0 is kept.
- Store bundle (2026-12-26): smaller icon and splash, so the cartridges the Store
  rebuilds fit 128 KiB; the colophon is included; the bundle tool checks the size.

## 1.0.0 - 2026-12-16

First release.

- Formation shooter: curved entrances, swaying and breathing formation,
  diving mites, hornets and wardens with escorts, gravity snare, captured
  ships, twin-ship rescue, bonus star-gate stages, extra ships.
- Attract mode with an autopilot demo, hall of fame with initials, flight
  report, lifetime statistics.
- PRG32 ABI 1.20 microSD support: HISCORE.TXT, STATS.BIN, FLIGHTS.LOG,
  BMP screenshots (D, or the pause menu), CARD CHECK self-test logged to
  CARDTEST.LOG. Flash save slot when there is no card.
- C pauses as well as START, for boards without a START button.
- Original art, nine-song MOD soundtrack and 13 synthesized effects.
