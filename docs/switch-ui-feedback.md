# Switch UI feedback reference

Bindings below were checked against the HOME applet in firmware 23.0.0. `FocusKey`,
`FocusTouch`, `DecideKey` and `DecideTouch` are the animation groups matched to CRC-32 keys
in `qlaunch_action.bksnd`. The embedded samples used by Lichii were resolved by file ID and
wave index. The HOME samples discussed here have identical decoded PCM and volumes in
the supplied 23.0.0 and 23.5.0 archives.

| Control or state | Focus | Activation or result |
| --- | --- | --- |
| Home game card (`RdtBtnIconGame`) | `SeGameIconFocus` | The generic decide animation has an empty sound label. The launch code selects `SeGameIconDecide` or `SeGameIconDecideSupend` based on the selected application's state. |
| Home shelf scrolling | `SeGameIconScroll` | The shelf callback uses the `PLAYER_ICON_SCROLL` sound group and selects a pitch by the item's registered position. |
| Newly found games | | Lichii uses `SeGameIconEffect` from the `RdtBtnIconGame` action group, played once after a scan adds entries to the visible home library. |
| Settings (`RdtBtnSet`) | `SeAppletGrayBtnFocus` | Both decide events bind `StartupSet`. |
| Settings primary categories | `SeSetNaviFocus` | The HOME executable selects the sound by name at text offset `0x477598` in 23.0.0. |
| All games (`RdtBtnFullLauncher`) | `SeFullLancherBtnFocus` | Both decide events bind `StartupFlc`. |
| Profile (`RdtBtnMyPage`) | `SeMypageBtnFocus` | Activation plays `qlaunch/StartupMypage` as Settings opens. After the account page has appeared, wait 300 ms and play the applet's `StartupMyPage` and `StartupMyPageContent` back-to-back on a separate stream. Leaving the page cancels the pending cue. |
| Return to HOME (`RdtBase`) | | `SystemAppletOut` binds `StartupMenu_Applet` and `GameOut` binds `StartupMenu_Game`. Both archive entries resolve to the same PCM and gain. |
| Controller screen (`RdtBtnCtrl`) | `SeAppletGrayBtnFocus` | Both decide events bind `StartupController`. All four directional limit events bind `SeKeyErrorCursor`. |
| Navigation row (`BtnNav_Root`) | `SeNaviFocus` | `SeBtnDecide`. The horizontal navigation row uses `SeNaviDecide`, which has the same PCM and volume. |
| Repeatable settings arrow (`BtnSlotArw`) | `SeBtnFocus` | `SeBtnDecide` on the first activation, `SeBtnDecideRepeat` for repeat events. |
| Dialog body (`DBaseNml`) | | `SeDialogOpen` on `In` or `ContentsIn`. |
| Cursor limits (`Cursor3`) | | `SeKeyErrorCursor` on `LimitL`, `LimitR`, `LimitT` and `LimitB`. |

My Page starts the 124.58 ms `StartupMyPage` before dispatching to `SceneMypNavMyPage`.
The `SceneMypCntMyProfile` content path starts the 790.04 ms `StartupMyPageContent` under
a separate one-shot flag. The launch and profile-content call instructions are
`0x4da3e4` and `0x4d13bc` in 23.0.0, and `0x4cf724` and `0x4c692c` in 23.5.0.
Within each version they call the same sound-start routine with different names. The
content path checks scene state and its one-shot flag. Its trigger does not wait for
the startup sample to finish, so the two samples can overlap.
Lichii queues the full 914.625 ms pair as a single cue with no inserted gap, following
the owner's listening comparison.

In 23.0.0, the initialization loop for the `N_Game` layout registers the scroll callback with
the item's index at NSO text offset `0x5dbd30`. At `0xb7f98c` the scroll-area update looks for
items that have moved into the visible bounds. It passes the stored index to the callback at
`0xb7fb10`. At `0x5f23e0`, the callback skips playback if its sound group is
already active and selects a pitch for sound 25, `SeGameIconScroll`. The signed semitone values are
`-5, 0, -3, 2, -5, -3, 0, -3, -7, -5, -3, 0, 2`. Values outside the table use the first
entry. The pitch helper converts semitones with the usual twelve-tone ratio. This is separate
from the 3.15 ms cue for a card gaining focus.

Lichii plays the focus cue when selection moves. During user-initiated shelf scrolling it
adds the scroll cue as a card enters the visible bounds, at the pitch for that card's position.
Lichii uses a 300 ms first-repeat delay and a 50 ms interval, based on the owner's PS5 recording
of the home shelf and keyboard focus. Directional movement in game lists uses a 150 ms delay
and a 30 ms interval. This includes Spotlight's grid and tree layouts, tree view, and both
All Games grids. Each successful step starts a cue on that step. When cues in the same group
overlap, the old tail fades over up to 8 ms while the new cue starts at full gain.

The home shelf wraps only on a fresh press at an endpoint. Lichii plays one focus cue and
spreads five scroll ticks across the wrap animation, following the owner's hardware comparison.
The top menu uses the same focus tick on entry and on
each horizontal step. Its explicit open action plays the open cue once, whether its popup
was already visible as a preview or had to be shown for the first time.

For generic Qt controls, use the navigation tick for rows and the button tick for buttons and
sliders. Button, toggle, checkbox, radio, selection and slider focus have the same PCM and
volume in the checked HOME archive. Keyboard character, delete, option and candidate cues
remain scoped to the keyboard. Blocked cursor and page events use distinct cue labels with
identical PCM in the checked archives. Lichii emits the first blocked step during a hold and
resets the boundary on a successful step or a new press. The first-blocked-step behavior was
reported by the owner on hardware.

Pointer presses on actionable desktop controls use the corresponding `FocusTouch` cue.
Ordinary buttons use `SeBtnFocus` and `SeBtnDecide`, navigation items use `SeNaviFocus`, and
HOME cover and profile hover changes the selection and uses the same focus cues as controller
navigation. Special actions retain their existing decision cue. Clicking outside a picker plays
the Back cue when the click dismisses it.
Blank areas and disabled controls are otherwise silent. A press dragged off its button does not
produce a decision cue. Editable text fields use the keyboard's
`SeSwkbdTextAreaTouch`. The `SeTouch` entry in the checked keyboard archive has zero gain.

In 23.5.0 `swkbd_action.bksnd`, `SwkbdBtnEnter` binds `FocusTouch` to `SeSwkbdEnterDown`
and `DecideTouch` to `SeSwkbdEnterUp`. Its `DecideKey` uses `SeSwkbdEnterDecide`.
`SwkbdBtnBS` has a distinct press cue and keeps its delete and repeat sounds.

Start a page's activation sound before constructing or switching to the new surface. My Page
plays a separate arrival cue once the profile view is visible. Lichii's
short controls and long transition sounds use separate playback streams on the same device.
Returning to either home shelf from All Games, another library view, a game, or an owned window
uses `StartupMenu_Applet`. HOME stops the outgoing transition and queues its cue on the arrival
stream, which ordinary controls and transition sounds do not clear.
