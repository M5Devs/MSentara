# MSentara — project memory

Cross-platform 2D/3D animation studio (C++17 / CMake / sokol + Dear ImGui
docking + ImGuizmo + glm). Repo root `MSentara/`, GPLv3. Repo remote is
`M5Devs/MSentara`. Milestones 0–6C complete: skeleton+viewport, PMX loading +
skinning, VMD motion, morphs/append/CCD-IK, `.msentara` project format, CI,
PMX rigid-body physics (hair/cloth), VMD camera tracks + offline PNG
sequence export, a 2D cutout animation mode, **M6B: 2D bone binding + a
keyframe easing editor + onion skinning**, and **M6C: 2D sprite variants +
viewport layer picking + `.mschar2d` character presets**. **Per-milestone
detail lives in the daily logs** (e.g. `2026-11-17.md`); this index keeps only
durable, cross-cutting facts.

## Workflow rule — READ THIS FIRST

**NEVER create feature branches or open Pull Requests (PRs) — always commit
and push directly to `main` (`origin/main`) so the repo stays clean and GitHub
Actions CI triggers automatically.** Work on `main`, verify locally, then
`git commit` + `git push origin main`. Do not `git checkout -b`, do not push a
feature branch, and do not call a create-PR tool. (PRs opened with the repo's
own token also fail to trigger CI because of GitHub's recursion guard, which is
another reason to push to `main` directly.)

## Build memory limit — READ THIS FIRST

The container is OOM-killed during parallel C++ compilation. **Always build
with `-j 1`**, never unbounded. Configure Debug with `-DCMAKE_BUILD_TYPE=Debug
-DCMAKE_CXX_FLAGS=-g0 -DCMAKE_C_FLAGS=-g0` to keep compiler RSS down. Run long
builds in the background and poll the log; foreground commands are capped
~1080 s.

The toolchain does **not** persist across container resets: re-run `pip install
--user cmake ninja` and `apt-get install -y libgl1-mesa-dev libglx-dev
libx11-dev libxcursor-dev libxi-dev libxext-dev libxrandr-dev libxinerama-dev
xvfb x11-utils imagemagick`. `/workspace` persists.

**FetchContent cannot shallow-fetch the pinned sokol SHA** (it is not a branch
tip): a fresh configure dies with `fatal: unable to read tree (f5e88334…)`.
Fix: drop `GIT_SHALLOW` from the commit-pinned clones (sokol/imgui/imguizmo),
pin stb to a SHA, keep shallow/URL fetch for glm (tag) and nlohmann/json
(release zip). See `cmake/MSentaraDependencies.cmake`; do not "optimise" back.

## Layout & the one hard dependency rule

```
src/core/       scene, camera, timeline, transform, mesh, physics — NO GPU
src/platform/   sokol (window/input/gfx) wrapper + Renderer
src/ui/         Dear ImGui docking layout, theme, ImGuizmo wiring
src/formats/    PMX/VMD parsers — produce core data structures only
tests/          CTest executables for src/core (no GPU, no window)
cmake/          dependency fetching, warning flags, web shell
```

`core` must never include a sokol or ImGui header. Everything the tests touch
lives there, which is why `ctest` needs no display.

## Build / test / headless verify

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DCMAKE_CXX_FLAGS=-g0 -DCMAKE_C_FLAGS=-g0
cmake --build build -j 1
ctest --test-dir build --output-on-failure
```

Warnings are not errors but the code must stay clean under `-Wall -Wextra
-Wpedantic -Wshadow -Wconversion -Wsign-conversion -Wdouble-promotion
-Wformat=2`; third-party code is included SYSTEM so its warnings do not count.
`-Wdouble-promotion` fires on every `ImGui::Text*` varargs float (promoted to
double) — fix with an explicit `static_cast<double>(…)`, never by editing the
warning set.

Headless (no GPU) viewport verification:

```sh
Xvfb :77 -screen 0 1600x900x24 &
export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe \
       MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450
