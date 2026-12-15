# Reference Check

A mono/stereo JUCE Audio Unit for Logic Pro with four local references, Spotify controls, and optional Spotify desktop audio routing through a companion macOS app. Routed Spotify audio uses the same monitoring filters and analysis tools as local references.

## Route Spotify audio into B

Requires macOS 14.2 or later and the Spotify desktop app on this Mac. This uses a Core Audio process tap, not Spotify's Web API or an audio download.

1. Install `Reference Check Capture.app` in `~/Applications/` alongside the installed Audio Unit (see Build and install).
2. Fully quit and reopen Logic. Insert Reference Check last on the output you monitor. Use one instance for Spotify routing.
3. Open Spotify, select **this Mac** as its playback device, and start a song. Set Spotify's own volume to full for a predictable source level.
4. Select **Spotify** above B to choose the source. Open **Connect Spotify** in the header, then click **Connect Spotify** in account settings. The settings Connect button enables audio routing and launches the companion silently in the background. There is no extra routing checkbox to enable manually. Account login adds API transport controls; routing can also work without completing login.
5. Start Logic's transport so the plugin receives audio callbacks. Grant the companion app macOS audio-recording permission when prompted. If capture fails, check **System Settings > Privacy & Security > Screen & System Audio Recording** (the wording varies by macOS version), then retry from the plugin. **Routing status** opens the optional helper panel when needed.
6. Return to A/B. A monitors the mix; B monitors captured Spotify. B's volume, frequency solos, Mono, Mid/Side, spectrum, and loudness measurements now act on Spotify inside Logic. Spotify continues advancing silently while A is selected.

Spotify login below is optional for audio routing. It adds the track display, scrubber, transport buttons, and Follow Logic. Without login, operate playback in Spotify. With login, the plugin sets Spotify's own volume to 100 once per routing connection; the B slider then applies gain locally. Select this Mac in Spotify: the API's active-device selection does not make remote phone/speaker audio capturable.

The helper runs without a Dock icon or a window during normal use. macOS may still display its required audio-recording permission prompt; Spotify login opens the browser when needed. **Routing status** opens a diagnostic panel; closing that panel leaves routing active. Saved projects with routing enabled automatically start the helper when Logic processes audio. Turn off the routing toggle to stop capture.

The companion captures only Spotify processes and suppresses their direct speaker output while connected, avoiding doubled playback. It sends stereo PCM over an authenticated loopback connection on port 43822 using a per-user 0600 routing key in `~/Library/Application Support/Reference Check/capture.token`. No audio is recorded to disk. The audio callback uses bounded queues; network work runs on workers. Playback has approximately 60 ms of buffering plus Core Audio/host latency, sample-rate conversion, and gentle correction for independent clocks. This is listening-oriented routing, not sample-accurate alignment or a zero-latency path. Only one plugin instance can use the companion at once.

Turning routing off, changing source, or losing plugin callbacks releases the tap and restores Spotify's normal output. The plugin fades back to the mix when captured audio is unavailable and attempts to pause Spotify if API control is connected. If no API connection is available, pause Spotify yourself before disabling routing or closing Logic. Closing only the plugin window leaves routing active. If the helper exits while routing remains enabled, the plugin attempts to restart it in the background. A stopped Logic engine may release routing after about one second; start playback to reconnect.

Automated tests cover the PCM receiver and monitoring path. The macOS permission prompt, actual Spotify capture, and interactive Logic playback still require a live check on the target Mac.

## Spotify API setup

