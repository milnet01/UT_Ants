<!-- ants-spec-format: 1 -->
# UTA-0653 — record the next frame while the GPU draws this one

**Status:** accepted (2026-12-14).
**Kind:** perf.
**Source:** ROADMAP UTA-0653 (review-code-2026-12-03, RC-X01-02 of UTA-0580).

**Layman:** The game prepares each picture while the graphics card is still
drawing the last one, instead of waiting for it, so a little time is saved
every frame.

## 1. Goal

`Renderer::draw` returns once the frame is submitted, not once the GPU has
finished it. While the GPU draws frame N, the host prepares and records frame
N + 1. A frame's cost on this machine becomes the larger of the host's work and
the GPU's, not their sum. Every picture stays byte-identical to the one the
renderer draws today, and dynamic resolution and `ut-bench frame` measure the
new flow honestly.

## 2. Problem

1. **The host and the GPU take turns.** `Gpu::run` (`src/urender/Device.cpp`)
   records, submits and waits on a fence before it returns, and
   `Renderer::Impl::drawView` (`src/urender/Frame.cpp`) calls it once a
   frame. `Swapchain::acquire` (`src/urender/Present.cpp`) also waits on a
   fence of its own. So the GPU is idle while the host prepares and records,
   and the host idles while the GPU draws. Measured 2026-12-05 (UTA-0580's
   ledger row, `docs/reviews/local/ledger-render-2026-12-03.json`): the host's
   share is 0.26–0.66 ms a frame at High, 2.6–7 % of the frame. That is the
   most this item can save.
2. **Every per-frame buffer has one copy.** The host writes `frameData`,
   `lights`, `shadowFaces`, `objects`, `clusterBounds`,
   `volumeLightIndices`, `shapeInstances` and `coronas` (members of
   `Renderer::Impl`) and `MaterialSet::fireStaging_` every frame through
   `Buffer::mapped()`. It reads `clusterCounts` and the `passTimes` query pool
   back after each frame (`Renderer::Impl::readStats`). With a frame still on
   the GPU, any of these writes would change what that frame reads.
3. **Three measurements assume the wait.** `FrameStats::frameMilliseconds` is
   the wall time of `Gpu::run`: UTA-0051 § 4.4's dynamic-resolution controller
   steers on it, UTA-0129's `ut-bench frame` reports it as `milliseconds` and
   derives `host.submitAndWait` from it, and UTA-0065's `status` reply prints
   it. Without the wait it would time only the submit.
4. **Code relies on the GPU being idle when a frame starts.** The grow paths of
   `shapeInstances`, `coronas` and `overlayPixels` say so in their comments.
   A resize (`createTargets`, `writeDescriptors`) and a new bundle (`upload`)
   destroy what a frame uses. `Renderer::readback` and UTA-0286 § 4.4 say a
   frame is finished when `draw` returns.

## 3. Scope decisions (agreed with the user)

- **This is its own item, after review-code batch 7** (user, 2026-12-05), as
  a structural change.
- **A spec before the code** (user, 2026-12-14, taking the session's
  recommendation).
- Every other choice below is the session's, made in § 4 and § 8. None was
  put to the user.

## 4. Design

### 4.1 Frame slots

`Renderer::Impl` gains `FRAMES_IN_FLIGHT = 2` slots. A slot holds:

- a command buffer and a fence, signalled when its frame finishes;
- on the presenting path, an acquire semaphore;
- its own copy of every buffer in § 2 item 2, and of `overlayPixels`;
- its own range of the `passTimes` query pool;
- the descriptor sets that name any of those buffers, written by
  `writeDescriptors` once a slot.

A frame takes slot `frameIndex % FRAMES_IN_FLIGHT`. **It waits on that slot's
fence before it writes anything the slot owns**, so the host never writes a
buffer a pending frame reads. After the wait it reads the finished frame's
results (§ 4.4) and only then reuses the slot. The grow paths in § 2 item 4
grow the slot's own buffer, which that wait has freed.

`Config::framesInFlight` is 1 or 2, default 2. At 1 every frame waits for the
one before it, as today; it exists for § 4.6's A/B and as the fallback in
§ 4.4.

### 4.2 What stays single

Targets and GPU-written buffers keep one copy: `hdr`, `velocity`, `depth`,
`output`, the bloom chain, the fog images including `fogHistory`,
`shadowAtlas`, `clusterIndices`, the sky
textures and every bundle buffer. One queue runs the frames in submission
order. **Each frame's commands open with one memory barrier from every
stage and access to every stage and access**, which orders all of frame
N + 1's work after all of frame N's. It replaces a barrier per target naming
the previous frame's last use: on one queue it costs the same and cannot
miss a target. The Khronos validation layer's synchronisation check
(`VK_VALIDATION_VALIDATE_SYNC`, which the device tier sets) reports a
missed one. `fogHistory` and `shadowAtlas` keep their
frame-to-frame meaning: frame N + 1 reads what frame N wrote, as today.