DISPLAY=:77 ./build/MSentara &     # MSENTARA_FRAME_LIMIT=<n> self-quits
DISPLAY=:77 import -window root out.png
```

The only expected stderr noise is `LINUX_X11_QUERY_SYSTEM_DPI_FAILED`.

## sokol_gfx: the two traps that cost real time

Both were **silent in Release** (validation compiled out); both made the
offscreen viewport sample an empty texture while the ImGui UI looked fine.

1. **`sg_commit()` must be called once per frame**, after the final pass.
   `sokol_imgui.h` never calls it (grep: 0 hits). Without it the 3D viewport is
   black.
2. **Render-target `sg_image_desc` images inherit
   `sg_desc.environment.defaults.sample_count`** (the swapchain MSAA count)
   when left at 0. Pipelines built at 1 then trip
   `VALIDATE_APIP_ATTACHMENT_SAMPLE_COUNT`. Set `sample_count` explicitly on
   every offscreen colour/depth image.
3. **A transient buffer may be written only once per frame.** The offline
   exporter therefore renders one frame per `frame_cb` (no loop), with no
   `sg_commit()` between the skinning write and the draw — otherwise
   `VALIDATE_WRITEBUFFERTRANSIENT_WRITE_BEFORE_BIND` /
   `VALIDATE_DRAW_WRITE_BUFFER_TRANSIENT_MISSING`. Read pixels back *inside* the
   pass (`end_pass` unbinds the framebuffer).

**Rule: reproduce any sokol problem in a Debug build first.**

## Cross-cutting gotchas

- sokol_app X11 backend needs `X11` + `Xcursor`/`Xi`/`Xext` linked explicitly.
- sokol pulls GL headers only under `SOKOL_IMPL`; a TU that needs raw GL
  (`glReadPixels` in `Renderer.cpp`) must include `<GL/gl.h>` itself.
- VMD bone keys and camera keys use **different** interpolation-block layouts:
  bone = interleaved `(control*4+channel)`, camera = six sequential
  `(x0,x1,y0,y1)` curves. Never share a reader.
- MSVC's `<direct.h>` `mkdir` takes **one** argument (it is `_mkdir`) and has no
  `S_ISDIR`; wrap directory creation in a helper rather than calling `::mkdir`
  directly, or the Windows CI job fails to compile.
- `glm::perspective` puts -1 in `m[2][3]`, not `m[3][2]`.
- ImGuizmo must be included **after** `imgui.h`.
- Inside the viewport arbitrate input with `ImGuizmo::IsOver()/IsUsing()`, NOT
  `io.WantCaptureMouse` (always true there; would disable navigation).
- `R` is ambiguous: Blender `G/R/S` Rotate wins over DCC `W/E/R` Scale;
  `Shift+R` gives Scale.
- MMD is left-handed Y-up Z-forward: mirror Z (`vec3(x,y,-z)`) for right-handed
  GL, which also flips winding to what CCW pipelines want, so indices are used
  unchanged.
- PMX rigid bodies/joints and VMD layout details are in `docs/REFERENCES.md` —
  check it before touching a parser; do not infer layout from code.
- Emscripten path builds (`em++` available at `/tmp/emsdk`); shaders must be
  ES3-compatible (`Renderer.cpp` emits a `#version 410` / `#version 300 es`
  prologue; the ES `sampler2D` precision is required).
- **2D mode reuses the 3D `Camera`** — there is no separate 2D camera type.
  `projection_matrix_2d()` is an orthographic pixel-space projection where
  `distance` is the visible half-height (the 2D zoom) and `target.xy` is the
  pan; the view matrix is identity. Nav in 2D: middle-drag pans, wheel zooms
  (no orbit). Sprite quads use pixel orientation (y down, origin top-left),
  so `ImageIO::load_texture_file_2d` must **not** flip rows.
- **`Scene2D` mirrors `Scene`**: a flat, id-addressed `std::vector` with a
  `parent` index; `world_matrix()` recurses the parent chain. Like `Scene` it
  has **no cycle guard**, so a malformed project with an in-range parent cycle
  would recurse infinitely — keep them consistent if you ever fix one.
