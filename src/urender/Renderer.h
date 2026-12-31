// urender -- draws a baked bundle with Vulkan 1.3.
//
// docs/specs/UTA-0014-vulkan-draw-path.md.
//
// THIS IS THE ONE HEADER ANOTHER SUBSYSTEM INCLUDES, AND NO VULKAN OR glm TYPE
// MAY APPEAR IN IT -- INV-2. That is what lets a program compile against
// urender's callers without a Vulkan loader installed, and it is why
// `Config::createSurface` passes the instance and the surface as integers and
// `readback` names its target with a plain enum. tests/unit/RenderHeaderIsolationTest.cpp compiles this header in a
// target that does not link Vulkan and refuses it if the Vulkan headers arrive.
//
// THE SURFACELESS PATH IS THE PRIMARY ONE (SS 4.3). With no surface the
// renderer creates no swapchain, requests no instance or device extension and
// needs no display, which is what lets the draw path be graded on a machine
// with no graphics card.
//
// It reads a ubundle::Bundle, a Camera and optional model instances -- never uworld
// (SS 3 decision 3), never a window (SS 3 decision 4).

#pragma once

#include "core/Error.h"
#include "ubundle/Bundle.h"
#include "umodel/Model.h"
#include "urender/Overlay.h"
#include "urender/Blasts.h"
#include "urender/Shapes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace uta::urender {

/// A quality tier -- docs/specs/UTA-0051-quality-tiers.md SS 4.1.
enum class Tier : std::uint8_t { Low = 0, Medium = 1, High = 2, Ultra = 3 };

/// "low", "medium", "high" or "ultra", case-insensitive; empty otherwise.
[[nodiscard]] std::optional<Tier> tierNamed(std::string_view name) noexcept;
/// The tier's name, lower case.
[[nodiscard]] std::string_view tierName(Tier tier) noexcept;

/// UTA-0653: the most frames on the GPU at once. While the GPU draws one,
/// the host prepares and records the next.
inline constexpr std::uint32_t FRAMES_IN_FLIGHT = 2;