`clusterCounts` is read on the host once its frame finishes, so each slot
has its own, in host-readable memory, rather than a copy.

### 4.3 Presenting

`Swapchain::acquire` signals the slot's acquire semaphore instead of waiting
on a fence. The frame's submit waits on it at the blit's transfer stage and
signals a render-finished semaphore. There is one of those per swapchain
image, since `vkQueuePresentKHR` may still hold the semaphore of an image it
has not shown. `Swapchain::present` waits on it. A swapchain rebuilt in
`draw` first waits for every slot, as `Swapchain::~Swapchain`'s
`vkDeviceWaitIdle` does today.

### 4.4 Stats, the controller and `finish`

`FrameStats` keeps the host's fields for the frame `draw` just recorded:
`renderedShadowTiles`, `unshadowedLights`, `droppedVolumeLights`, `tier`,
`renderScale`, `prepareMilliseconds`, `recordMilliseconds`. It gains
`waitMilliseconds`, the wall time `draw` spent waiting on the slot's fence.
Its GPU fields describe **the newest finished frame**: `overflowedClusters`,
`passMilliseconds`, `passesTimed`, and `frameMilliseconds`. A new
`gpuFrame` gives that frame's index.

`frameMilliseconds` becomes **the GPU's own time for that frame**: the last
`passTimes` stamp less the first, the whole of the frame's GPU work. UTA-0051
§ 10 measured that wall time around `Gpu::run` matched the GPU's timestamps
to within 0.6 ms a frame. The controller in `drawView` steers on it, as
before, once that frame finishes. **A queue with no timestamps runs one frame
in flight**, whatever `Config::framesInFlight` says, and keeps today's wall
time around submit and wait.

`Renderer::finish()` waits for every slot and reads each pending frame's
results. `Renderer::takeFinishedFrames()` returns the GPU fields of every
frame read since the last call, each with its index. It is how `ut-bench` and
the tests get every frame's GPU figures, not only the newest.

`readback`, `resize` taking effect, a new bundle's `upload` and a rebuilt
swapchain first call `finish()`. Every one-shot `Gpu::run` is in one of
those or in `create`. The sky faces are frames like any other, each taking
the next slot; they are drawn at load and not timed.

### 4.5 Frame-ordered host state

`previousViewProj`, `previousModels`, `previousFlameSeconds`, `frameIndex`,
`fogFrames`, the shadow planner's held tiles and `Image`'s tracked layouts
change at record time, in recording order, as today. Recording order is
submission order, so nothing about them changes.

### 4.6 `ut-bench frame`

`milliseconds` becomes **the interval between one `draw` returning and the
next**: what sets the frame rate when frames overlap, the host's work
included. `host` becomes `{"prepare", "record", "wait"}`, `wait` being
`waitMilliseconds`. `passes` comes from `takeFinishedFrames()`, each frame's
figures filed under the view or move that drew it. A run calls `finish()`
before its first timed frame and after its last; no timed interval spans a
`finish()`. `schema` becomes 3: `milliseconds` now holds the host's work,
so a schema-2 figure is not comparable with a schema-3 one.

`--frames-in-flight <1|2>`, default 2, sets `Config::framesInFlight`. The
measure of this item is one `cc-job` running both on the same map and
cameras, back to back.

## 5. Invariants

- **INV-1** — Two frames in flight draw what one does: a run of frames drawn at
  `framesInFlight` 2 with no `readback` between them, the camera, lights,
  fires and a mover changing every frame, ends in a frame whose
  `readback(Colour)` equals, byte for byte, the same run's at
  `framesInFlight` 1. *Test:* `tests/device/RenderFramesInFlightTest.cpp`.
  *Breaks when:* a slot buffer is shared, or a frame reads a buffer the next
  frame's host writes have already changed.
- **INV-2** — The host never writes a slot's buffers while that slot's frame is
  pending: `drawView` refuses a slot whose frame has not finished, and
  `beginSlot` finishes it first. *Test:* every device test at two in flight,
  which the refusal fails, and the validation layer, which reports resetting
  a pending slot's fence. *Breaks when:* the fence wait at the
  start of a frame is removed or moved after the first write, which INV-1
  catches only where the GPU is slow enough to lose the race.
- **INV-3** — No frame-to-frame hazard: the device tier, at `framesInFlight` 2
  and with `VK_VALIDATION_VALIDATE_SYNC=true`, reports no synchronisation
  error over INV-1's run. *Test:* `tests/device/RenderFramesInFlightTest.cpp`
  under the validation layer, which fails on any layer error (UTA-0138).
  *Breaks when:* the barrier opening each frame is removed or narrowed.
- **INV-4** — `takeFinishedFrames()` returns every frame drawn exactly once,
  in order, by `gpuFrame`, once `finish()` has run. *Test:*
  `tests/device/RenderFramesInFlightTest.cpp`. *Breaks when:* a frame's
  results are read only at a slot's reuse and the last frames before
  `finish()` are dropped.
