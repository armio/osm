# Open Sound Meter v1.5.2: FOH readiness review

Reviewed fork: `armio/osm` at `1e08de2` (matches upstream `psmokotnin/osm` tag v1.5.2, 2025-09-13).

**Update, 2026-12-09:** the Leq problems (1.1) and the coherence drift (1.2) are fixed on `master` ([PR #2](https://github.com/armio/osm/pull/2), merge `91ce0d1`). Everything not marked **[fixed]** still describes the code as reviewed.

The goal was to judge whether it can be trusted at front-of-house during live shows. FOH use here means three things:

- a live transfer function, with the console feed as reference and a measurement mic;
- an RTA;
- SPL and Leq monitoring over several hours.

**How the review was done:**

- Read the measurement and DSP core directly. Audio I/O, the signal generator and the remote/network server were reviewed in parallel, and their key claims were then re-checked in the source.
- Built it on Ubuntu 24.04 with Qt 5.15.13 and ran it under a virtual display (no sound card).
- Ran numeric checks using the project's own source files: weighting accuracy, the Leq integrator, delay-buffer alignment, phase averaging with a silent reference, and a line-for-line mirror of the coherence running sums.

**Confidence tags used below:**

- **[tested]** reproduced with the project's own code.
- **[verified]** confirmed by reading the full code path.
- **[reported]** found by a parallel reviewer and spot-checked, but not every path re-traced.
- **[fixed]** fixed in this fork since the review. The original finding is kept for reference, followed by what changed.

---

## Verdict

**Use it at FOH for live transfer function, delay finding, RTA and SPL trends.** That core is solid:

- Measurement and reference come from the same audio frame, so they can't drift apart in normal operation.
- Averaging (the default LPF mode), FFT and windowing are reasonable.
- A-weighting is within IEC class 1 tolerance at 48 kHz.
- Coherence stays accurate over multi-hour runs (since the fix in 1.2).
- It built cleanly and ran stably.

**Leq is now fit for tracking exposure during a show.** Since the fix in 1.1 it integrates every sample and reads correctly from the first second. It is still not a certified sound level meter (see 1.7 and 1.8), so where a legal limit is enforced, use a class 1 meter for the official number.

**Know its failure modes:**

- When an input dies, it can **freeze silently**.
- Its **remote server has no security**.
- Its **generator has no fades or level protection**.

Most of these are straightforward to fix in the fork.

---

## 1. Issues that affect numbers you would act on

### 1.1 Leq read low, sometimes by a lot [tested] [fixed]

`src/math/leq.cpp`, `src/math/integration_tree.cpp`, `src/chart/meterplot.cpp:341`, `src/chart/opengl/levelseriesrenderer.cpp:108`

- **It ramps up from far too low.** The value always divides by the full window length, even before the window has filled. Test with a steady −20 dB input:

  | Window | After 1 min | After 15 min | After 60 min | After 120 min |
  |---|---|---|---|---|
  | 15 min | −31.8 | −20.0 | −20.0 | −20.0 |
  | 60 min | −37.8 | −26.0 | −20.0 | −20.0 |
  | 120 min | −40.8 | −29.0 | −23.0 | **−22.45** |

  So for the first 15 minutes of a show, a 15-minute Leq **under-reads**. That is the dangerous direction for a noise limit.
- **The 120-minute Leq is permanently 2.45 dB low.** The tree only has 4096 one-second slots, so seconds 4097–7200 are dropped but still counted in the divisor.
- **It is sampled, not integrated.** Once per second it takes the current *Fast* value, which is a 125 ms window. So the Leq is built from 12.5% of the audio. On a steady signal that averages out; on music it is noisy, and it is not an integrating Leq.
- **The level-history chart's Leq is computed inside the OpenGL render function.** If that chart isn't being redrawn, it doesn't advance. The meter-widget Leq uses a 1 s GUI timer instead.

**Fixed in `43924eb`:**

- **Every sample is integrated.** The measurement keeps running totals of weighted energy and sample count for each weighting curve. Each Leq takes the difference once a second.
- **Time comes from the audio itself.** The number of seconds added is the number of samples received divided by the sample rate. A paused measurement, or a chart that wasn't redrawn for a while, no longer skews the result. The chart's Leq is fixed in both the OpenGL renderer and the Metal renderer used on macOS.
- **Correct while the window fills.** Until the window is full, the Leq averages over the seconds collected so far. The meter shows "--" until the first second is in.
- **The 120-minute window keeps all 7,200 seconds.** The integration tree is now deep enough for them (room for 8,192 one-second slots, up from 4,096).
- **What restarts it:** changing the source, the weighting curve or the window length.
- **Stored and remote sources** have no running totals. For them the Leq adds the Slow (1 s) level once a second, which still covers the whole signal.

Same tests, project code:

| Test | Before | After |
|---|---|---|
| Steady −20 dB after 1 min (15 / 60 / 120-min windows) | −31.8 / −37.8 / −40.8 | −20.00 |
| Steady −20 dB, 120-min window, after 120 min | −22.45 | −20.00 |
| Bursty program: 125 ms at −10 dB each second, otherwise −40 dB (true Leq −19.00) | −40.00 | −19.00 |
| 30 s pause in the measurement | not tested | not counted as silence |

### 1.2 Coherence went wrong after long runs [tested on a line-for-line copy] [fixed]

`src/math/coherence.cpp:86-170`

Coherence is kept as running sums in single-precision floats: each tick subtracts the oldest frame and adds the newest. Rounding error builds up and is never cleared:

- *Reset average* doesn't reset it. Only changing the FFT size does.

A simulation of one frequency bin (depth 21, 12.5 updates/s) with perfectly coherent signals, so the true value is 1.000:

| Scenario | Result as reviewed |
|---|---|
| 3 h of music, then that bin 60 dB quieter | coherence of 22.7, or NaN in 424 frames |
| 0.5 h, then 60 dB quieter | 0.92–1.29 |
| then only 40 dB quieter | within about 3% |

A 60–80 dB drop in a bin is normal between songs, especially on a console feed that goes to digital silence. Coherence also fades or blanks the magnitude trace (`magnitudeseriesrenderer.cpp`), so the trace can go wrong too.

**Fixed in `43924eb`:**

- Each update now sums the 21-frame history directly, so no rounding error builds up.
- A bin with no signal reads 0 instead of NaN, and values are capped at 1.
- *Reset average* now clears coherence too.

With the project's code, all the scenarios above now read 1.000. Uncorrelated noise reads 0.19 (about 0.2 is expected with 21 frames), and a silent reference reads 0.

### 1.3 A silent reference ruins FIFO phase averaging until you reset [tested]

`src/source/measurement.cpp:584-603`, `src/math/complex.cpp:64`, `src/math/averaging.cpp:23-37`

- If the reference is exactly zero (a muted console output, or a stopped generator used as "Loop"), the phase calculation divides 0 by 0 and gives NaN.
- In **FIFO** averaging mode, NaN enters the running sum and stays there. In the test, the phase was still NaN after 50 frames of good signal.
- The default **LPF** mode guards against NaN and is fine.

### 1.4 Input stalls are silent [verified ALSA/WASAPI, reported CoreAudio/ASIO]

`src/audio/plugins/alsa.cpp:307-334`, `src/audio/plugins/wasapi.cpp:344`, `src/audio/plugins/asioplugin.cpp:554`

There is no "no data" signal anywhere, so SPL, Leq and spectra just hold their last values.

- **ALSA (Linux):** after a USB unplug, the read fails immediately. The loop still calls every measurement with the *previous* buffer, and doesn't handle the disconnect error (`ENODEV`). Result: endless replay of stale audio, a frozen but plausible-looking display, and one CPU core at 100%.
- **WASAPI (Windows):** the capture thread exits quietly after a 1 s timeout (unplug, device invalidated, format change). The UI still looks live.
- **ASIO (Windows):** a driver reset request stops the streams without restarting them or reporting an error. The streams are then deleted while the measurement still points at them, so toggling the measurement can crash the app.
- **Re-plugging:** ALSA and WASAPI never refresh the device list, and ASIO enumerates once at startup. A re-plugged interface needs an app restart.

### 1.5 Opening a project before plugging in the interface scrambles channels [verified]

`src/source/measurement.cpp:882-889`

- `checkChannels()` sets a channel to "count − 1" when it is out of range. With the device missing, the count is an unsigned 0, so the result wraps to 4,294,967,295, which the code treats as the **generator loopback**.
- Once the interface reappears, that value is clamped to the last channel. Measurement and reference can then both sit on the same channel: a flat transfer function with perfect coherence.

### 1.6 Delays above about 1.25 s at 48 kHz, or 0.6 s at 96 kHz, corrupt the transfer function [tested]

`src/container/circular.h`, `src/source/measurement.cpp:426-445`

- The channel buffers hold 65,536 samples, and one buffer also carries the delay padding.
- The delay box allows ±96,000 samples. Results from the project's own buffer class:

  | Sample rate | Delay setting | Misaligned sample pairs |
  |---|---|---|
  | 48 kHz | up to 60,000 (1.25 s) | 0% |
  | 48 kHz | 64,000 | 60% |
  | 48 kHz | 90,000 | 100% |
  | 96 kHz | 50,000 (0.52 s) | 0% |
  | 96 kHz | 60,000 (0.625 s) | 28% |

- The buffer never protects against overflow, so a processing stall of more than about 0.6 s (96 kHz) also garbles a frame.

### 1.7 Weighting accuracy depends on sample rate [tested]

`src/math/weighting.h:44-46`

The overall gain constants were tuned by hand for 48 kHz.

| Sample rate | A at 1 kHz | C at 1 kHz | Notes |
|---|---|---|---|
| 44.1 kHz | −0.15 dB | −0.17 dB | |
| 48 kHz | within 0.03 dB | within 0.03 dB | +1.0 dB at 16 kHz, +2.5 dB at 20 kHz (inside class 1) |
| 96 kHz | +0.62 dB | +0.88 dB | |

At 96 kHz, after "apply estimated gain for 94 dB" (which calibrates on dBA), **dBC reads about 0.3 dB high and dBZ about 0.6 dB low**.

**Fix:** normalise the weighting gain at 1 kHz at run time.

### 1.8 "Fast" and "Slow" are not IEC time weightings [verified]

`src/math/meter.cpp`

They are 125 ms and 1 s rectangular moving averages, not exponential time constants. Fine for mixing; not comparable with a class 1 SLM on fluctuating program.

### 1.9 Some calibration files fail to load silently [verified]

`src/source/measurement.cpp:757-799`

- Only tab or comma separators are accepted. Space-separated files (common for some mics) load nothing, and `calibrationLoaded` stays false.
- Rows are assumed to be sorted, and a repeated frequency divides by zero.

### 1.10 Delay finder

`src/math/deconvolution.cpp`

- It runs a single 65,536-point deconvolution about every 2 s.
- It does no averaging and no coherence weighting. It divides by the reference with only a −140 dB floor, so frequency bins where the program has little energy dominate.
- With sparse program material the estimate can jump. Treat it as a suggestion and confirm the delay on the impulse or phase trace.
- Range is ±0.68 s at 48 kHz and ±0.34 s at 96 kHz.
- *Assessed by reading; not tested with real program material.*

---

## 2. Remote server (iPad/remote app) [verified key claims]

`src/remote/*`

**How it works:**

- Off by default, and not restored at launch.
- When on, it listens on **TCP 49007 on every IPv4 interface**, sends a UDP broadcast every second (hostname, every source UUID and name), and multicasts 12.5 data packets per second per source.

**Problems:**

- **No authentication.**
  - Anyone on the network can read everything.
  - They can change any property: input device, calibration, gain, delay, mode, channels.
  - They can call `destroy`, `setError` or `deleteLater` on a source.
  - If remote generator control is on, they can enable the generator and set any gain or output device.
- **Crashes from a single packet:**
  - The 4-byte length field is trusted and passed straight to `reserve()` (`tcpreciever.cpp:65-71`). A huge value likely makes Qt throw out-of-memory, which isn't caught.
  - `{"mode": 8}` makes the measurement thread throw from `m_FFTsizes.at()`.
  - Generator type −1 passes the bounds check (signed `QList::size()`) and indexes `m_sources[-1]`.
  - A delay of 2,147,483,647 makes `updateDelay` loop about 2 billion times while holding the audio lock.
- **Threading:** settings are written from the network thread onto objects that belong to the GUI thread, and spectra are read without the data lock. Sporadic crashes are possible even with your own tablet [reported].
- **Bandwidth:** each pull serialises the whole spectrum as JSON, about 1.5 MB per reply at FFT14 (estimate). The tablet polls up to 4 times per second [reported].

**Safe use:**

- Leave the server off unless the tablet is in use.
- Run it on a private AP or VLAN with just the laptop and tablet — never on Dante or AVB control networks, or venue Wi-Fi.
- Firewall TCP 49007 to the tablet's IP only.
- Never enable remote generator on a shared network.
- Don't run "Client" mode on the FOH machine on shared networks.

---

## 3. Signal generator [verified key claims]

`src/generator/*`

**Good:**

- It **always starts OFF**. `enabled` is never restored.
- No channels selected means silence.
- NaN output turns it off.
- Pink is a proper Voss-McCartney pink (within about 1.3 dB from 31.5 Hz to 16 kHz, about 13 dB crest factor).

**Risks:**

- **No ramps anywhere.** On/off, gain, type, device, polarity and channel changes all happen instantly (`outputdevice.cpp:97`). The sweep also clicks at every wrap.
- **Level jumps when you change type while running.** At the same gain setting, RMS is:

  | Signal | RMS |
  |---|---|
  | Sine | G −3 dBFS |
  | White | G −4.8 dBFS |
  | Pink | G −15.9 dBFS |
  | MLS | G −18 dBFS |
  | Brown | G −22.8 dBFS |

  So Pink → White is +11 dB and Pink → Sine is +13 dB, instantly [reported, simulated].
- **"Burst" is a DC square wave, not noise.** It alternates 0 / +G at random, about every 42 ms (`burstnoise.cpp:30`). Most of its energy is below 10 Hz, which is hard on subs with no high-pass filter, and every flip clicks.
- **No gain limit in C++.** The limit exists only in the QML spin box. A remote client or edited settings file can set any gain, which is then saved. Above 0 dBFS it hard-clips on float paths and may wrap around on ASIO integer formats [reported].
- **Restored at startup:** type, gain, frequency, device and channels. One Ctrl+G replays last session's signal. That could be a 20 kHz sine at 0 dB; the default gain is −6 dB, so a default sine is −9 dBFS RMS.
- **0 Hz sine is DC.** The frequency box allows 0 Hz, and "octave down" from 1 Hz reaches it.
- **Hot-plugging while the generator panel is open can move it to a different interface,** with the same channel numbers (`GeneratorProperties.qml:209-216`) [reported].

**Operational rule:** always run the generator through a console channel that you control and that starts muted.

---

## 4. Other stability notes

- **The audio callback waits on the DSP lock** (`measurement.cpp:470` vs `transform()`). On Linux one ALSA thread serves every measurement on an interface, with about 21 ms of headroom at 48 kHz. Several measurements at FFT16 or LTW mode risk overruns, and each overrun replays a stale block [reported].
- **ASIO:**
  - The callback lists are changed without a lock while the driver thread iterates them [reported].
  - `qFatal` aborts the app on unhandled sample formats such as Int32LSB24 [reported].
- **Input filter change race:** `transform()` copies `m_inputFilters` without the atomic load that the writer uses (`measurement.cpp:515` vs `:291`). Rare; only when you switch the Z/A/C input filter while measuring.
- **Autosave rewrites the file in place every 30 s** (no temp file and rename). A power cut mid-write loses the autosave, though it won't crash on next launch.
- **WASAPI:** shared mode only, with system effects (APOs) applied. Output is capped at 2 channels. Silent packets are dropped rather than written as zeros, so meters hold [reported].
- **ALSA:**
  - Capture-only devices (UMIK-style USB mics) can be opened at a placeholder rate of 1 Hz, because the default rate is only probed via playback [reported].
  - PipeWire or PulseAudio holding the card hides it.

## 5. Build notes

- Builds cleanly on Ubuntu 24.04 / Qt 5.15.13 / GCC. There were 47 warnings, mostly harmless. One is a real fall-through at `levelseriesrenderer.cpp:108` (RMS falls into the Leq branch; harmless in practice). **[fixed]** in `43924eb`, in both the OpenGL and Metal renderers.
- **At run time it needs the Qt Quick Controls 1 QML module** (`qml-module-qtquick-controls`), plus the usual Controls 2, Dialogs, Layouts and GraphicalEffects modules.
- **Every Linux build** runs `linuxdeployosm.sh` as a post-link step. It runs `make clean` and **downloads and runs `linuxdeployqt` from GitHub**. So every build is a full rebuild with a network fetch. Remove that step from `OpenSoundMeter.pro:532-535` for development builds.
- ASIO support is only compiled if the Steinberg ASIO SDK sits next to the repo (`../asiosdk`).
- The README still says v1.4.1.
- Smoke test: the app started, handled the missing sound card ("Audio device not found"), and ran without crashing.
- **macOS (added since the review):** `.github/workflows/macos.yml` builds Apple Silicon (arm64) and Intel (x86_64) `.dmg` files on every push to `master`. Each build is launch-tested on a machine with no Qt installed. The arm64 build uses Homebrew's `qt@5`, which Homebrew will disable on 2027-05-19; after that the arm64 job needs another source of Qt 5.15.

---

## 6. FOH checklist with the current code

1. **Use one interface for the mic and the console feed.** They then share a clock, so the measurement stays aligned. Avoid "Loop" (generator as reference) for live measurement.
2. **Plug in the interface before launching or loading a project.** Then check the M and R channel assignments.
3. **Keep the default LPF averaging.** If you use FIFO, press *reset average* after any silence on the reference.
4. **Run at 48 kHz** for SPL work, and calibrate at the rate you will use.
5. **Start the Leq when the period you care about starts** (doors or the first song): switch the meter to Leq then.
    - Don't change its source, weighting or window during the show; each of those restarts it.
    - It is not kept when the app restarts.
    - Use RMS (Slow) for moment-to-moment trends, and a class 1 meter for the official number where a legal limit is enforced.
6. **Watch for frozen meters.** A level that never moves means the input has died. Restart the app after any interface glitch, especially on Windows and Linux.
7. **Keep the delay under about 1.25 s at 48 kHz, or 0.6 s at 96 kHz.**
8. **Remote:** private network only, server off when not in use, remote generator off.
9. **Generator:**
    - Keep a muted console channel between it and the PA.
    - Check the type and level before turning it on.
    - Never change type while it is running.
    - Don't use Burst.

## 7. Suggested fixes for the fork (highest value first)

| # | Fix | Effort | Status |
|---|---|---|---|
| 1 | Leq: divide by elapsed samples until the window fills; size the tree for 7200 s; feed it from a true 1 s integrator on the measurement thread, not from the Fast meter or the renderer | small | **Done** ([PR #2](https://github.com/armio/osm/pull/2)) |
| 2 | Coherence: sum the depth-21 history directly, or keep running sums in double and reset them in `resetAverage` | small | **Done** ([PR #2](https://github.com/armio/osm/pull/2)) |
| 3 | Input health: a watchdog that flags a measurement when no samples arrive for more than 500 ms; fix ALSA `ENODEV`/error handling (don't call callbacks on failed reads); WASAPI/ASIO error propagation | medium | Open |
| 4 | `checkChannels`: don't rewrite routing when the device is missing; fix the `>`/`>=` checks | small | Open |
| 5 | Phase NaN guard for a zero reference (FIFO path) | tiny | Open |
| 6 | Generator: about 50 ms fade in/out on enable, disable, type change and gain steps; clamp gain to 0 dB or less in C++; level-match the noise types; fix Burst (zero-mean bursts); disallow 0 Hz | medium | Open |
| 7 | Remote: bind to a chosen interface; pairing token; validate enums, ranges and length fields; property allowlist; catch exceptions on the network thread | medium | Open |
| 8 | Delay: clamp the UI to the buffer capacity, or grow the buffers to 2^18 | tiny | Open |
| 9 | Weighting: normalise the gain at 1 kHz for any sample rate | tiny | Open |
| 10 | Calibration parser: accept spaces and semicolons; sort rows; skip duplicates | tiny | Open |
| 11 | Build: make the linuxdeployqt step opt-in | tiny | Open |
