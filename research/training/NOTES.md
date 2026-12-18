# Training Levels (game 1.0.2.1)

## Shared training requests in training.8

The +1 and target controls both call requestLevel. Each upward step calls requestStoryWorkout.
The downward direction uses requestStoryWorkoutLoss from the matching local ViceHook 0.3.4
extension. See `docs/STORY_WORKOUT.md` in the companion checkout. Restart after changing the
DLL. A missing export stops the request. The plugin has no direct tier or attribute writer.

| Character | Workout handlers for strength and cardio | Promotion functions | Old timer removal |
| --- | --- | --- | --- |
| Jason | 266424, 266C90 | 223169, 223B24 | 126A01 |
| Lucia | 2581F3, 258A5F | 1F7F86, 1F8941 | 0BC8E7 |

All four promotion routines take the character and the current three-cell tier profile by value.
They run the game's level settlement, including its rewards. This skips the workout accumulation
phase. The menu reads back the actual tier, cap and (for strength) profile before the next step.
The game controls when the new appearance is shown. No player switch is requested. A matching
target is a no-op. Closing the menu, switching mode or leaving the page cancels remaining steps.

For a lower target, the host schedules an expiry only for that track and runs the character's own
maintenance callback. One expiry normally consumes one session credit. At zero credits the next
expiry drops a tier. The host stops at the first tier change, a refusal or four expiries.
The game still owns the effects, future timers and other events already due on that tick.

The synthetic tests cover a delayed appearance update with an outstanding dress event. They do not
execute the game's interpreter or observe the camera in a running game.

## Record layout and historical context

The earlier build edited the CurrentLevel statistic. In a Vodka session it read back 4 for both categories
while the Fitness screen stayed unchanged. The statistic is downstream of the character simulation.

The 1.0.2.1 Game Modes listing builds an 88-byte Fitness view in `0BC19F`. It copies strength and cardio from
the character's physique state (the owner's state reference at +0x50, then +0x08 for the embedded values,
then +0x14 and +0x20 respectively). The phone uses the view's +0x00 and +0x14 in `1B648A` and `1B68A3`,
adding one for display. The workout paths `1F7F86` and `1F8941` change those source levels before reporting stats.
Only the normal displayed tiers 1–4 are editable. A special strength tier, a mission hold or ambiguous
records prevent the corresponding edit.

## Reconstructing a workout without a modified character

The installed story000.rpf entry 715 has a readable 8,648-byte profile for build 1.0.2.1.
Its uncompressed SHA-256 is faead74d36d93d5c129d77ed84348291adceaeba8ec1c64e1be9a81096407cee.
Both characters have four regular weight tiers (40, 60, 80 and 100). For each one, the muscle values
are 40, 60, 80 and 100 for Jason, 40, 60, 80 and 90 for Lucia. Lucia also has a special profile at
muscle 100 and weight 40. This editor does not grant access to it.

- Game Modes 2581F3 and 258A5F accumulate effort per track. The thresholds for the first three
  levels are 30, 60 and 90. Each completed window increments a session counter. Three sessions
  trigger promotion, subject to the game's story and upper-tier gates.
- 1F7F86 and 1F8941 clear the selected track's effort, session counter and work list, then schedule
  recovery (events 3 and 4). Strength selects a body using strength and existing weight through
  0x2F989D7004B07C3F and queues event 6. Cardio has no body lookup. Both publish the raw tier
  through 0xEBAF6C9480F85AE3. 255C96 retains two sessions when a level is lost.
- The profile lists award IDs. The matching item database links each regular strength gain/loss to
  901F1EC7 / E327A79D and cardio to D7EDE5EB / EF46A57B.
  Shared 7EF2F7, 7EEECF and 67A791 route the two limits to character attributes 30 and 31.
  3DCECF changes the limit by the item's value (+10 or -10), maintaining the previous deficit
  in attributes 0 and 1. Gains include a refill. Kerosene reads the result and never reapplies it.
- 2576D3 and 1F7C9C handle the dress event and publish muscle and weight through attributes 29 and
  14. The game schedules and consumes the event. Verification does not wait for it. The optional muscle
  override is session-local. It leaves the user's saved sliders and manual body fat alone.

Versions training.5 through training.7 included a separate manual writer. It was removed in training.8.

The owner and event-list checks build on the findings of Syarx in
[Kerosene #100](https://github.com/ACDevkit/Kerosene/pull/100) and worldsmith by worldsmithh.
The field mapping was checked against the [Game Modes](https://www.leonidapedia.wiki/code/programs/gamemodes)
and [Shared](https://www.leonidapedia.wiki/code/programs/shared) script listings. The archive entry
was located with the [game file index](https://www.leonidapedia.wiki/downloads/game-data#data-game-files-index).

Game Workouts uses the same scoped story VM character map as Training Levels when the arena is available.
This follows the actual arena address, including Vodka sessions where both owners are above 8 GiB or live in a suballocation.
The 4–8 GiB scan is retained for runtimes that cannot expose the arena. When a lookup is interrupted,
ambiguous or exceeds four seconds, the page offers a retry and disables editing.

The simulator uses synthetic, separate character records, including an invalid lookalike and a stale reference.
In game, close the phone and stand on foot. Select a different level, confirm once, then reopen Fitness.
Compare both characters, the unedited track, the outfit and the values after a normal save and reload.
Static analysis and the simulator cannot establish the rendered appearance or save persistence.