- **INV-5** — Every drain point waits: `readback`, a resize taking effect, a
  new bundle and a rebuilt swapchain each return or proceed only with no frame
  pending. *Test:* `tests/device/RenderOffscreenTest.cpp`'s INV-4, resize and
  second-bundle cases, run at `framesInFlight` 2. *Breaks when:* `readback`
  skips `finish()` and copies a target the GPU is still writing.
- **INV-6** — The controller steers on the GPU's time: with
  `dynamicResolution` set, `frameMilliseconds` equals the newest finished
  frame's last `passTimes` stamp less its first, and `nextRenderScale` is fed
  that figure. *Test:* `tests/device/RenderTiersTest.cpp`. *Breaks when:*
  `frameMilliseconds` is left as the wall time of the submit, which drops to
  near zero and holds the scale at 1.
- **INV-7** — A queue with no timestamps runs one frame in flight. *Test:*
  `tests/device/RenderFramesInFlightTest.cpp`, with the timestamp check
  forced off through `Config::ignoreTimestamps`, a test switch this item adds
  that makes `createPassTimes` take its no-timestamp branch. *Breaks when:*
  the fallback is missed and INV-6's figure is read from a pool that does not
  exist.

## 6. Failure modes

- **A slow GPU, or a stall in a driver.** The host waits on the slot's fence;
  `waitMilliseconds` shows it. Nothing else changes.
- **A failed submit.** `Gpu::run`'s `failedAfterRecording_` rule holds per
  slot: the renderer refuses further frames, as today.
- **A lost device.** A fence wait returns `VK_ERROR_DEVICE_LOST`; `draw`
  returns it as an error, as `Gpu::run` does today.
- **Window minimised.** `draw` returns before taking a slot, as today.

## 7. Tests

INV-1, INV-3, INV-4 and INV-7 are in a new
`tests/device/RenderFramesInFlightTest.cpp`, label `device`. INV-2 is every
device test, at the default of two in flight. INV-5 re-runs `RenderOffscreenTest.cpp`'s cases at
`framesInFlight` 2. INV-6 extends `RenderTiersTest.cpp`. Each is mutated by
hand: no `scripts/mutations/` file covers `urender` frame flow.

## 8. Alternatives considered (and rejected)

- **One buffer of twice the size, with dynamic offsets.** It keeps one
  descriptor set but changes every binding to a dynamic one and every shader
  interface's binding type. Per-slot sets change `writeDescriptors` alone.
- **Three frames in flight.** It hides a host spike longer but adds a frame of
  input lag. The host's share is under a ms, so a second slot already hides
  all of it.
- **Overlap only the host's prepare, not the record.** Prepare writes the same
  mapped buffers, so it needs the slots anyway, and recording is part of the
  host's share.
- **Keep `frameMilliseconds` as wall time, measured from submit to the fence
  signalling.** The host does not see that moment without polling, and a
  poll adds its own delay.
- **Copy the targets per slot.** It doubles the largest allocations to
  remove barriers that one queue already orders.

## 9. Out of scope

- A second queue (async compute or transfer).
- UTA-0654's freeing of texture bytes after upload.
- Changing the present mode from FIFO.

## 10. What checks this

| Rule | What catches a breach |
|------|----------------------|
| INV-1, INV-3, INV-4, INV-7 | `tests/device/RenderFramesInFlightTest.cpp`, device tier, Linux only |
| INV-2 | `drawView`'s refusal, under every device test |
| INV-5 | `tests/device/RenderOffscreenTest.cpp`, device tier |
| INV-6 | `tests/device/RenderTiersTest.cpp`, device tier |
| § 4.3, the presenting path's semaphores | **nothing** in CI: no leg has a display. Checked by hand with `ut-ants --frames` under the validation layer |
| § 4.6, `ut-bench`'s schema 3 | `tests/device/BenchFrameTest.cpp` |
| The measured gain | **nothing**: one `ut-bench frame` A/B, recorded in the roadmap item |

## 11. Cross-doc impact

- `docs/specs/UTA-0051-quality-tiers.md` § 4.4: the measurement paragraph,
  and § 10's row on display pacing.
- `docs/specs/UTA-0129-benchmark-tool.md`: the frame workload's
  `milliseconds`, `host` and `schema`.
- `docs/specs/UTA-0065-unattended-map-runs.md`: `status`'s `<t>` is now
  the GPU's time.
- `docs/specs/UTA-0286-replayed-fire-textures.md` § 4.4: one staging buffer
  a slot, not one.
- `src/urender/Renderer.h`: the comments on `readback` and `FrameStats`.
- `src/urender/Present.cpp`'s header comment.
- `docs/build-and-test.md`: its `ut-bench frame` paragraph, where it says what
  a frame's time holds.
- `CHANGELOG.md`.

## 12. Cold-eyes loop log

Rows live in `../reviews/UTA-0653-frames-in-flight-loop-log.md`.

## 13. Migration / compatibility

`ut-bench frame`'s schema 3. Figures saved at schema 2 are re-measured, not
compared. Nothing on disk changes.
