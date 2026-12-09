# Testing Anchor

## Host and package checks

Run from the Anchor directory with the fork SDK at `../../az-mods-sdk`.

```sh
make unit ui-test
make unit CC=clang UNIT_SAN_FLAGS='-fsanitize=address,undefined -fno-sanitize-recover=all'
make test
../../az-mods-sdk/tools/azmod-pack build .
../../az-mods-sdk/tools/azmod-pack package .
```

The packager validates the ARM64 library and writes `dist/anchor-<version>.azmod`.

The unit suite drives Anchor's registered deck-status callback through INITIAL, CHANGE
and RESYNC. It verifies same-track reloads, eject, stale receipts, coherent phrase and
grid revisions, borrowed-array lifetime, live cue edits and zero-time cues. Prepared
loops, paused resizing and EXIT update the plan from the working loop fields. The
planner suite checks PLAY grace and the exact start of the final EXIT pass.
Retry tests cover automatic and picked phrases, joined sections, missed PLAY and
EXIT windows, loop phase, and keeping B fixed. They check that an unusable match
is skipped and that a cue with a phrase label never triggers a retry.
It also covers short loops requiring more than 64 passes, pitched playback,
the approach from before loop-in, and grid targets on tracks that begin mid-bar.
Lifecycle checks retain established A/B roles when the outgoing deck enters a
loop, while still honoring an explicit incoming-deck change.

The UI suite uses production drawing and input for Ribbon, Card, Sidebar and settings.
It checks text bounds, picker paging and selection, separate A/B targets, **Set here**,
layout changes and sidebar toggling with empty decks. The core's SDK drawing test
checks the two-deck surface mask independently of deck events.

The SDK harness soaks the mod with randomized deck states, settings pages and
reloads in plain, ASan/UBSan and TSan passes. Its plain Linux pass also checks
callbacks for heap allocation and I/O.

## Render previews

`make previews` requires Pillow and a local monospace font. It renders the production
drawing calls into PNG, SVG and JSON files under `output/implemented-previews/`. The
host font differs from the deck's native font. After `make ui-test`, run
`out/render_ui file.json play ribbon` to capture one draw list. Try other states
such as `now`, `exit` and `selector` with the `card` or `sidebar` layout.

## Physical deck

Use a core build with deck-status events and the two-deck surface mask.

1. Open Anchor with empty decks. Switch among Ribbon, Card and Sidebar and confirm
   the saved layout survives a reload. Open and close Sidebar while both decks are
   paused. Switch to four-deck, browse and source views, then back to two-deck.
2. Load two analyzed tracks. Start A and select phrase, Hot Cue and grid targets.
   Edit a live Hot Cue while the picker is open and confirm the list updates.
   Confirm an empty live cue bank clears its chips.
3. Pick B's phrase start, Hot Cue at zero and **Set here**. Beat-jump and resize
   its loop. Verify B's selected time stays fixed. Reload the same track and
   confirm the old target and picker clear.
4. Prepare a loop with B paused. Verify **LOOP READY**, resize it and watch the
   PLAY countdown update before B starts. Check both incoming-deck directions.
5. Confirm the final bar turns amber and PLAY NOW appears at the launch moment.
   Check that the final playing loop pass shows EXIT LOOP NOW and that the
   released run reaches the marked B target on A's boundary. Record audio to
   measure alignment and check a deliberately missed launch.
6. Unmatch the tempos, then match them. Confirm the guide suppresses the action
   while the warning is shown. Try cue audition and reverse playback and confirm
   the forward countdown waits for usable playback.
7. Enable **Retry on miss** in Phrase mode. Pick the first of two chorus endings
   with a different phrase between them. Miss PLAY and verify that the countdown
   moves to the second chorus ending and B stays fixed. Repeat with B looping
   through the final EXIT pass. Miss the last usable chorus and check for
   **PICK A LATER TARGET**. Turn retry off and confirm the first miss prompts you
   to choose a target.