- The 2D gizmo manipulates `Scene2D::pivot_world_matrix()` (origin at the
  layer's pivot), so translation reads as `position` and rotate/scale act
  about the pivot — not the image corner.
- Headless 2D verify: `scripts/make_test_png.py` writes a stdlib-only RGBA PNG
  (red top / blue bottom, for orientation checks); CI renders it in 2D and
  asserts the exported frame count (`--export-start/--export-end` make the
  count deterministic). Export dirs `out-*/` are gitignored.
- **2D bone binding (M6B)**: `Layer2D::bound_bone` (a bone *name*) +
  `bind_offset` (vec2, bone-local). A resolvable name **replaces** the layer's
  parent chain with the bone's posed `global`; empty/unknown falls back (not an
  error). Threaded through `Scene2D::world_matrix/pivot_*` (pointers default
  nullptr). The gizmo disables editing for a bound layer. Persisted as
  `bound_bone`/`bind_offset`, written only when bound.
- **Onion skinning (M6B)**: pure maths in `src/core/OnionSkin.*`
  (`onion_skin_window` far→near, clamped, current excluded; `onion_ghost_tint`
  past blue / future orange with distance falloff). The app draws ghosts in
  `render_scene_into_pass(true)`; the **export path passes `false`**.
- **Keyframe easing editor (M6B)**: `draw_bezier_editor()` (Editor.cpp anon ns),
  2D (selected layer channel) + 3D (selected bone X/Y/Z/Rotation via the
  non-const `ModelInstance::clip()` — guard with `find_bone` first because
  `AnimationClip::bone()` creates a track when missing).

## Milestone 6C — 2D sprite variants, layer picking, character presets (v0.7.0)