1. Create a Web API app in the [Spotify developer dashboard](https://developer.spotify.com/dashboard). Spotify Premium is required for playback controls; development apps also have access and quota restrictions. If another account is testing the app, add that account in the dashboard's user management.
2. Register this exact redirect URI in the app settings:
   `http://127.0.0.1:43821/callback`
3. Reopen Logic and insert **Audio FX > DG Audio > Reference Check** last on Stereo Out. Use one instance for Spotify control to avoid competing commands.
4. Choose **Connect Spotify** in the header to open account settings. Enter the app's **Client ID**, then click **Connect**. Do not enter the client secret. Complete Spotify's authorization in your browser.
5. Open the Spotify desktop app, choose **this Mac** as its playback device, and start a reference song. The plugin displays the active track/device within about five seconds. Keep Spotify and Logic connected to the same speakers/interface.

Login uses Authorization Code with PKCE and a state-checked IPv4 loopback callback. The callback listener binds only to 127.0.0.1, closes after login, and times out after two minutes. If port 43821 is occupied, finish login in another instance or close the conflicting app. Refresh tokens are stored in macOS Keychain; access tokens stay in memory. Tokens and passwords are never written into Logic session state. The Client ID is public configuration and is saved globally in macOS preferences for Reference Check, so new instances across projects fill it automatically. Valid IDs from older saved sessions become the default when their editor is opened. A valid project-specific ID takes priority over the global default; partial/invalid edits do not overwrite the global default. The ID is also saved with the session. After reopening a session, press Connect to reuse the saved login. Disconnect removes the saved refresh token for this Client ID; it does not revoke the app at Spotify (manage app access in your Spotify account for that).

### Main view

The main view has large clickable **A / Your Mix** and **B / Spotify** buttons with their level sliders directly underneath. B also has a song-position scrubber, elapsed/total time, and icon buttons for previous track, play/pause, and next track. Drag the scrubber and release to seek. Position advances between Spotify's five-second playback updates and can briefly correct when a new update arrives. Seeking is disabled when playback information is unavailable or the item/device disallows it.

The switch above B selects **Local reference** or **Spotify**. Both buttons only switch the source. Use **Load references** in local reference mode to open the file picker; selecting Spotify does not enable routing or open settings. The separate **Connect Spotify** button in the header opens account settings; connect there to enable routing and account controls. Client ID, account connection, developer dashboard, Follow Logic, and an alternative source selector are on the separate **Connect Spotify** settings page. Use **Back to A/B** to return. New instances default to Spotify; existing sessions keep their saved source.

### Spotify search

Click the magnifying glass below B to search Spotify. Enter a track or artist query and press Enter or **Search**. Up to ten results show title, artists, and duration. Click a row's play icon, double-click a result, or select a row and press **Play** (or Enter). **X** closes the panel. The search panel uses short labels and status values, with no explanatory captions.

Search uses the connected account's catalog access. If disconnected, the search button opens account settings. Playback uses Spotify's active device and requires Premium/player API access; choose this Mac in Spotify and keep desktop audio routing active. Search itself does not download or decode audio. Spotify's access restrictions and rate limits still apply. Search runs on the existing API worker, supports encoded Unicode queries, discards superseded requests, and honors Retry-After.

Playing a result preserves the A/B selection: A continues to monitor the mix while Spotify advances silently through the captured B path. An explicit search-play action overrides stopped Logic transport just like the Play button, until an A/B or host transport change. A confirmed new track clears Spotify's old loudness-match trim and restarts its comparison/integrated history. Failed requests keep the existing track and match settings. Results and search queries are not saved into project state. Offline bounce and unavailable routing reject search playback.

Search request/response handling and playback commands are covered by simulated API tests. Actual catalog results and account/device playback require a live connected-account check. Official API references: [Search](https://developer.spotify.com/personal/documentation/web-api/reference/search), [Start/Resume Playback](https://developer.spotify.com/personal/documentation/web-api/reference/start-a-users-playback).

### Spotify controls without audio routing

The following describes the legacy external-player mode with **Route Spotify audio through plugin** off. With routing on, A/B and volume happen locally; playback controls still use the API.

- **B:** restores the plugin's Spotify volume setting and resumes playback. Your mix fades out after Spotify acknowledges the requests. Choose the song in Spotify itself.
- **A:** sends Spotify's volume to zero; its playhead keeps advancing. Your mix fades back in after the mute request succeeds.
- **Spotify volume:** percentage volume for the active Spotify device when B is audible. This is Spotify's device volume, not a gain applied by Logic. A keeps it at zero. Devices must support Spotify volume control. Volume changes are sent even while playback is paused, and commands target the device shown by the latest playback update. Unsupported device volume does not block Pause.
- **Follow Logic play/stop:** after the first B selection, Logic stop pauses Spotify and Logic play resumes it, including silently while A is selected. It does not synchronize song positions. Explicit Play and Pause override transport follow until the next Logic transport change or A/B selection. Turn this option off for independent Spotify playback.
- **Play / Pause / Previous / Next:** control Spotify's active player. A manual Pause keeps it paused until Play, an A/B change, or a Logic transport change. The scrubber seeks through Spotify’s API; it is not sample accurate. Use the magnifying glass below B to find tracks.
- **Disconnect / leave Spotify mode / unload the plugin:** the worker pauses Spotify and restores the configured Spotify volume if this instance had taken A/B control. If the network is unavailable, use Spotify's own volume and transport controls to recover. Closing just the plugin window leaves the processor and controls running.

Connecting in A does not automatically change existing Spotify playback. Click A or B to hand A/B control to the plugin. If the plugin loses its connection, the mix is released; Spotify may still be audible externally, so use its own controls if necessary. A/B, volume, and transport commands incur network/device delay. They are not instant and can fail or hit rate limits; errors appear in the Spotify status panel. A device may change outside the plugin; check the displayed device and select this Mac in Spotify.

Spotify requests, login, polling, and Keychain access run on a worker thread. The audio callback only publishes transport state and reads atomics. Playback state is polled every five seconds. HTTP 429 responses defer further requests according to Retry-After. If Logic stops sending audio callbacks, a roughly 1.5-second inactivity timeout also pauses Spotify when Follow Logic is enabled.

**Bounce:** offline/non-realtime rendering always passes the original mix at unity gain and asks Spotify to pause. Captured Spotify is also excluded from offline bounces. For realtime export, return to A, pause Spotify, and bypass/remove the plugin: hosts do not reliably identify realtime export, and a B-selected instance can print reference audio or mute the mix. Mix gain is a monitoring control and does not affect offline export.

## Loudness matching

Play your mix and reference together for at least three seconds, then click **Match B → A** beside Mono. The button becomes available when both sources have a fresh, valid measurement. You can keep listening to A while B is measured silently. Matching works with uploaded references and routed Spotify audio.

Matching uses BS.1770 K-weighted three-second short-term LUFS, measured before frequency solos and mono/Mid/Side listening. It applies the A-minus-B difference as a separate B trim, rounded to 0.1 dB and bounded to ±24 dB. The gain **locks** immediately: it does not keep adjusting with every musical change. **Match B → A** lights up while active; click it again to remove the correction, then click once more to calculate a new match. The main view shows the locked B trim. A's gain stays unchanged. Positive B gain can raise peaks; use the existing true-peak meter to check headroom.

Each uploaded reference slot has its own saved match; Spotify has a separate saved match. Switching slots restores their locked trims, replacing a file clears that slot's match, and project save/restore preserves the settings. Re-match when changing Spotify songs or when adjusting either level slider after locking. Matching history is not a whole-song measurement; compare similar musical sections. Silence, unavailable sources, stale data, and external-player Spotify mode cannot be matched. Locked gain and analysis are excluded from offline exports.

## Analysis tabs

The right edge has **Spectral Analysis**, **Loudness**, and **Stereo Analysis** tabs. Each opens the same slide-out card at the right. Click the active tab again to close it. The main window stays 680 px tall.

### Loudness

The Loudness card shows **A / Your Mix** and **B / Reference** (or Spotify) side by side, regardless of which side you are listening to. Both sources are measured before frequency solos, Mono, and Mid/Side. B includes locked loudness-match gain. The vendored MIT-licensed libebur128 1.2.6 implementation provides:

- **Momentary:** live 400 ms LUFS.
- **Short-term:** live three-second LUFS.
- **Integrated:** manually controlled gated LUFS, using the BS.1770 -70 LUFS absolute and -10 LU relative gates.
- **True peak max:** oversampled maximum in dBTP, with B's current locked trim applied.
- **Loudness range:** LU, available after 60 seconds of continuous source analysis.

Integrated begins paused. One combined **Start / Pause / Resume** button controls both sources: **Start** records both sources; **Pause** holds the integrated values and elapsed timers while Momentary and Short-term continue updating; **Resume** adds to the same measurement. **Reset** clears both integrated values and timers while preserving the current Start/Pause state. It does not clear spectrum averages or change locked match gain. B's integrated result measures the match gain used during each measured block; changing a locked trim does not retroactively change previously recorded integrated loudness. A/B listening changes preserve the measurement. An unavailable B is skipped while A can continue measuring. Loading/switching references, format changes, or an audio queue discontinuity start a fresh session; changing a base level restarts live comparison averages but preserves integrated history.

Measurements run with the editor closed and are not stored with the project. When callbacks stop, live values become unavailable and integrated values hold. External-player Spotify mode has no B data; route Spotify audio through the plugin to measure both. Histogram gating has the library's 0.1 LU resolution; this implementation is not independently EBU-certified.

### Stereo Analysis / Goniometer

The goniometer replaces the correlation number/bar with a live stereo point cloud for the selected source. A narrow vertical trace indicates mono/in-phase content; a horizontal trace indicates opposite-polarity content; a wider cloud indicates stereo differences. Left-only audio tilts toward the upper left, right-only toward the upper right. A neon phosphor display uses cool cyan/violet for mid-dominant points and warm violet/pink for side-dominant points. A soft glow and short filaments follow actual sample positions; a thin rim and simple crosshair preserve orientation. The outer rim turns amber when valid correlation is negative. No rotation or artificial deformation is applied. A fading trail persists for approximately 600 ms, making the stereo shape easier to follow; history clears on source/channel changes. The display automatically scales both axes equally to keep the shape readable; it is not an absolute level meter. The trace is drawn from actual audio samples on the meter worker, not from an estimated correlation value. A compact correlation bar below the scope shows -1 (opposite polarity), 0 (uncorrelated), and +1 (in phase), with a numeric reading. Silence or stale audio shows unavailable. Mid and Side RMS remain visible.

**Stereo / Mid / Side** buttons audition the selected mix, local reference, or routed Spotify audio. Mid is `(L + R) / 2`; Side is `(L - R) / 2`. The isolated component is sent equally to both speakers. Changes fade over 15 ms. Selecting a mode turns Mono off; selecting Mono returns the mode to Stereo. If both are automated simultaneously, Mono takes priority. Side is disabled on mono tracks. The mode is saved with the project and excluded from offline exports. The goniometer measures the full source before listening controls. Select Stereo to leave an audition mode; closing the card does not cancel it.

## Spectral comparison

Open **Spectral Analysis** on the right. The card has two views:

- **A/B overlay:** pink is A/your mix, orange is B/the selected reference or routed Spotify. Both traces update together, even while you listen to just one side. They use three-second exponential power averages, broad one-octave smoothing, and 24 smoothly joined display points. The reduced grid emphasizes overall balance rather than narrow peaks. B's displayed trace includes its locked loudness-match adjustment.
- **Tonal difference:** a level-normalized A-minus-B curve. Pink above zero means more energy in your mix; orange below zero means more in the reference. Overall level is removed using the sources' three-second LUFS difference. This is a comparison of the playing sections, not an automatic EQ prescription. Differences are displayed within ±12 dB with a simple zero line and broad, smooth curves.

Both views analyze the full sources after their level sliders and before frequency solos, Mono, or Mid/Side. This makes tone comparison independent of listening controls. A/B switching preserves both averages. Changing reference, source availability, sample rate, channel format, or base level starts fresh measurements. **Reset** restarts only the spectrum averages; integrated LUFS and locked gain stay unchanged. Averages continue with the card/editor closed; reopening shows the current results. When processing stops, the curves hold.

The frequency grid is 20 Hz–20 kHz. The analysis uses a 4096-sample Hann-window FFT with 50% overlap, averaged stereo power and coherent sine-amplitude calibration before one-octave power pooling. Low-frequency resolution is limited by FFT bin spacing. The difference curve omits bands without sufficient energy in both sources and bands beyond the available sample-rate range. Three seconds of audible A and B above -60 LUFS are needed for a normalized tonal comparison. External-player Spotify mode has no B analysis; enable audio routing to compare it.

PCM is copied into a bounded queue in the audio callback; FFT and loudness analysis run on a worker. Queue discontinuities restart measurements rather than combining broken audio history. Analysis does not change audio, and offline rendering bypasses it.

## Mono monitoring and mono tracks

Reference Check supports mono-in/mono-out and stereo-in/stereo-out instances, so it can be inserted on mono audio tracks as well as Stereo Out.

The **Mono** button above A folds the plugin's monitored stereo output to `(L + R) / 2`, then sends that same signal to both channels. Centered sounds keep their level; opposite-phase sounds cancel, making it useful for checking mono compatibility. The change fades over 15 ms. The button applies to your mix, uploaded references, and routed Spotify audio. A mono track is already mono; stereo reference files are automatically averaged into its single output channel. The button is saved with the session.

Spotify can be folded when audio routing is enabled; external-player mode cannot be folded. Mono monitoring is excluded from offline exports. Bypass monitoring before a realtime export if you want the original stereo mix.

## Listening bands

A always shows a **Solo frequency range** heading and an inline row of Subs, Lows, Mids, Highs, and High Highs buttons, including while Spotify controls are selected. B shows the same controls when using an uploaded local reference or routed Spotify audio. Click a band to solo it; click it again for Full Range. **Shift-click** adds or removes bands from the current selection. A regular click on a combined selection returns to an exclusive solo. Removing the last selected band restores Full Range. Adjacent selections merge into one continuous range (Subs + Lows becomes 20–250 Hz), avoiding an internal crossover bump or dip; separated selections keep the intervening frequencies excluded. Active solos are shown when reopening a saved session. Choices and combined selections are independent on A and B and saved with the session. Existing single-band projects retain their choices. Hover a band for its frequency boundaries:

| Choice | Range |
| --- | --- |
| Full Range | Unfiltered |
| Subs | 20–80 Hz |
| Lows | 80–250 Hz |
| Mids | 250 Hz–2 kHz |
| Highs | 2–8 kHz |
| High Highs | 8–20 kHz |

Band isolation uses eighth-order Butterworth high-pass and low-pass filters (48 dB/octave per edge), with four biquads on each edge. Boundaries are substantially stricter, with a nominal -3 dB cutoff and approximately 48 dB rejection one octave outside the band. These remain gradual filters rather than brick-wall cutoffs; steep filters can ring around transients. Changes fade over 15 ms. At low sample rates the upper cutoff is limited below Nyquist; a band entirely above the available range is silent. Full Range passes the original signal. The filters are for monitoring and do not affect offline exports. Source RMS metering and LUFS matching continue to use the unfiltered sources. For realtime export, bypass the plugin first.

With audio routing disabled, Spotify plays externally and B's frequency controls are hidden. A's mix can always be filtered.

## Local reference mode

On the **Connect Spotify** settings page, choose **Local reference file**, return to A/B, and load a WAV, AIFF, FLAC, or MP3 you have permission to use. References decode into memory (up to 256 MB per slot, with four slots); large-file loading may briefly occupy the interface. Place the plugin after your mix processing so references bypass your mix EQ, compressor, and limiter. Keep Logic's output fader at unity for predictable monitoring.

A plays your mix; B plays the reference. The reference advances in both A and B while Logic plays, pauses when Logic stops, and loops at the end. Restart reference returns to its beginning. It does not chase Logic's timeline. Mono files play through both channels. Playback uses linear sample-rate interpolation. Switching uses a 10 ms linear fade; gain changes use 20 ms smoothing.

Use **Match B → A** for three-second LUFS matching (see Loudness matching). The Mix RMS readout remains a source-level indicator before gain; it is separate from LUFS matching.

Use **Load references** to select up to four audio files in one dialog. Selecting multiple files fills slots 1 onward and selects slot 1; unfilled slots keep their existing files. Selecting one file replaces the slot currently selected in the B-side dropdown. Select an empty slot first to add a file without replacing an existing reference. More than four selected files or an unreadable file leaves the current slots unchanged.

The dropdown below B's volume switches between the four named references. Switching loaded slots uses a 15 ms fade; each slot keeps its current play position while switching during the session. Restart affects the selected reference. B's volume and frequency solo controls are shared between slots. Locked loudness-match trims are separate for each slot.

All four file paths and the selected slot are saved with the session, but audio is not embedded. Playback positions start from the beginning when reopening. Keep the files at those paths. Missing files are labeled in the menu; selecting an empty or missing slot leaves the mix audible. Older single-reference sessions restore into slot 1.

## Build and install

Requires macOS, Xcode Command Line Tools, CMake 3.22+, and JUCE (defaults to `/Applications/JUCE`). The Spotify credential store uses Apple's Security framework, so this project currently targets macOS.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DJUCE_PATH=/Applications/JUCE
cmake --build build --config Release -j 4
```

The Audio Unit is `build/SpotifyAB_artefacts/Release/AU/Reference Check.component`; the standalone app is in the adjacent Standalone directory. Copy `build/ReferenceCheckCapture_artefacts/Release/Reference Check Capture.app` to `~/Applications/` for Spotify routing. Copy the component to `~/Library/Audio/Plug-Ins/Components/`, then reopen Logic. If needed, rescan in Logic's Plug-in Manager.

## Validation

```sh
cmake -S . -B build -DSPOTIFYAB_BUILD_TESTS=ON
cmake --build build -j 4
ctest --test-dir build --output-on-failure
auval -v aufx SpAb DgAu -strict
```

Automated checks cover local playback, mono expansion, looping, sample-rate conversion, RMS matching, offline rendering, missing-reference fallback, session restore, the RFC 7636 PKCE challenge vector, OAuth callback state/path rejection, and Spotify A/B, volume, transport, failure recovery, and offline transitions, plus scrubber seek requests, end-of-song clamping, unavailable seeking, and failed seeking using simulated API responses. Capture checks also exercise packet validation, 44.1/48/96/192 kHz conversion, prebuffering, stereo channel preservation, disconnect fallback, local captured gain, captured A/B, API routing transitions, and offline exclusion. Search checks cover query encoding, response filtering, stale-query cancellation, rate-limit backoff, queue saturation, JSON playback bodies, active-device targeting, preserved A/B state, stopped-transport overrides, and playback failure/route/offline guards. Comparison checks cover known LUFS offsets at multiple sample rates, gain-invariant tonal differences, EQ difference direction, silence rejection, background dual-source analysis, A/B and solo history preservation, fixed and bounded match gains, stricter filter stopbands, combined contiguous/noncontiguous bands without crossover gain artifacts, combined A/B session restore, Shift-click selection behavior, goniometer geometry and trace sampling, dual integrated Start/Pause/Resume/Reset timing, independent live loudness while paused, match gain in integrated B, reference-slot isolation, session restore, and captured monitoring gain. Real account authorization, macOS capture permissions, actual process-tap audio, Keychain prompts, Spotify-device behavior, and interactive Logic playback require a live check with your account; automated checks do not establish those work end to end.

## Spotify platform

The Web API controls Spotify's player; it does not expose decoded audio. Optional audio routing uses the macOS Core Audio process-tap API independently. There is no download or DRM bypass. Spotify's platform policies restrict commercial streaming integrations and altering/mixing Spotify content; this prototype is not a claim of Spotify approval or distribution eligibility.

Official references: [PKCE](https://developer.spotify.com/documentation/web-api/tutorials/code-pkce-flow), [redirect URIs](https://developer.spotify.com/documentation/web-api/concepts/redirect_uri), [player controls](https://developer.spotify.com/documentation/web-api/reference/start-a-users-playback), [volume](https://developer.spotify.com/documentation/web-api/reference/set-volume-for-users-playback), [platform policy](https://developer.spotify.com/policy).

JUCE's license applies to builds and distribution; see your JUCE installation's LICENSE.md.

Third-party loudness implementation: `ThirdParty/libebur128` (v1.2.6, pinned source commit and MIT notice in that directory). The MIT notice is also copied into the built AU and standalone app bundles.
# Reference-Checker