/// What the caller supplies.
struct Config {
    /// The instance extensions the caller's window needs -- what SDL3's
    /// SDL_Vulkan_GetInstanceExtensions returns.
    std::vector<std::string> instanceExtensions;
    /// Called once, with the renderer's own VkInstance cast to an integer,
    /// after that instance exists and before a device is chosen. Returns the
    /// caller's VkSurfaceKHR made from it, cast, or 0 to refuse. The renderer
    /// destroys the surface, before its instance; the caller's window must
    /// outlive the Renderer.
    ///
    /// SET SELECTS THE PRESENTING PATH, UNSET THE SURFACELESS ONE: no instance
    /// extension, no surface, no swapchain, and no VK_KHR_swapchain asked for.
    /// `create` refuses a Config whose instanceExtensions is empty while this
    /// is set, or non-empty while it is unset.
    std::function<std::uint64_t(std::uint64_t instance)> createSurface;
    std::uint32_t width = 0, height = 0; ///< the target's size in pixels; `resize` changes it
    bool validation = false;             ///< request the layer if installed
    /// UTA-0138: with `validation`, fail the next GPU submission once the layer
    /// has reported any error, naming the first. The device tests set it; the
    /// viewer's --validation only logs.
    bool failOnValidationError = false;
    /// Skip exposure, the tone map and UTA-0053's grade and FXAA, writing
    /// linear light to the target instead. It exists so INV-10 can compare a
    /// pixel against a literal -- SS 4.10 says why nothing else can. The water's
    /// view fog and UTA-0019's shapes then leave out their division by
    /// EXPOSURE; UTA-0215's underwater tint and wobble still apply. Set here,
    /// FXAA's images are never made, so no later frame draws FXAA.
    bool linearOutput = false;
    /// UTA-0051 SS 4.3: the tier to draw at. Unset: chosen from the device.
    std::optional<Tier> tier;
    /// UTA-0051 SS 4.4: lower the render scale to hold 60 frames a second.
    bool dynamicResolution = false;
    /// Fixes the render scale, with or without `dynamicResolution`, clamped to
    /// the tier's floor and to 1. For tests and diagnosis; unset in normal play.
    std::optional<double> fixedRenderScale;
    /// UTA-0015 SS 4.5: scales the haze's extinction and scattering. For tests
    /// and diagnosis; 1 in normal play. `create` refuses a negative or
    /// non-finite value with InvalidArgument.
    float hazeScale = 1;
    /// UTA-0177: draw a material the bake could not make in magenta, the
    /// conventional colour of something missing, instead of neutral grey. For
    /// developer views and tests; unset in normal play, where a player sees grey.
    bool showMissingMaterials = false;
    /// UTA-0292 SS 4.3: a lit surface writes its light to the emission target
    /// instead of its emission -- red the direct term, green the indirect, each
    /// a luma, as scene.frag adds them before reflectance -- and bloom is off.
    /// For ut-shot --light-terms; unset in normal play, where it compiles out.
    bool lightTerms = false;
    /// UTA-0298, UTA-0297: specular highlights' own switch. Set, they are
    /// drawn from the tier that has them (Feature::Specular); unset, at none.
    bool specular = true;
    /// UTA-0301, UTA-0297: shiny surfaces show the room they are in, from the
    /// tier that has it (Feature::RoomReflections). Nothing without `specular`.
    /// UTA-0045: also trace nearby reflections in the player's view at Ultra.
    bool roomReflections = true;
    /// UTA-0014 SS 4.11 provision 2: the opaque pass writes motion vectors. Off
    /// until a consumer reads them (UTA-0076's temporal upscaler or a TAA
    /// pass); a test turns it on to grade them. Off, the shaders skip the work
    /// and write zero.
    bool writesVelocity = false;
    /// UTA-0300, UTA-0297: the view adapts to brightness as eyes do. Off unless
    /// asked for, so tests, captures and comparisons draw at the calibrated
    /// exposure; the viewer asks. No effect on a frame drawn at a pinned light
    /// time, under linearOutput or lightTerms.
    bool eyeAdaptation = false;
    /// UTA-0352: keep each pipeline's compiler statistics, for
    /// Renderer::shaderStatistics, where the device offers
    /// VK_KHR_pipeline_executable_properties. For ut-bench; unset in normal
    /// play, which enables no extension for it.
    bool shaderStatistics = false;
    /// UTA-0722: make each pipeline that draws a map's surfaces when a frame
    /// first needs it, not all at `create`; ignored with `shaderStatistics`.
    /// The device tests set it, as a CPU driver takes seconds over them all.
    /// Unset in normal play, where making one mid-frame would stutter.
    bool pipelinesOnDemand = false;
    /// UTA-0586: let EASU take FSR 1's 16-bit path where the device offers
    /// 16-bit floats and integers. Unset, it keeps the 32-bit path and neither
    /// feature is enabled: every driver the device tier runs on offers both,
    /// so UTA-0656's test of the 32-bit path unsets it.
    bool halfPrecisionUpscale = true;
    /// UTA-0653: how many frames may be on the GPU at once, 1 or 2. At 1 each
    /// draw waits for its frame, as before UTA-0653; ut-bench's A/B sets it.
    /// `create` refuses any other value with InvalidArgument.
    std::uint32_t framesInFlight = FRAMES_IN_FLIGHT;
    /// UTA-0653 INV-7: act as a queue that keeps no timestamps. For tests.
    bool ignoreTimestamps = false;
};

/// UTA-0352: what the driver's compiler reports for one stage of one of the
/// renderer's pipelines, as the driver names it -- RADV's "VGPRs" and
/// "Subgroups per SIMD", say. `pipeline` is the renderer's own name for it.
/// Each value is the number written out exactly: a 64-bit hash would not
/// survive a double.
struct ShaderStatistics {
    std::string pipeline;
    std::string stage;
    std::vector<std::pair<std::string, std::string>> values;
};

/// The view a frame is drawn from -- UT99's own units and angle encoding, so a
/// caller holding a `Placement` or a `MoverShape` already has both fields in
/// the right form.
struct Camera {
    std::array<float, 3> location{};
    std::array<std::int32_t, 3> rotation{}; ///< pitch, yaw, roll; 65536 to a turn
    float verticalFovDegrees = 90;
    /// UTA-0285: far enough for the diagonal of UT's world, 65536 a side, as
    /// UT99 draws at any distance. Depth precision is the near plane's, so
    /// this costs none.
    float nearPlane = 1, farPlane = 131072;
    bool flashlight = false; ///< UTA-0015 SS 4.5: a spotlight from the eye
};