Full detail in `2026-11-17.md` (M6C). Durable facts:
- **`LayerVariant{name, image_path, size}`** on `Layer2D` + `variants`/
  `active_variant`; `active_image_path()` and **`active_size()`** (variant size
  when known, else the layer's `size`) are the single source of truth.
  Out-of-range `active_variant` falls back to index 0 everywhere.
- **`active_size()` drives rendering and picking**: `layer_model_matrix`,
  `draw`, `draw_ghost_frame`, `pick_layer` all scale the unit quad by it, so a
  variant swap resizes the quad in the same frame. Onion ghosts must sample
  `texture_for(id, ghost_layer->active_variant)`, NOT `active_texture` (which
  reads the live layer).
- **`Scene2DInstance::ensure_texture_slots()`** resizes the texture vectors to
  `scene_.size()`. A preset instantiation appends layers straight to the core
  scene (bypassing `add_group`); without this self-heal, reload/upload reads out
  of bounds (it segfaulted the preset smoke).
- **`VariantTrack` is stepped**, not interpolated (holds at the key at/before
  the frame, jumps at each key) — unlike the Bezier tracks. Project key is
  `value_int`; `interp` is never written for it.
- **`Scene2D::pick_layer(world, skeleton, pose)`** iterates `draw_order()`
  reversed (top-most first) and inverts each layer's `world_matrix`.
  `Editor::pick_layer_at` maps the click through
  `Camera::screen_to_world_2d` (screen y down, clip y up → `v = 0.5 - clip.y/2`).
- **`.mschar2d` presets**: `Char2DPreset{name, layers}` (each layer a
  `ProjectLayer2D`), header `format:"msentara-char2d"`/`version:1` (mismatch
  rejected). `collect_char2d_preset` walks the subtree (cycle-guarded);
  `instantiate_char2d_preset` remaps parents and makes names unique
  (`head`→`head.2`).
- **Project format**: a plain single-image layer emits **neither** `variants`
  nor `active_variant` (byte-identical to M6); `layer2d_tracks` gain a stepped
  `variant` array of `value_int` keys.
- **CLI**: `--variant <layer>:<name>:<path>` (repeatable), `--preset <file>`;
  env `MSENTARA_PRESET` / `MSENTARA_VARIANT`.
- **Verify**: 12/12 ctest, `test_2d` 252 checks / 0 fail (107 new), gcc+clang+
  ASan+UBSan clean, `-g0 -j 1`; headless Xvfb+llvmpipe smokes (image+variant+
  export, preset import+variant+export, 3D export).

## Real-asset stress test (Task 15) — loaders verified against real MMD files

Real PMX/VMD assets live ONLY in `/tmp/real_assets/` (gdown; never in repo).
Verified with the full Miku model (27491 verts, 211 bones, 92 rigid bodies,
16 TGA/BMP/SPA textures) and a second model (2865 verts) × two motions:
- `ShiftJis.cpp` + generated `SjisTable.hpp` decode CP932 byte-perfectly (all
  65025 (lead,trail) pairs match Python cp932; 461 real VMD names identical).
- `resolve_texture_path` handles `\`, leading `\`, `.\`, `..\`, `C:\`, `C:/`,
  `/abs`, UTF-8 — all correct. All real textures resolve + decode.
- Bone-name matching is exact-string; a motion from a different rig matches only
  the shared primary skeleton (Miku×rapappa = 87/461, covering the whole body).
  NFKC normalization adds nothing — do NOT "fix" this, it is correct.
- Loaders + physics are referential-integrity clean and fuzz-clean (800
  truncations + 4000 corruptions under ASan, no crash/OOB/UB). PMX `bone=-1`
  on a rigid body is the legal "no bone" sentinel (`Physics::build` clamps it).
- Full load→morph→IK→physics→skin loop is ASan+UBSan clean on real data.

## Real-model bug fixes (commit 7ca6015) — durable rules

- **PMX triangle winding**: PMX stores **clockwise** (DirectX) front faces. The
  MMD→GL Z-mirror (`to_right_handed`, `vec3(x,y,-z)`) flips orientation, so the
  mirrored indices are CW and `SG_CULLMODE_BACK` culls the real front (model
  looks inside-out/dark). `PmxLoader::read_surfaces` must emit `v0,v2,v1`
  (CCW). Check via signed volume of the mirrored mesh (must be positive) or by
  a single-sided model's mean luminance before/after.
- **Skinned pipeline has no blend state** → PMX transparency is done by an
  **alpha cutout** in the skinned FS (`discard` when `diffuse.a*texel.a < 0.1`).
  Materials with the PMX "no-cull" flag get `SG_CULLMODE_NONE` (double-sided).
- **Viewport image needs a V flip on GL/GLES3** (`Editor::viewport_flips_v()`):
  the offscreen framebuffer origin is bottom-left but `ImGui::Image` maps the
  rect's top-left to `uv0`. The PNG exporter is separate and already flips its
  `glReadPixels` rows (`Renderer::read_color_pixels`).
- **Hair/strand physics**: a kinematic anchor teleports each frame; without
  carrying its per-frame delta into the hanging bodies first, the joint solver
  drags the strand across the jump in one substep and PBD velocity recovery
  launches it. `Physics::propagate_anchor_motion()` runs right after
  `integrate_kinematic` in `step`.
- **CJK names**: ImGui's default atlas is Latin-only; `load_ui_fonts()`
  (`src/ui/Theme.cpp`) merges a system CJK TTF. `AddFontFromFileTTF` **asserts**
  on a missing file, so guard the path with an existence check.
- **PMX names**: the *local* (JP) name is the canonical match key — MMD/VMD
  address bones & morphs by it. `Bone`/`MorphTarget` keep `name` (local) +
  `name_en` (universal) + `display_name()` (EN if present). UI labels use
  `display_name()`; every lookup/binding/ProjectIO uses `name`. Storing the
  universal name as `name` (an old bug) silently unbound every EN≠JP track
  (real Miku: morph tracks 1/104 → 36/104 after the fix).
- **PMX IK roles**: the "target index" is the **effector** (chain end that
  moves); the bone carrying the IK flag (e.g. `右足ＩＫ`) is the **goal**
  (controller). Inverting them makes a chain fly *away* from its handle and
  curl up (twin-tails bug). Matches `saba` `MMDIkSolver`. Bone-flag word is
  little-endian: `kBoneIk=0x0020` → bytes `0x20,0x00`.
- Export frames for offline inspection: `MSentara --pmx M --export DIR
  --export-start N --export-end N`; headless via Xvfb (`DISPLAY=:77`,
  `LIBGL_ALWAYS_SOFTWARE=1`) + `import -window root`.

## GIF export + drag-and-drop/web import (commit 355f86c)

- **`gif-h` pinned by commit** (`MSENTARA_GIFH_TAG`) like sokol, not by tag —
  the repo has no usable tag history for a shallow clone. Its include dir is
  `SYSTEM PRIVATE` on `msentara_platform` so its warnings never reach `-Werror`.
- **`GifWriter` (ImageIO) is non-copyable** (`Impl*` + no copy ctor) — this is
  why `ExportSession` has a `reset()` instead of assigning a fresh writer.
  `begin()` calls `finish()` first and `finish()` no-ops when closed, so
  re-begin and unconditional destructor/reset are both safe.
- **GIF delay is centiseconds**, so 24 fps → 4 cs (~25 fps effective). Delay 0
  is clamped to 1 because most viewers substitute ~10 cs for 0.
- **`.gif` path implies GIF**: `--export out.gif` and typing a `.gif` into the
  modal's directory field both switch to GIF (`has_gif_extension`). A directory
  cannot carry that extension, so this is unambiguous.
- **Drop policy is pure and unit-tested**: `plan_drop()` in `core/DropRouter`
  returns indices + `images_become_layers` + `ignored`. Rules: project
  supersedes everything (all others ignored); first model/motion/audio wins;
  images are 2D layers only when **no** model is present, else they are the
  model's textures and count as ignored. `main.cpp` only carries the plan out.
- **Web import**: sokol `SAPP_EVENTTYPE_FILES_DROPPED` on desktop;
  `shell.html` `<input type=file>` → `msentara_upload_begin/file/end`
  (`EMSCRIPTEN_KEEPALIVE`) on web. Both stage into one fresh
  `/tmp/msentara_drop_<n>` MEMFS dir then call the same `route_dropped_paths()`
  so PMX-relative textures still resolve. `upload_end()`'s `g_web_pending > 0`
  guard prevents a double route.
- **Web link needs** `-sFETCH=1 -sFORCE_FILESYSTEM=1
  -sEXPORTED_RUNTIME_METHODS=cwrap,HEAPU8 -sEXPORTED_FUNCTIONS=_malloc,_free`.
  Without FETCH the dropped-file API is absent; without the exports the picker's
  `Module.cwrap`/`_malloc` are undefined.
- **glm headers are `INTERFACE_SYSTEM_INCLUDE_DIRECTORIES`** (set on the real
  target `glm`, NOT the alias `glm::glm` — `set_property` on an alias errors).
  glm trips `-Wsign-conversion`, which was polluting every build. The `SYSTEM`
  keyword on `target_link_libraries` needs CMake 3.25; this project supports
  3.20, so the property is used instead.
- **ASan on Xvfb reports ~108 KB "leaked" in `libGLX_mesa`** — that is the
  software GL driver, not our code; a baseline run with no export shows the
  same trace. Judge sanitizer results by whether the stack names project code.

## Windows CI is MinGW-w64, not MSVC — and Pages deploy (commits e5ad2a5, 419c737)

- **The `windows` job named "MSVC" actually compiles with MinGW-w64 GCC**
  (`C:/mingw64/bin/c++.exe`, CMake prints `GNU 14.2.0` on the `windows-2022`
  runner). Renamed to `Windows (MinGW-w64)`. Consequences: diagnostics are
  GCC-style, and a Windows-only failure can be reproduced locally by
  `apt-get install mingw-w64` + `x86_64-w64-mingw32-g++` (Debian's is also
  GCC 14, so it matches closely). Do not assume MSVC semantics when debugging
  this job; MSVC-only traps (`_mkdir`, `_USE_MATH_DEFINES`) still matter
  because the code should build under both.
- **`M_PI` is not standard C++**: absent under MinGW's default `-std=c++17`
  (no `__STRICT_ANSI__` M_PI) and hidden on MSVC without `_USE_MATH_DEFINES`.
  Use a local `constexpr double kPi = 3.14159265358979323846;` in tests.
- **`setenv()` is POSIX-only** (no declaration on Windows; `_putenv_s` is the
  equivalent). `tests/test_audio.cpp` uses a `set_env()` helper that ifdefs
  on `_WIN32`. `getenv()` is standard and needs no guard.
- **Fast Windows check without a full cross-build**: compile a single TU with
  `x86_64-w64-mingw32-g++ -std=c++17 <project warning set> -Werror -I src
  -I tests -isystem build/_deps/glm-src -isystem build/_deps/nlohmann_json-src/include -c`.
  The `-isystem` on glm is essential or glm's own `-Wsign-conversion` fires
  (that is exactly what CMake's SYSTEM marking does).
- **GitHub Pages deploy** (`deploy-pages` job): needs
  `permissions: pages: write, id-token: write`, an `environment:
  github-pages`, and a **non-cancelling** concurrency group (`cancel-in-progress:
  false`) — `deploy-pages` refuses to run otherwise. Gate with
  `if: github.ref == 'refs/heads/main'` so PRs never overwrite the live site.
- **Pages needs `index.html`**: Emscripten emits `MSentara.html`, so CI copies
  it to `index.html` in a staging dir while `MSentara.js`/`.wasm` keep their
  names (the JS locates the wasm relative to its own URL, so renaming the HTML
  is safe). Add a `.nojekyll` or Pages' Jekyll step can filter files.
  Live at https://m5devs.github.io/MSentara/.
- **Verifying CI locally**: `gh` is not installed, but
  `curl -H "Authorization: Bearer $GITHUB_TOKEN"` against
  `api.github.com/repos/M5Devs/MSentara/actions/runs[/<id>/jobs]` works, and
  job logs are fetchable at `/actions/jobs/<job_id>/logs`. `actionlint`
  (single static binary from its GitHub releases) catches workflow mistakes
  YAML parsing does not.
- **Web build locally**: emsdk installs into `/tmp/emsdk`; pin **3.1.61** to
  match CI (`./emsdk install 3.1.61 && ./emsdk activate 3.1.61 && source
  emsdk_env.sh`). `emcmake cmake ... && cmake --build build-web -j 1` links
  and emits `MSentara.html/.js/.wasm`. Note the web build is the only one that
  warns on unused `export_*` members in `Editor.cpp` — the export modal is
  desktop-only (`#if !defined(__EMSCRIPTEN__)`), so clang's
  `-Wunused-private-field` fires; harmless (no `-Werror`) and pre-existing.

## Web build was silently dead — three stacked bugs (commit e6b99ca)

The deployed Pages build never rendered. Diagnosis path worth remembering:

- **Symptom signature**: `Module.calledRun === true`, WebGL2 available, canvas
  stuck at the default 300x150, `requestAnimationFrame` count **0**, page frozen
  on "Loading MSentara…", and **zero** console output (not even sokol's own
  logs). Zero output despite a started module is the tell that `main()` never
  ran — sokol logs from `sapp_run`, which is called by `main()`.
- **Bug 1 — `_main` not exported**: `-sEXPORTED_FUNCTIONS` **replaces**
  emscripten's default export list rather than adding to it, and `_main` is only
  exported *by* that default. The project listed `_malloc,_free`, so `main()`
  was never called and wasm DCE removed the entire app: wasm was 734 KB and
  contained no `#canvas`/`webgl2` strings even though `SokolImpl.cpp.o` did.
  Adding `_main` grew it to 2.0 MB. **Always keep `_main` in EXPORTED_FUNCTIONS.**
- **Bug 2 — overlay never cleared**: `shell.html` listened for a
  `msentara-ready` event that nothing dispatched. `init_cb` now fires it via
  `EM_ASM` and also sets `window.__msentaraReady`, because the bundle is loaded
  with `async` and can reach `init_cb` *before* the listener attaches.
- **Bug 3 — all shaders failed on WebGL2**: `layout(location=N)` on **varyings**
  (vertex `out` / fragment `in`) is rejected by GLSL ES 3.00 — "invalid layout
  qualifier: only valid on program inputs and outputs". It is legal on vertex
  inputs and fragment outputs, so only strip it from varyings. Desktop
  `#version 410` accepts it either way; both old and new shaders compile+link
  against Mesa GL 4.5, so the change is a no-op on desktop.

### Verifying web rendering without devtools or a GPU

- Playwright `chromium-headless-shell` + `--use-gl=angle --use-angle=swiftshader
  --enable-unsafe-swiftshader --ignore-gpu-blocklist` renders WebGL2 in software.
- Assert on: `raf` counter (wrap `requestAnimationFrame` in an `addInitScript`),
  `canvas.width/height` (must stop being 300x150), console/pageerror arrays,
  and a PNG pixel histogram. Blank = ~42 unique colors; working = 200+ with the
  cube's `(154,64,64)` and the grid's `(76,76,31)` present.
- **`strings` on a `.wasm` is unreliable** (data section is compressed) — it
  reported 0 hits for strings that were definitely present. Check the `.o` with
  `llvm-nm`/`strings`, or `llvm-objdump --syms` on the wasm.

### Eruda (in-page console) — `cmake/web/shell.html`

- Injected dynamically (`document.createElement('script')`) with `onload`/
  `onerror` so a blocked CDN can never break the app. Pinned `eruda@3.4.3`.
- **Eruda 3.x renders into a shadow DOM.** `document.querySelector('.eruda-*')`
  finds nothing; use `window.eruda._shadowRoot.querySelector(...)`. Its entry
  button needs a **real** mouse event — a synthetic `btn.click()` does not open
  the panel, and `eruda.show()` alone also left `.eruda-dev-tools` at
  `display:none`; `page.mouse.click()` on the button's box works.

### Build-system gotcha

- `--shell-file` goes through `LINK_FLAGS`, which CMake does **not** scan for
  file dependencies, so editing `shell.html` produced "ninja: no work to do"
  and a stale `.html`. Fixed with
  `set_property(TARGET MSentara APPEND PROPERTY LINK_DEPENDS <shell>)`.
- `EM_ASM({...})` with no variadic argument warns under C++17
  (`-Wc++20-extensions`: "passing no argument for the '...' parameter"). Pass a
  dummy (`EM_ASM({...}, 0)`) to keep the zero-warning policy.

## CI: Linux (gcc) apt flakiness

`Linux (gcc)` failed twice on the same commit with exit code 100 from
`apt-get install` — "Unable to connect to azure.archive.ubuntu.com" — while
`Linux (clang)`'s identical apt call succeeded in the same run. That is hosted
runner network flakiness, not a dependency problem: **check where the log dies
before assuming a code regression** (`grep '##\[error\]'`; if the last lines are
`E: Failed to fetch`, CMake never ran). The install step now retries 3× with a
15 s pause, and the next run was green.

Also note CI runs gcc **and** clang, but the local dev box defaults to clang —
reproduce a gcc failure with `CC=gcc CXX=g++ cmake -S . -B /tmp/gccbuild -G
Ninja`. gcc 14.2 builds this tree clean with 16/16 tests.

## Qt 6 desktop frontend (Milestone 10A, `src/qt_ui/` -> `MSentaraQt`)

Second desktop frontend beside sokol/ImGui: MMD 3-zone layout (left Frame
Manipulation dock, 5-panel bottom "MMD Control Strip", viewport HUD with the
Local/Global X/Y/Z drag handles). Built via `-DMSENTARA_BUILD_QT=ON` (default,
skipped when Qt6 is missing or `MSENTARA_WEB=ON`); links core+formats+miniaudio
+Qt and compiles `platform/{ImageIO,AudioEngine}.cpp` directly (linking
`msentara_platform` would pull sokol in).
Durable traps (details in `2026-11-22.md`):
- A QPainter HUD painted inside `paintGL` survives only the first frame — use
  child QWidgets (`WA_NoSystemBackground`) refreshed by `refresh_overlays()`.
- QSS `padding` on QSpinBox/QDoubleSpinBox clips the value (use 0); step
  buttons need explicit `subcontrol-position`; `QSlider` min width is 84px.
- Local/Global handle = parent-relative `pose.delta` vs model-space pose;
  `set_bone_global` rewrites the delta so the Bone panel follows a drag.
- Window minimum ~1560x940 (left dock 264 + strip 200/175/300/360/190).
- Headless verify: Xvfb :77 + llvmpipe + `--screenshot/--export-png/
  --quit-after/--bone`; `scripts/make_synthetic_mmd.py` builds a rig + VMD.

## Qt 10B (2D mode, dope sheet, Bezier editor, exports, Qt CI)

Detail in `2026-11-22.md`. The load-bearing rules:
- `Scene2DDocument` samples 2D tracks against a captured **rest pose**, never
  the live layers (else scrubbing drifts); `reload_rest_pose()` after a preset.
- 2D = one textured quad per layer through `Camera::projection_matrix_2d`;
  `distance` is the visible half-height; textures lazy-cached per path.
- Onion ghosts mutate+restore the live layers, so **exports must disable onion
  skin** or the ghosts are baked into the GIF/PNG frames.
- `AnimationClip::find_bone/find_scalar` are const-only; `bone()/scalar()`
  create on miss — check `find_*` first.
- Headless: `--image/--preset`, `--export-gif`, `--export-sequence`; CI is
  `.github/workflows/qt.yml` (Linux apt Qt6 + Xvfb, Windows install-qt-action).
