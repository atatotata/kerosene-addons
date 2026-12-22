Stealth Sight 0.1.0 - a Kerosene addon by atatotata (StealthSight.asi)

Peds that cannot see their target well aim worse. The addon measures sight with
the game's own line-of-sight check plus a few budgeted rays, then scales a ped's
accuracy down by how much of its target it can actually see. Distance, night
and weather types shorten sight further. An experimental option lets a ped that
stays blind to you stop and search the last place it saw you.

Everything is off by default. Turn features on in the "Stealth Sight" menu page
under "Peds fighting you" and "Peds fighting each other". Settings are saved by
Kerosene when the API supports it.

Build with build.bat. The tuning constants are untested guesses (named in
src/core.cpp), the crouch/stance read is not used, and whether lose/search can
really make a ped give up on you has not been probed yet. See README.md.