/// UTA-0351: the steps of a frame the GPU's clock times, in the order drawn.
/// Fires is UTA-0286's upload of the replayed fire pictures; Shadows holds
/// UTA-0333's copy of the tiles into the haze's atlas; Depth is UTA-0260's
/// pre-pass; Grass UTA-0293's blades; Flames UTA-0263's flames, UTA-0291's
/// embers, UTA-0215's water specks, UTA-0321's coronas, UTA-0019's stand-in
/// shapes and UTA-0470's blasts; Post the output stage, upscaling included.
/// Only the blit out is in none.
enum class GpuPass : std::uint8_t {
    Fires, Shadows, Clusters, Fog, Depth, Contact, Opaque, Grass, Translucent, Flames, Bloom, Post
};
inline constexpr std::size_t GPU_PASS_COUNT = 12;
/// Each step's name, lower case, indexed by GpuPass.
inline constexpr std::array<std::string_view, GPU_PASS_COUNT> GPU_PASS_NAMES{
    "fires", "shadows", "clusters", "fog", "depth", "contact", "opaque", "grass", "translucent", "flames", "bloom", "post"};
// A name left off compiles as an empty last name.
static_assert(!GPU_PASS_NAMES.back().empty(), "every GpuPass has a name");

/// What the last frame had to give up -- SS 6. Lighting and shadows degrade
/// rather than fail, and these say by how much, so the caps can be judged
/// against a real map rather than guessed.
struct FrameStats {
    std::uint32_t overflowedClusters = 0; ///< clusters that dropped lights past their cap
    std::uint32_t unshadowedLights = 0;   ///< shadowing lights the atlas could not hold
    /// Shadow tiles drawn this frame. SS 4.8 keeps a still light's tiles, so a
    /// still camera over a still level draws none after its first frame.
    std::uint32_t renderedShadowTiles = 0;
    Tier tier = Tier::Low;        ///< UTA-0051: the tier in use
    double renderScale = 1;       ///< the scale this frame was drawn at
    double exposureScale = 1;     ///< UTA-0300: what this frame multiplied the calibrated exposure by
    /// UTA-0653 SS 4.4: the GPU's own time for frame `gpuFrame`, the newest
    /// finished frame, from its first timestamp to its last -- what UTA-0051
    /// SS 4.4's controller steers on, smoothed as steeringMilliseconds. On a
    /// queue that keeps no timestamps, the wall time of this frame's submit
    /// and wait, one frame being in flight.
    double frameMilliseconds = 0;
    double steeringMilliseconds = 0; ///< what the controller was last given; 0 before any frame finished
    /// UTA-0352: the host's own steps, wall time. `prepareMilliseconds` is
    /// draw's work before the GPU is given the frame -- the bundle check, the
    /// lights, the shadow plan, the fires' advance, the buffer writes.
    /// `recordMilliseconds` is the recording of the frame's commands.
    /// UTA-0653: `waitMilliseconds` is how long draw waited for the frame
    /// that last used this frame's slot. All three are this frame's.
    double prepareMilliseconds = 0;
    double recordMilliseconds = 0;
    double waitMilliseconds = 0;
    /// UTA-0653 SS 4.4: the index of the frame frameMilliseconds,
    /// overflowedClusters and the pass times describe; the rest describe the
    /// frame just drawn. None before any frame has finished.
    std::optional<std::uint64_t> gpuFrame;
    std::uint32_t droppedVolumeLights = 0; ///< UTA-0015: glowing lights past VOLUME_LIGHT_CAPACITY
    /// UTA-0351: each step's GPU time, indexed by GpuPass, read from the GPU's
    /// own clock. A step the frame skipped takes about none. All zero, and
    /// `passesTimed` false, on a queue that keeps no timestamps.
    std::array<double, GPU_PASS_COUNT> passMilliseconds{};
    bool passesTimed = false;
};

/// UTA-0653 SS 4.4: one finished frame's GPU figures, as FrameStats holds the
/// newest's. `frame` counts every frame drawn, a sky face included.
struct FinishedFrame {
    std::uint64_t frame = 0;
    double milliseconds = 0; ///< as FrameStats::frameMilliseconds
    std::uint32_t overflowedClusters = 0;
    std::array<double, GPU_PASS_COUNT> passMilliseconds{};
    bool passesTimed = false;
};

using ModelId = std::uint32_t;

struct PartPose {
    std::uint32_t part = 0; ///< index in Model::parts
    umodel::Transform transform; ///< replaces the whole local transform
};

