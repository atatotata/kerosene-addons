Stealth Sight 0.2.0 - a Kerosene addon by atatotata (StealthSight.asi)

Peds that cannot see their target well aim worse. The addon measures sight with
the game's own line-of-sight check plus a few budgeted rays, then scales a ped's
accuracy down by how much of its target it can actually see. Distance, night
and weather types shorten sight further. An experimental option lets a ped that
stays blind to you stop and search the last place it saw you, look around
nearby spots for a moment, and only fight again after it has really seen you
for a moment (or at once if you fire while it sees you). After any search ends
that ped is left alone for 6 seconds.

Two 0.2.0 options, both off by default:
- "Lights at night" (General; needs Weather and night): at night, a target near
  lamps, near headlights, indoors or just after a shot counts as lit, so night
  hides it less. It only eases the night penalty, never past daylight, and
  weather still applies in full. This is an estimate: lamp state and headlights
  are assumed to be on, and no game function reads light level.
- "Calm peds" (experimental): calm peds that are not fighting anyone ignore you
  while they can hardly see you ("Hardly seen below", default 0.25) and are
  within "Calm radius" (default 40 m). While ignoring you they also ignore
  other things around them. Untested.

Everything is off by default. Turn features on in the "Stealth Sight" menu page
under "Peds fighting you", "Peds fighting each other", "Calm peds" and
"General". Settings are saved by Kerosene when the API supports it.

Build with build.bat. The tuning constants are untested guesses (named in
src/core.cpp, src/player.cpp, src/lamps.cpp, src/lights.cpp and src/calm.cpp),
the crouch/stance read is not used, and neither calm peds nor the light
estimate has been probed in the game yet. See README.md.