struct ModelInstance {
    ModelId model = 0;
    std::uint64_t instanceId = 0; ///< unique across instances and stable across frames for velocity
    /// Row-major affine matrix. For held models the origin is the eye,
    /// +X ahead, +Y right and +Z up.
    std::array<float, 12> worldFromModel{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    std::vector<PartPose> parts;
    float emissiveBrightness = 1;
    bool held = false;
    float verticalFovDegrees = 90; ///< held models only
};

class Renderer {
public:
    [[nodiscard]] static Result<Renderer> create(const Config& config);

    Renderer(Renderer&&) noexcept;
    Renderer& operator=(Renderer&&) noexcept;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    ~Renderer();

    /// Draw `bundle` from `camera`.
    [[nodiscard]] Result<void> draw(const ubundle::Bundle& bundle, const Camera& camera);

    /// UTA-0654: free `bundle`'s texture bytes, which draw has put on the GPU,
    /// and go on drawing it without uploading it again. Refused, freeing
    /// nothing, unless the last upload was of this bundle as it stands. A later
    /// change to it that needs an upload then fails, as its textures are gone.
    [[nodiscard]] Result<void> releaseTextureBytes(ubundle::Bundle& bundle);

    /// Which target `readback` copies. A plain enum, so no Vulkan type reaches
    /// this header (INV-2) and a test can name a target without holding one.
    enum class Target { Colour, Velocity, Emission };

    /// Copy the last frame's `target` into host memory, tightly packed: RGBA8
    /// for Colour, two floats per pixel for Velocity, and four for UTA-0053's
    /// Emission, the bloom's source (UTA-0263 INV-7 reads it).
    /// Velocity and Emission are refused after a frame drawn below scale 1,
    /// whose region is smaller than the target (UTA-0051 SS 4.4).
    ///
    /// **Both paths.** This read the surfaceless path's frames only until
    /// UTA-0191, and the restriction was never a limit of the hardware: the
    /// presenting path draws into the same colour target and `Swapchain::
    /// recordBlit` blits THAT into the acquired swapchain image, so the pixels
    /// are here on both paths. It calls finish() first (UTA-0653), so the
    /// frame has finished before it is copied.
    /// UTA-0191's capture folder is what needed the presented frame back.
    [[nodiscard]] Result<std::vector<std::byte>> readback(Target target = Target::Colour);

    /// The last frame's SS 6 counts. UTA-0653: its GPU figures are the newest
    /// finished frame's (FrameStats::gpuFrame).
    [[nodiscard]] FrameStats lastFrameStats() const noexcept;

    /// UTA-0653 SS 4.4: wait for every frame on the GPU and read its figures,
    /// so lastFrameStats() describes the last frame drawn.
    [[nodiscard]] Result<void> finish();

    /// UTA-0653 SS 4.4: the GPU figures of each frame read since the last
    /// call, oldest first: the newest 65536 at least, older ones dropped.
    /// finish() first for every frame drawn.
    [[nodiscard]] std::vector<FinishedFrame> takeFinishedFrames();

    /// UTA-0075's sub-pixel jitter (SS 4.11 provision 1). OFF until a pass
    /// consumes it: with no temporal resolve to average it away, a jittered
    /// frame is a frame that shimmers.
    void setJitter(bool enabled) noexcept;

    /// The next frame follows no earlier one: it shows no camera motion, and
    /// UTA-0356's fog keeps no history from before it, and UTA-0300's eye is
    /// adapted to nothing, so it draws as a single frame does. Call it where the camera jumps to an unrelated view.
    void cut() noexcept;

    /// Skip exposure, the tone map, the grade and FXAA from the next frame, as
    /// `Config::linearOutput` does from `create` (SS 4.10), with one
    /// difference: clearing it brings FXAA back only to a renderer created
    /// without `Config::linearOutput`, since only that one made FXAA's images.
    /// The water's view fog and the shapes follow it as they do the Config
    /// flag. Settable per frame
    /// because the flag is a push constant rather than a pipeline choice, so
    /// one renderer can draw a presented frame and then the same view
    /// unmapped -- which is how UTA-0191's capture folder holds both without
    /// standing a second device up. Below render scale 1 the frame still passes
    /// through FSR 1's input, clamped to 0-1 and gamma 2.0 encoded (UTA-0051
    /// SS 4.4 step 1), as `Config::linearOutput` does.
    void setLinearOutput(bool enabled) noexcept;

    /// UTA-0452: draw `text` in the top-left corner of every later PRESENTED
    /// frame, over a black box; empty draws nothing. '\n' starts a new line.
    /// Only OVERLAY_CHARACTERS (Overlay.h) have glyphs -- upper-case letters,
    /// digits, space and ". : - / %"; a lower-case letter draws as its upper
    /// case, anything else as a space. It goes on the swapchain image after
    /// the blit, so readback, a capture and the surfaceless path never see it.
    void setOverlayText(std::string text);

    /// UTA-0019 SS 4.8: a crosshair at the centre of every later PRESENTED
    /// frame, white with a black edge, drawn as the overlay text is and so
    /// never seen by readback. UTA-0021 SS 4.5: its centre `up` of the
    /// image's half-height above the centre, where a tipped view's aim is.
    void setCrosshair(bool shown, double up = 0);

    /// UTA-0020 SS 4.6: `labels` drawn with the overlay in every later frame,
    /// until set again; on the presented image only, as the text is.
    void setOverlayLabels(std::vector<OverlayLabel> labels);

    /// UTA-0019 SS 4.8: draw `shapes` in every later frame, until set again.
    /// Empty draws nothing. Flat and unlit, depth-tested against the level,
    /// on both paths, so readback sees them.
    void setShapes(std::span<const Shape> shapes);

    /// UTA-0489: upload once, independent of the level. Removal hides every use of the id.
    [[nodiscard]] Result<ModelId> addModel(const umodel::Model& model);
    void removeModel(ModelId id);
    /// Draw these instances in every later frame until set again. Empty draws none.
    void setModels(std::span<const ModelInstance> instances);

    /// UTA-0470: draw `blasts` in every later frame, until set again, each as
    /// it stands at its age; the caller ages them. The four brightest also
    /// light the level. On both paths, so readback sees them.
    void setBlasts(std::span<const Blast> blasts);

    /// The light time the last frame was drawn at, in seconds -- SS 4.9's
    /// clock, which a flickering light's phase is measured from. Zero before
    /// any frame is drawn.
    [[nodiscard]] double lightSeconds() const noexcept;

    /// UTA-0129: the device's own name for itself. A frame time with no device
    /// named cannot be compared with another.
    [[nodiscard]] std::string deviceName() const;

    /// UTA-0352: every stage of every pipeline's compiler statistics, with
    /// Config::shaderStatistics set on a device that offers them; otherwise
    /// none. RADV's register count decides how many waves a stage runs, which
    /// moved the scene step by 3 ms (UTA-0352, 2026-10-14).
    [[nodiscard]] std::vector<ShaderStatistics> shaderStatistics() const;

    /// UTA-0138: whether the Vulkan validation layer is loaded and reporting.
    /// False when it was not asked for, or asked for and not installed.
    [[nodiscard]] bool validating() const noexcept;

    /// UTA-0586: whether EASU runs FSR 1's 16-bit path -- the device offers it
    /// and Config::halfPrecisionUpscale allowed it.
    [[nodiscard]] bool halfPrecisionUpscale() const noexcept;

    /// Draw every later frame at `seconds` instead of reading the clock.
    ///
    /// Two frames of the same view are otherwise drawn at different times, so
    /// on a map carrying an LT_PULSE or LT_SUBTLE_PULSE light they disagree for
    /// a reason that has nothing to do with what is being compared. UTA-0191
    /// pins the second of its two draws to the first's time for exactly that.
    void pinLightSeconds(double seconds) noexcept;

    /// Back to the clock, from the next frame.
    void unpinLightSeconds() noexcept;

    /// Draw every later frame at `scale`, clamped as `fixedRenderScale` is,
    /// and leave dynamic resolution's controller as it stands. A fixed scale
    /// still wins, and without dynamic resolution the pin does nothing: there
    /// is no upscale pass to draw a reduced region through (UTA-0440).
    /// UTA-0191's second draw pins the first's scale with it, or the two
    /// differ in sharpness for no reason of their own (UTA-0372).
    void pinRenderScale(double scale) noexcept;

    /// Back to the controller, or to full scale, from the next frame.
    void unpinRenderScale() noexcept;

    /// The target's new size in pixels -- the window's drawable size, not its
    /// size in window units. The next `draw` rebuilds every render target at
    /// it, and `readback` is refused until that frame is drawn. A zero width or
    /// height is refused with InvalidArgument.
    [[nodiscard]] Result<void> resize(std::uint32_t width, std::uint32_t height);

private:
    struct Impl;
    explicit Renderer(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace uta::urender
