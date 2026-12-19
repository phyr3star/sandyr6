# SandyR6 v0.3 Code Walkthrough — Part 6: Scene Graph & OpenGL 3.3 Viewport

This walkthrough covers every single line of the scene-management layer and hardware-accelerated 3D CAD viewport in SandyR6 v0.3:

1. [scene.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/scene.hpp) (lines 1–137)
2. [scene.cpp](file:///home/alia/Documents/Repos/sandyr6/src/core/scene.cpp) (lines 1–444)
3. [viewport.hpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/viewport.hpp) (lines 1–181)
4. [viewport.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/viewport.cpp) (lines 1–1109)

---

## Core Graphics, Linear Algebra & OpenGL Foundations Used Here

Before tracing every line, here are the core concepts tying `Scene` and `ViewportWidget` together:

### 1. Local Space, World Space, Inverse-Ray Picking & the Normal Matrix
- **TRS Model Matrix (`M`)**: Each `SceneObject` stores its mesh in local coordinates and computes $M = T(\text{position}) \cdot R(\text{rotation\_deg}) \cdot S(\text{scale})$ via `Mat4::from_trs`.
- **Inverse-Ray Picking (Why `Scene::pick` doesn't transform mesh vertices)**: Transforming a 500,000-triangle mesh into world space on every mouse click would be slow. Instead, `Scene::pick` transforms the **single click ray** by $M^{-1}$ into the mesh's local space, runs `avx_raycast_mesh` directly on local vertex arrays, and transforms only the winning hit point back to world space via $M$.
- **Why Normals Need the Inverse-Transpose (`(M^{-1})^T`)**: Under non-uniform scale (e.g. stretching X by $2\times$), multiplying surface normal $\mathbf{n}$ by $M$ tilts it *away* from perpendicularity to the scaled tangent $\mathbf{t}$! Preserving orthogonality $(M\mathbf{t}) \cdot (N\mathbf{n}) = 0$ requires $N = (M_{3\times 3}^{-1})^T$ — the **Normal Matrix**, computed per object in `ViewportWidget::paintGL` (L714–720).

### 2. Broad-Phase vs. Narrow-Phase Ray Picking
`Scene::pick` runs a two-stage test per visible object:
1. **Broad-phase**: Transform the 8 corners of `mesh.local_bounds` into a world `AABB` and test the ray against that box (`intersect_ray`, slab method, ~12 FLOPs). Objects whose boxes are missed or farther than `best_world_t` are skipped immediately.
2. **Narrow-phase**: Transform ray to local space and run AVX 8-wide Möller–Trumbore triangle intersection (`avx_raycast_mesh`).

### 3. Snapshot-Based Undo/Redo with Memory Budgeting
Using `std::deque<Snapshot>` lets `Scene` push recent snapshots to the back (`push_back` / `pop_back` like a stack) while evicting the **oldest** snapshots from the front (`pop_front`) whenever either `kMaxUndoSteps` (32) or `MemoryBudget::undo_ceiling_bytes()` (part of the 10 GB DDR3 guard) would be exceeded. Restoring a snapshot calls `mesh.mark_dirty()`, bumping `Mesh::revision` so `ViewportWidget` automatically re-uploads changed GPU buffers.

### 4. OpenGL 3.3 Core Profile: VAOs, VBOs, Interleaved Attributes & Render State
- **VBO (Vertex Buffer Object)**: A raw GPU memory buffer holding vertex floats (`glBufferData`).
  - `GL_STATIC_DRAW`: Uploaded once when a mesh's `revision` or `flat_normals` mode changes.
  - `GL_DYNAMIC_DRAW`: Re-uploaded every frame for gizmos, selection bounding boxes, and live support overlays.
- **VAO (Vertex Array Object)**: Stores the vertex attribute format bindings (`glVertexAttribPointer` + `glEnableVertexAttribArray`) so drawing only needs `glBindVertexArray(vao)` + `glDrawArrays(...)`.
- **Interleaved Layout (`stride = 6 * sizeof(float) = 24 bytes`)**:
  - Meshes: `[x, y, z, nx, ny, nz]` — attribute `0` at offset `0`, attribute `1` at offset `3 * sizeof(float)`.
  - Lines: `[x, y, z, r, g, b]` — same 24-byte stride!
- **Key GL State Tricks**:
  - `glPolygonOffset(1.0f, 1.0f)` pushes filled polygons slightly back in the depth buffer during `WireframeOverlay` mode so overlaid black/gold triangle edges don't Z-fight with the solid faces.
  - `glDepthMask(GL_FALSE)` disables depth writes during `XRay` mode so translucent back surfaces remain visible through front surfaces.
  - `glDisable(GL_DEPTH_TEST)` draws transform gizmos and support editing overlays cleanly on top of solid geometry.
  - `QPainter` after GL drawing overlays crisp anti-aliased HUD text directly onto `QOpenGLWidget`'s framebuffer.

### 5. GLSL 3.30 Shaders & 3-Point CAD Studio Lighting
The mesh fragment shader combines:
- **Key & Fill Diffuse**: $\max(\mathbf{N}\cdot\mathbf{L}, 0)$ from two angled directional lights.
- **Hemisphere Ambient**: Interpolates cool ground bounce `(0.14, 0.16, 0.20)` to neutral sky `(0.28, 0.31, 0.36)` using `0.5 + 0.5 * N.z`.
- **Blinn-Phong Specular**: Half-vector $\mathbf{H} = \widehat{\mathbf{L}_{\text{key}} + \mathbf{V}}$, exponent `36.0` for crisp CAD plastic/resin highlights.
- **Fresnel Rim**: $(1 - \max(\mathbf{N}\cdot\mathbf{V}, 0))^3$, also amplified in gold (`uSelected == 1.0`) or cyan (`uSelected == 0.5`) to highlight primary and secondary CSG selections.
- **Overhang Detection**: When `uOverhangCos > -1.5`, any fragment with `N.z < -cos(overhang_angle_deg)` above `Z = 0.35 mm` blends 78% bright Chitubox red — the exact mathematical predicate used by `supports.cpp`!

### 6. Screen ↔ World Projection & 2D Gizmo Dragging
- **Unprojection (`screen_to_ray`)**: Converts pixel `(x, y)` to OpenGL NDC `nx ∈ [-1, 1]`, `ny ∈ [1, -1]` (Y flipped because Qt screen Y grows downward while OpenGL NDC Y grows upward). Transforms `(nx, ny, -1)` (near plane) and `(nx, ny, +1)` (far plane) by `(P * V)^{-1}` to form the world-space pick ray.
- **Gizmo Drag Projection**: Projects the 3D gizmo axis vector onto 2D screen space (`axis_2d = s1 - s0`) and takes the dot product with the 2D mouse delta (`delta · axis_2d / |axis_2d|`) so dragging any axis feels 1:1 with the cursor from every camera angle!

---

## File 1: `src/core/scene.hpp` (Lines 1–137)

### Relationships in SandyR6
- **Includes**:
  - [avx_math.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/avx_math.hpp) (`Vec3`, `Mat4`, `AABB`, `Ray`, `RaycastHit`)
  - [mesh.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/mesh.hpp) (`Mesh`)
  - [supports.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/supports.hpp) (`SupportPin`, `SupportSettings`, `SupportGenResult`)
- **Implemented by**: [scene.cpp](file:///home/alia/Documents/Repos/sandyr6/src/core/scene.cpp)
- **Used by**:
  - [viewport.hpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/viewport.hpp) & [viewport.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/viewport.cpp): holds non-owning `Scene* scene_` for rendering, AVX picking, gizmo transforms, and support pin overlays.
  - [main_window.hpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.hpp) & [main_window.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp): owns `Scene scene_` (L122), drives all file I/O, CSG, mesh repair, support editing, undo/redo, and slicing directly against `scene_`.
  - [test_core.cpp](file:///home/alia/Documents/Repos/sandyr6/tests/test_core.cpp): tests scene object lifecycle, undo/redo, AVX picking, support syncing, and sizing helpers (L184, L339, L482, L572).

### Line-by-Line Walkthrough

- **Lines 1–14**: `#pragma once`; includes `avx_math.hpp`, `mesh.hpp`, `supports.hpp`, plus `<array>`, `<cstdint>`, `<deque>`, `<memory>`, `<string>`, `<vector>`. Opens `namespace sandyr6`.
- **Lines 16–50 (`struct SceneObject`)**: Represents one 3D mesh entity in the workspace:
  - L17–19: Monotonic unique `id`, display `name`, and owned `Mesh` geometry.
  - L21–23: Local-to-world transform components: `position` (mm), Euler `rotation_deg` (degrees), and `scale`.
  - L25–27: Display `color` (RGB float `[0..1]`), `visible` flag, and `locked` flag (prevents accidental gizmo dragging — enabled automatically on generated support meshes).
  - L29–32: Resin support linkage: `is_support_mesh` distinguishes generated support meshes from print models, `support_parent_id` links a support mesh back to its owning model, and `support_pins` stores the model's editable `SupportPin` list.
  - L34–36 (`world_matrix`): Inline helper computing `Mat4::from_trs(position, rotation_deg, scale)`.
  - L38 (`world_aabb`): Computes transformed world-space bounding box.
  - L40–45 (`scale_to_size_mm`, `fit_within_mm`): Precision CAD sizing helpers for exact dimension scaling and auto-fitting onto the Halot R6 build plate.
  - L47–49 (`memory_bytes`): Reports exact heap + struct memory usage (`mesh.memory_bytes() + sizeof(SceneObject) + support_pins.capacity() * sizeof(SupportPin)`) for `MemoryBudget`.
- **Lines 52–56 (`struct ScenePickResult`)**: Return bundle for `Scene::pick`: `hit` flag, winning `object_id`, and world-space `RaycastHit hit_info` (including triangle index, world hit point, and world normal).
- **Lines 58–111 (`class Scene` public interface)**:
  - L61: Default constructor.
  - L63–66: Object CRUD: `add_object` (takes `Mesh&&` by move), `remove_object`, `duplicate_object`, `clear_all`.
  - L68–72: Lookup by `id` (`find` mutable/const) and direct vector accessors (`objects()`).
  - L74–82: Primary (`selected_id_`) and secondary (`secondary_id_`, used as Operand B in CSG Boolean operations) selection management.
  - L85 (`pick`): AVX-accelerated raycast picking with optional `ignore_support_meshes` filter (used when placing manual support tips onto the model surface without accidentally hitting existing support pillars).
  - L87–94 (Support helpers): `find_support_object_for(model_id)` locates the child `[Supports]` object; `resolve_support_target` maps either a model ID or its child support mesh ID back to the parent model; `sync_support_mesh_for` rebuilds/updates/removes the child support mesh from `model->support_pins`; `next_pin_id()` provides a scene-wide monotonic pin ID generator.
  - L96–98: Scene-wide statistics (`scene_bounds`, `total_triangles`, `total_vertices`).
  - L100–107: Memory-budgeted Undo/Redo API (`push_undo_state`, `can_undo`, `can_redo`, `undo_label`, `redo_label`, `undo`, `redo`).
  - L110 (`update_memory_accounting`): Pushes live mesh, estimated GPU VBO, and undo stack byte totals to the global `MemoryBudget` singleton.
- **Lines 112–137 (`class Scene` private implementation details)**:
  - L113–119 (`struct Snapshot`): Deep copy of `objects`, selection IDs, action `label`, and precomputed `bytes` footprint.
  - L121–123: Private helpers `capture_snapshot`, `restore_snapshot`, `trim_undo_to_budget`.
  - L125–130: Member fields: `objects_`, monotonic ID counters (`next_id_`, `next_pin_id_`), `selected_id_`, `secondary_id_`, and `color_cycle_` palette index.
  - L132–134: `std::deque<Snapshot>` for `undo_stack_` and `redo_stack_`, capped at `kMaxUndoSteps = 32`.
  - L137: Closes `namespace sandyr6`.

---

## File 2: `src/core/scene.cpp` (Lines 1–444)

### Relationships in SandyR6
- **Includes**: [scene.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/scene.hpp), [memory_budget.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/memory_budget.hpp).
- **Calls into**: `Mat4::from_trs`, `Mat4::transform_point`, `Mat4::transform_dir`, `Mat4::inverted`, `AABB::intersect_ray`, `avx_raycast_mesh`, `build_supports_mesh`, `Mesh::mark_dirty`, `MemoryBudget::instance()` (`can_allocate`, `undo_ceiling_bytes`, `set_mesh_bytes`, `set_gpu_bytes`, `set_undo_bytes`).
- **Called by**: [viewport.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/viewport.cpp), [main_window.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp), [test_core.cpp](file:///home/alia/Documents/Repos/sandyr6/tests/test_core.cpp).

### Line-by-Line Walkthrough

#### Palette & `SceneObject` Geometry Helpers (Lines 1–87)
- **Lines 1–20**: Includes `scene.hpp`, `memory_budget.hpp`, `<algorithm>`, `<cmath>`. Defines 8-color CAD object palette `kPalette` (Steel Blue, Warm Orange, Mint Emerald, Soft Violet, Brass Yellow, Cyan Teal, Coral Red, Aluminum Silver) cycled automatically as objects are added.
- **Lines 22–37 (`SceneObject::world_aabb`)**: Returns empty `AABB` if local bounds are invalid; otherwise computes `world_matrix()` and transforms all 8 corners of `mesh.local_bounds` (enumerated via bitmasks `i & 1`, `i & 2`, `i & 4`), expanding `out`. Runs in $O(1)$ regardless of mesh density.
- **Lines 39–58 (`SceneObject::scale_to_size_mm`)**:
  - L40–45: Validates axis (`0..2`), minimum target size (`>= 0.05 mm`), non-empty mesh, and non-zero current extent `cur_axis` along that axis.
  - L47–57: Computes `ratio = target_mm / cur_axis`, scales all 3 axes if `uniform` or only the chosen axis otherwise, clamping every scale factor to `[0.0001, 10000.0]` to prevent singular matrices.
- **Lines 60–87 (`SceneObject::fit_within_mm`)**:
  - L61–67: Computes usable envelope `(max_dims_mm.x - 2*margin, max_dims_mm.y - 2*margin, max_dims_mm.z - margin)` (bottom rests at `Z=0`, so Z only reserves top clearance).
  - L69–77: Computes per-axis ratios `rx, ry, rz` and takes `factor = min(rx, ry, rz)`. Only shrinks (`if (factor < 1.0f)`) so models that already fit aren't enlarged unexpectedly.
  - L78–86: Recomputes `world_aabb()` after scaling, centers XY on `(0, 0)`, and shifts Z so `min_pt.z == 0.0` (flush on build plate).

#### Scene Object Management & Selection (Lines 89–195)
- **Line 89**: Default constructor `Scene::Scene() = default;`.
- **Lines 91–105 (`Scene::add_object`)**: Optionally pushes an undo snapshot, constructs `SceneObject` with unique `next_id_++`, moves `mesh` in (zero copy), assigns next palette color, appends to `objects_`, demotes the previous primary selection to `secondary_id_` (convenient for two-object CSG!), selects the new object, and updates `MemoryBudget`.
- **Lines 107–137 (`Scene::remove_object`)**:
  - L108–111: Finds object by `id`; pushes undo state if requested.
  - L113–127 (Support Cascade Semantics): Captures `was_support` and `parent_id` before erasing.
    - If a **child support mesh** is deleted, clears `parent->support_pins` so model and viewport state stay synchronized (L117–120).
    - If a **parent model** is deleted, also erases any child support mesh whose `support_parent_id == id` so orphaned supports are never left floating in the scene (L121–127).
  - L129–136: Repairs `selected_id_` and `secondary_id_` if they pointed to a deleted object, updates memory accounting, and returns `true`.
- **Lines 139–159 (`Scene::duplicate_object`)**: Checks `MemoryBudget::can_allocate(src->memory_bytes() * 2ULL)` (accounting for both the copy and the undo snapshot!), pushes undo state, deep-copies `*src`, assigns new `id`, appends `" Copy"`, offsets `+15.0 mm` along X, picks a fresh palette color, calls `copy.mesh.mark_dirty()`, sets `secondary_id_ = id` and `selected_id_ = copy.id`, updates accounting.
- **Lines 161–168 (`Scene::clear_all`)**: Early-outs if already empty, optionally pushes `"New Scene"` undo state, clears `objects_`, resets selections, updates memory accounting.
- **Lines 170–184 (`Scene::find` mutable & const)**: Linear search over `objects_` (scenes typically hold 1–50 meshes, making contiguous vector scan cache-friendly); returns `nullptr` for `id == 0` or not found.
- **Lines 186–195 (`Scene::set_selected`)**: No-op if unchanged; preserves the previous valid selection as `secondary_id_` (so clicking Mesh A then Mesh B immediately readies CSG `A op B`), updates `selected_id_`, and clears `secondary_id_` if it collides with `selected_id_`.

#### AVX Raycast Picking (Lines 197–248)
- **Lines 197–205**: Initializes `best` and `best_world_t = +FLT_MAX`, precomputing safe reciprocal ray direction `inv_world_dir` (substituting `1e9f` when a component is near zero to avoid NaN/Inf in slab tests).
- **Lines 207–214**: Iterates objects, skipping invisible, empty, or (when requested) support meshes. Runs broad-phase `obj.world_aabb().intersect_ray(origin, inv_world_dir, best_world_t)`.
- **Lines 216–226 (World-to-Local Ray Transform)**: Inverts `w = obj.world_matrix()` (skipping singular matrices where `!ok`), transforms ray origin by `inv_w.transform_point`, transforms direction by `inv_w.transform_dir`, and re-normalizes `local_ray.dir`.
- **Lines 228–247 (Narrow-Phase AVX Raycast & World Re-projection)**:
  - L228–231: Runs `avx_raycast_mesh` on local SoA vertex/index arrays.
  - L233–245: If hit, maps `hit.point` back to world space via `w.transform_point`, projects `(world_pt - origin) · world_ray.dir` to obtain true world distance `world_t` (necessary because non-uniform scale distorts local `hit.t`!), and if `0 < world_t < best_world_t`, records `best` with world point and normalized world normal.

#### Support Mesh Syncing & Scene Metrics (Lines 250–352)
- **Lines 250–264 (`find_support_object_for` mutable & const)**: Finds the child `SceneObject` with `is_support_mesh && support_parent_id == model_id`.
- **Lines 266–282 (`resolve_support_target` mutable & const)**: If the user has either the model OR its `[Supports]` child object selected, transparently resolves to the parent model `SceneObject` so all support tools "just work".
- **Lines 284–332 (`sync_support_mesh_for`)**:
  - L287–304: Looks up `model`. If `model->support_pins` is empty, erases any existing child support object, fills `out_res` with `"Cleared supports."`, updates memory accounting, and returns `nullptr`.
  - L306–309: Compiles `model->support_pins` into `Mesh sup_mesh` via `build_supports_mesh(model->support_pins, settings, sup_mesh)`.
  - L311–319: If a child support object already exists, replaces its mesh in-place (resetting identity TRS since `sup_mesh` is already in world coordinates, and forcing `visible = true`), updates accounting, and returns it.
  - L321–331: Otherwise creates a new `[Supports] <name>` object tinted Chitubox emerald-teal `(0.26, 0.80, 0.64)` with `is_support_mesh = true`, `support_parent_id = model_id`, and `locked = true` (preventing accidental gizmo drag independent of the model).
- **Lines 334–352 (`scene_bounds`, `total_triangles`, `total_vertices`)**: Aggregates visible world AABBs and total triangle/vertex counts across all scene objects.

#### RAM-Budgeted Undo/Redo & Memory Accounting (Lines 354–444)
- **Lines 354–364 (`capture_snapshot`)**: Deep-copies `objects_`, selection IDs, and `label`, summing `o.memory_bytes()` into `s.bytes`.
- **Lines 366–372 (`restore_snapshot`)**: Copies `snap.objects` into `objects_`, calls `o.mesh.mark_dirty()` on every restored object so GPU VBOs refresh on the next `paintGL()`, restores selections, and updates memory accounting.
- **Lines 374–383 (`push_undo_state`)**: Clears `redo_stack_` (new edit invalidates forward history), captures a snapshot, and only pushes it if a single snapshot fits within `undo_ceiling_bytes()`, then trims via `trim_undo_to_budget()`.
- **Lines 385–407 (`undo` & `redo`)**: Symmetric stack swaps — saves the current state to the opposite stack with the action's label, pops the target snapshot, restores it, trims to budget, and updates accounting.
- **Lines 409–426 (`trim_undo_to_budget`)**: Enforces three invariants using `std::deque::pop_front()`:
  1. `undo_stack_.size() <= kMaxUndoSteps` (32).
  2. Total undo + redo bytes `<= undo_ceiling_bytes()` by evicting oldest undo entries first (always keeping at least 1 undo step if possible).
  3. If still over budget, evicts oldest redo entries.
- **Lines 428–444 (`update_memory_accounting`)**: Sums `mesh_b` (`o.memory_bytes()`), `gpu_b` (`o.mesh.estimated_vbo_bytes()`), and `undo_b` (both undo & redo stacks), reporting them to `MemoryBudget::instance()` (displayed live in `MainWindow`'s DDR3 RAM status bar). Closes `namespace sandyr6`.

---

## File 3: `src/ui/viewport.hpp` (Lines 1–181)

### Relationships in SandyR6
- **Includes**: [avx_math.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/avx_math.hpp), [scene.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/scene.hpp), Qt OpenGL 3.3 Core headers (`<QOpenGLFunctions_3_3_Core>`, `<QOpenGLShaderProgram>`, `<QOpenGLWidget>`), `<memory>`, `<unordered_map>`.
- **Implemented by**: [viewport.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/viewport.cpp).
- **Used by**: [main_window.hpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.hpp) (L123 `ViewportWidget* viewport_`) & [main_window.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp) (L62–73 connects all 6 Qt signals, L240–333 connects menu/toolbar actions).

### Line-by-Line Walkthrough

- **Lines 1–13**: `#pragma once`, includes core math/scene headers, Qt OpenGL 3.3 headers, `<memory>`, `<unordered_map>`. Opens `namespace sandyr6`.
- **Lines 15–45 (Viewport Mode Enums)**:
  - L15–22 (`ShadingMode`): `SolidFlat`, `SolidSmooth`, `WireframeOverlay`, `Wireframe`, `XRay`, `Normals`.
  - L24–31 (`ToolMode`): `Select`, `Move`, `Rotate`, `Scale`, `AddSupport`, `DeleteSupport`.
  - L33–40 (`CameraPreset`): `Isometric`, `Front`, `Right`, `Top`, `Back`, `Left`.
  - L42–45 (`BuildPlatePreset`): `HalotR6` (`82.62 × 130.56 × 160 mm`) and `Generic220` (`220 × 220 mm`).
- **Lines 47–84 (`class ViewportWidget` public API)**:
  - L47–48: Inherits `QOpenGLWidget` (Qt's OpenGL surface widget) and `protected QOpenGLFunctions_3_3_Core` (binds OpenGL 3.3 Core entry points directly as member functions). `Q_OBJECT` enables Qt meta-object signals/slots.
  - L51–52: Constructor taking `Scene*` + `QWidget* parent`, and virtual destructor (frees VAOs/VBOs inside `makeCurrent()`).
  - L54–76: Getters/setters for `shading_mode`, `tool_mode`, `orthographic`, `show_grid`, `build_plate`, `overhang_highlight`, and `snap_to_grid`.
  - L78–83: Camera controls (`set_camera_preset`, `frame_selected`, `frame_all`), `invalidate_gpu_caches()`, and `gl_renderer_info()` (GPU string shown in About/status UI).
- **Lines 85–91 (`signals:`)**: Qt signals notifying `MainWindow`:
  - `selection_changed()`: user clicked an object or empty space.
  - `transform_changed()`: live updates during gizmo drag (refreshes inspector spinboxes smoothly).
  - `scene_mutated()`: emitted on gizmo release (triggers heavier updates like Print Estimator recalculation).
  - `status_message(QString)`: status bar feedback.
  - `support_add_requested(object_id, hit_pos, hit_normal)` and `support_delete_requested(model_id, pin_id)`: decouples viewport picking from `MainWindow` undo/support mutations.
- **Lines 93–101 (`protected:` Qt overrides)**: OpenGL lifecycle (`initializeGL`, `resizeGL`, `paintGL`) and input handlers (`mousePressEvent`, `mouseMoveEvent`, `mouseReleaseEvent`, `wheelEvent`).
- **Lines 103–134 (`private:` GPU resource structs & helpers)**:
  - L104–110 (`MeshGpuBuffer`): Per-object `vao`, `vbo`, `vertex_count`, cached `revision`, and `flat_normals` flag so unchanged meshes are never re-uploaded.
  - L112–116 (`LineGpuBuffer`): `vao`, `vbo`, `vertex_count` for static grid and dynamic overlays.
  - L118–133: Internal shader/geometry/draw/math helper declarations (`setup_shaders`, `setup_grid_geometry`, `ensure_mesh_uploaded`, `prune_unused_gpu_buffers`, `draw_grid_and_axes`, `draw_gizmo`, `draw_support_overlay`, `draw_bbox_highlight`, `camera_eye`, `view_matrix`, `proj_matrix`, `screen_to_ray`, `hit_test_gizmo`, `world_to_screen`, `gizmo_world_length`).
- **Lines 135–181 (`private:` member state)**:
  - L135–144: `scene_` pointer and rendering/snapping flags (defaults: `SolidFlat`, `Move`, `HalotR6` build plate).
  - L146–152: Live hover preview state for `AddSupport` (`sup_hover_*`) and `DeleteSupport` (`sup_del_model_id_`, `sup_del_pin_idx_`).
  - L154–158: Spherical Z-up orbit camera (`target_`, `distance_ = 140 mm`, `yaw_deg_ = -42°`, `pitch_deg_ = 28°`).
  - L160–169: Mouse drag state machine (`DragKind`: `None`, `Orbit`, `Pan`, `Gizmo`), `last_mouse_`, hovered/active gizmo axis (`0=X, 1=Y, 2=Z`), and drag-start transform snapshots.
  - L171–178: OpenGL 3.3 Core resources (`mesh_shader_`, `line_shader_`, `grid_buf_`, `dyn_line_buf_`, `gpu_meshes_` map keyed by `SceneObject::id`, `gl_ready_`, `gl_renderer_info_`).
  - L181: Closes `namespace sandyr6`.

---

## File 4: `src/ui/viewport.cpp` (Lines 1–1109)

### Relationships in SandyR6
- **Includes**: [viewport.hpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/viewport.hpp), [memory_budget.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/memory_budget.hpp), Qt event/painter headers (`<QMouseEvent>`, `<QPainter>`, `<QWheelEvent>`).
- **Calls into**: `Scene` (`objects`, `selected`, `secondary`, `selected_id`, `secondary_id`, `set_selected`, `set_secondary`, `find`, `resolve_support_target`, `pick`, `scene_bounds`, `push_undo_state`), `find_closest_support_pin` (from `supports.hpp`), `Mat4` (`look_at`, `ortho`, `perspective`, `inverted`, `transposed`, `transform_point`), and OpenGL 3.3 Core APIs.
- **Driven by**: [main_window.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp) (sets modes/presets, handles viewport signals).

### Line-by-Line Walkthrough

#### GLSL 3.30 Core Shaders & Local Helpers (Lines 1–149)
- **Lines 1–16**: Includes `viewport.hpp`, `memory_budget.hpp`, Qt headers, STL containers/math. Defines `kDegToRad` in anonymous namespace.
- **Lines 18–36 (`kMeshVertSrc` — Mesh Vertex Shader)**:
  - L19–21: `#version 330 core`; inputs `location 0 = aPos`, `location 1 = aNormal`.
  - L23–28: Uniforms `uMVP`, `uModel`, `uNormalMat` (`mat3`); outputs `vWorldPos` and `vNormal` to fragment shader.
  - L30–35: Computes world position `wp = uModel * vec4(aPos, 1.0)`, transforms and normalizes `vNormal = normalize(uNormalMat * aNormal)`, and outputs clip-space `gl_Position = uMVP * vec4(aPos, 1.0)`.
- **Lines 38–106 (`kMeshFragSrc` — Mesh Fragment Shader)**:
  - L39–49: Inputs `vWorldPos`, `vNormal`; uniforms `uColor`, `uCamPos`, `uMode` (`0=Solid, 1=WireColor, 2=XRay, 3=Normals`), `uSelected` (`0 / 0.5 / 1.0`), `uOverhangCos`; output `FragColor`.
  - L52–55 (`uMode == 1`): Unlit solid color output for wireframe lines.
  - L57–59: Normalizes interpolated `vNormal`; checks built-in `gl_FrontFacing` and flips `N = -N` for backfaces so two-sided lighting works cleanly on open meshes.
  - L61–69 (`uMode == 3` Normal Diagnostic View): Backfaces flash bright red-orange `(0.95, 0.15, 0.12)` to immediately expose inverted triangles; front faces map `N * 0.5 + 0.5` to RGB.
  - L71–83 (3-Point CAD Studio Lighting): View vector `V`, normalized `keyDir` `(0.55, -0.45, 0.72)` and `fillDir` `(-0.65, 0.55, 0.35)`, diffuse terms `keyDiff`/`fillDiff`, Z-up hemisphere factor `hemi = 0.5 + 0.5 * N.z`, Blinn half-vector `H` with `pow(N·H, 36.0) * 0.28` specular, and Fresnel `rim = pow(1 - N·V, 3.0) * 0.16`.
  - L85–92 (Diagnostic Tints): Tints backfaces 55% reddish `(0.75, 0.22, 0.22)` so holes/flipped faces stand out even in Solid mode. If `uOverhangCos > -1.5 && N.z < uOverhangCos && vWorldPos.z > 0.35`, blends 78% Chitubox red `(0.96, 0.18, 0.14)` onto downward overhangs above the build plate.
  - L94–105: Computes hemisphere ambient + lit color; mixes golden rim glow (`uSelected > 0.75`) for primary selection or cyan rim glow (`uSelected > 0.25`) for secondary CSG operand; sets `alpha = 0.42` for X-Ray (`uMode == 2`) or `1.0` otherwise.
- **Lines 108–130 (`kLineVertSrc` & `kLineFragSrc`)**: Minimal unlit colored-line shader pair (`location 0 = aPos`, `location 1 = aColor`, uniform `uVP`) used for the build-plate grid, world axes, selection bounding boxes, gizmos, and support overlays.
- **Lines 132–137 (`push_line`)**: Appends 12 floats (`a.xyz, col.rgb, b.xyz, col.rgb`) representing one colored 3D line segment to a vertex buffer vector.
- **Lines 139–149 (`point_to_segment_dist_2d`)**: Computes exact 2D Euclidean pixel distance from mouse cursor `p` to projected segment `ab` by projecting `(p - a)` onto `ab`, clamping parameter `t ∈ [0, 1]`, and returning `hypot(p - proj)`. Closes anonymous namespace.

#### Lifecycle, Mode Setters & Camera Framing (Lines 151–259)
- **Lines 151–156 (Constructor)**: Initializes `QOpenGLWidget`, stores `scene_`, enables `setMouseTracking(true)` (needed for hover highlights on gizmos and support pins without holding a button) and `Qt::StrongFocus`.
- **Lines 158–173 (Destructor)**: If GL initialized, calls `makeCurrent()`, deletes every cached mesh VBO/VAO in `gpu_meshes_`, deletes `grid_buf_` and `dyn_line_buf_`, destroys shader programs while context is current, and calls `doneCurrent()`.
- **Lines 175–214 (Mode Setters)**:
  - `set_shading_mode` (L175–178), `set_overhang_highlight` (L192–196), `set_orthographic` (L198–201): store state and schedule `update()`.
  - `set_tool_mode` (L180–190): resets support hover state, switches cursor to `Qt::CrossCursor` for support modes or `Qt::ArrowCursor` otherwise, and repaints.
  - `set_build_plate` (L203–214): switches between `HalotR6` and `Generic220`; if GL is ready, binds context, deletes old `grid_buf_` VAO/VBO, rebuilds grid geometry, and releases context.
- **Lines 216–226 (`set_camera_preset`)**: Snaps `(yaw_deg_, pitch_deg_)` to 6 canonical CAD views (note `Top` uses `89.0°` rather than `90.0°` to avoid gimbal lock with the `+Z` up vector in `Mat4::look_at`).
- **Lines 228–259 (`frame_selected`, `frame_all`, `invalidate_gpu_caches`)**: Centers orbit `target_` on the selected object's (or entire scene's) `world_aabb()`, computes bounding radius, and sets `distance_` proportionally (`2.8 * rad` or `2.6 * rad`, clamped). `frame_selected` falls back to `frame_all` if nothing is selected; `frame_all` resets to `(0, 0, 15)` / `140 mm` on an empty scene.

#### OpenGL Initialization, Grid Geometry & VBO Cache (Lines 261–462)
- **Lines 261–293 (`initializeGL`)**:
  - L262–272: Binds GL 3.3 Core function pointers via `initializeOpenGLFunctions()`, queries `GL_RENDERER` and `GL_VERSION` into `gl_renderer_info_`.
  - L274–277: Enables depth testing (`GL_LESS`) and standard alpha blending (`GL_SRC_ALPHA`, `GL_ONE_MINUS_SRC_ALPHA`).
  - L279–280: Compiles shaders (`setup_shaders`) and uploads build-plate grid (`setup_grid_geometry`).
  - L282–292: Creates `dyn_line_buf_` VAO/VBO configured for 6-float stride `(pos, color)` (reused by bounding boxes, gizmos, and support overlays).
- **Lines 295–305 (`setup_shaders`)**: Compiles and links `mesh_shader_` and `line_shader_` via `QOpenGLShaderProgram`.
- **Lines 307–385 (`setup_grid_geometry`)**:
  - L314–351 (`HalotR6` preset): Generates 10 mm grid lines (20 mm major) over `82.62 × 130.56 mm` (`hx = 41.31`, `hy = 65.28`), draws bright blue-slate LCD border at `Z = 0`, draws the full `Z = 160 mm` build-volume wireframe cage (4 top edges + 4 vertical posts), and adds color-coded RGB world axes (`+X` red, `+Y` green, `+Z` blue 40 mm, muted negative X/Y axes).
  - L352–370 (`Generic220` preset): Generates a `220 × 220 mm` flat grid (`-110..+110` step 10 mm, 50 mm major) with RGB world axes.
  - L372–384: Uploads `verts` into `grid_buf_` with `GL_STATIC_DRAW` and configures attribute 0 (position) and attribute 1 (color).
- **Lines 387–442 (`ensure_mesh_uploaded`)**:
  - L388–391: Fast cache hit check — if `vao != 0 && revision == obj.mesh.revision && flat_normals == flat`, returns immediately with zero CPU/GPU work!
  - L393–422: Expands indexed SoA `Mesh` triangles into a contiguous `nt * 18` float interleaved array (`3 verts × 6 floats`), choosing per-face normals `(fnx, fny, fnz)` when `flat || !has_vn` or smooth vertex normals `(vnx, vny, vnz)` otherwise.
  - L424–441: Lazily creates `vao`/`vbo`, uploads interleaved data via `glBufferData(..., GL_STATIC_DRAW)`, sets 24-byte stride pointers, and records `vertex_count = nt * 3`, `revision`, and `flat_normals`.
- **Lines 444–458 (`prune_unused_gpu_buffers`)**: Collects live object IDs into an `unordered_set` and deletes GPU VBO/VAO entries from `gpu_meshes_` for any deleted or undone objects so VRAM never leaks.
- **Lines 460–462 (`resizeGL`)**: Sets `glViewport(0, 0, max(1, w), max(1, h))`.

#### Camera Matrices & Overlay Draw Routines (Lines 464–661)
- **Lines 464–488 (`camera_eye`, `view_matrix`, `proj_matrix`)**:
  - L464–473: Converts spherical `(distance_, yaw_deg_, pitch_deg_)` around `target_` into 3D Z-up Cartesian eye position.
  - L475–477: Builds Z-up right-handed `Mat4::look_at(camera_eye(), target_, {0, 0, 1})`.
  - L479–488: Builds either orthographic (`half_h = distance_ * 0.42`, wide Z clip `[-5000, 10000]`) or 42° vertical FOV perspective (`near = 0.5`, `far = 15000`) projection matrix.
- **Lines 490–499 (`draw_grid_and_axes`)**: Binds `line_shader_`, sets `uVP`, draws `grid_buf_` as `GL_LINES` at width `1.0f`.
- **Lines 501–528 (`draw_bbox_highlight`)**: Constructs the 8 corners and 12 edges of an `AABB`, uploads 24 line vertices to `dyn_line_buf_` (`GL_DYNAMIC_DRAW`), and draws them at width `1.2f` (gold for primary selection, cyan for secondary CSG operand).
- **Lines 530–532 (`gizmo_world_length`)**: Scales gizmo handle length proportionally with camera distance (`max(6.0, distance_ * 0.16)`) so handles stay a consistent screen size whether zoomed in on a miniature or zoomed out on a helmet.
- **Lines 534–595 (`draw_gizmo`)**:
  - L535–539: Hidden in `Select`, `AddSupport`, and `DeleteSupport` modes, or if nothing visible is selected.
  - L540–552: Sets axis origin `o = obj->position`, RGB axis colors highlighting hovered/active axis in bright yellow `(1.0, 0.95, 0.30)`, and orthogonal unit triples `(dirs, perpA, perpB)`.
  - L554–581: Emits axis shaft lines plus mode-specific handles:
    - `Move` (L557–563): 4-barb 3D arrowheads.
    - `Scale` (L564–568): Orthogonal cross handles at axis tips.
    - `Rotate` (L569–580): 28-segment circular rotation rings perpendicular to each axis (`r = 0.72 * len`).
  - L583–594: Disables depth test (`glDisable(GL_DEPTH_TEST)`), uploads to `dyn_line_buf_`, renders at `glLineWidth(2.4f)`, and re-enables depth test.
- **Lines 597–661 (`draw_support_overlay`)**:
  - L598–599: Active only in `AddSupport` / `DeleteSupport` modes.
  - L603–625: Iterates all `support_pins` of the active support target (`resolve_support_target`). Draws small crosshairs on every tip (cyan for manual pins, gold for auto pins); if hovering a pin in `DeleteSupport` mode, highlights its entire `tip -> neck -> knee -> base` skeleton and enlarged 3D cross in vivid red `(1.0, 0.20, 0.18)`.
  - L627–646: In `AddSupport` mode when cursor hovers a model surface, draws a live green preview: 3D contact cross, yellow surface normal vector, vertical drop line to `Z = 0`, and a 16-segment circular build-plate foot preview (`fr = 2.0 mm`) at `Z = 0.1 mm`.
  - L648–660: Draws all overlay lines depth-disabled at `glLineWidth(2.2f)`.

#### Main Frame Renderer (`paintGL`, Lines 663–824)
- **Lines 663–674**: Early-out if `!gl_ready_`; clears to dark CAD slate `(0.115, 0.128, 0.152)`; builds `view`, `proj`, `vp`, `cam`; draws grid and world axes.
- **Lines 676–701 (Mesh Pass Setup)**:
  - L677: Prunes stale GPU buffers.
  - L679–680: Selects flat normals for `SolidFlat` and `WireframeOverlay`, smooth normals for `SolidSmooth`/`XRay`/`Normals`.
  - L682–697: Binds `mesh_shader_`, fetches all 8 uniform locations, enables overhang shading whenever `overhang_highlight_` OR either manual support tool is active, computes `ovh_cos = -cos(clamp(overhang_angle_deg_, 5, 85) * kDegToRad)`, and uploads `uCamPos`.
  - L699–701: Disables depth writes (`glDepthMask(GL_FALSE)`) for `XRay`.
- **Lines 703–768 (Per-Object Mesh Draw Loop)**:
  - L704–708: Skips invisible/empty meshes; ensures GPU buffer is fresh via `ensure_mesh_uploaded`.
  - L710–720: Builds `model`, `mvp = vp * model`, and extracts the upper-left $3 \times 3$ of `model.inverted().transposed()` into column-major `float nmat[9]`!
  - L722–730: Sets `sel_flag` (`1.0` primary, `0.5` secondary, `0.0` none) and uploads matrices, selection flag, and `uOverhangCos` (passing `-2.0f` for support meshes so support pillars themselves aren't painted red as overhangs!).
  - L732–767: Renders according to `shading_mode_`:
    - `Wireframe` (L734–740): Single `GL_LINE` pass with `uMode = 1` (gold if selected).
    - `SolidFlat` / `SolidSmooth` / `XRay` / `Normals` / `WireframeOverlay` (L741–765): Selects `shader_mode` (`0`, `2`, or `3`), enables `GL_POLYGON_OFFSET_FILL` if `WireframeOverlay`, draws filled triangles (`GL_FILL`), then if `WireframeOverlay` draws a second `GL_LINE` pass in dark charcoal (or gold if selected) and restores `GL_FILL`.
- **Lines 770–785**: Restores `glDepthMask(GL_TRUE)`, releases `mesh_shader_`, draws gold/cyan selection bounding boxes, draws transform gizmo, and draws support overlays.
- **Lines 787–824 (2D `QPainter` HUD Overlay)**:
  - L788–791: Opens `QPainter p(this)` with text antialiasing and 9pt Sans font.
  - L793–812: Renders top-left dark translucent badge displaying active tool, projection (`Persp`/`Ortho`), build plate preset, and optional grid snap step.
  - L814–823: Renders bottom-left contextual control hints tailored to `AddSupport`, `DeleteSupport`, or standard CAD navigation, then calls `p.end()`.

#### Picking Math & Mouse/Wheel Interaction (Lines 826–1109)
- **Lines 826–834 (`screen_to_ray`)**: Converts Qt widget coordinates `(pos.x(), pos.y())` to NDC `(nx, ny)`, inverts `proj * view`, unprojects near `(nx, ny, -1)` and far `(nx, ny, +1)` points, and returns normalized world `Ray`.
- **Lines 836–852 (`world_to_screen`)**: Multiplies `vp * (p, 1)` manually in column-major layout (`vp.m[col*4 + row]`), guards against `|w| < 1e-6`, sets `*visible = (w > 0.0f)` (in front of camera), performs perspective divide (`x/w, y/w`), and maps NDC to Qt screen pixels.
- **Lines 854–880 (`hit_test_gizmo`)**: Projects selected unlocked object's origin `s0` and each of the 3 axis tips `s1 = origin + dirs[a] * len` to screen space, computes `point_to_segment_dist_2d(pos, s0, s1)`, and returns the closest axis within a `14.0 px` pick tolerance (or `-1`).
- **Lines 882–982 (`mousePressEvent`)**:
  - L883–900 (Camera Navigation Priority): Shift+MMB or RMB starts `Pan`; MMB or Alt+LMB starts `Orbit`.
  - L902–925 (Delete Support / Ctrl+LMB in AddSupport): Casts pick ray, runs `find_closest_support_pin(..., ray, 3.0f)` on the active support target first, then scans all models with pins; emits `support_delete_requested(model_id, pin_id)` on hit.
  - L927–936 (Manual Add Support): Picks against non-support meshes (`scene_->pick(ray, true)`) and emits `support_add_requested(object_id, hit_point, hit_normal)` (or helpful status hint on miss).
  - L938–953 (Gizmo Drag Start): Calls `hit_test_gizmo`. If an axis on an unlocked object is grabbed, pushes an undo snapshot immediately (so the entire drag is one atomic Ctrl+Z step!), records drag-start position/rotation/scale and `active_axis_`, and enters `DragKind::Gizmo`.
  - L955–980 (AVX Object Picking): Casts ray via `scene_->pick(ray)`. Shift+LMB assigns `secondary_id` (CSG Operand B); plain LMB selects primary object (reporting exact AVX triangle index in status bar) or deselects when clicking empty space. Emits `selection_changed()`.
- **Lines 984–1090 (`mouseMoveEvent`)**:
  - L987–994 (`Orbit`): Adjusts `yaw_deg_` and `pitch_deg_` by `0.42°/px`, clamping pitch to `[-89°, +89°]`.
  - L996–1007 (`Pan`): Builds camera screen-plane basis (`right`, `up`) from `forward × +Z` and shifts `target_` scaled by `distance_ * 0.0014f` so pan speed automatically adapts to zoom level.
  - L1009–1053 (`Gizmo` Drag): Projects the active 3D axis onto screen space (`axis_2d = s1 - s0`), projects mouse `delta` onto that 2D axis to accumulate signed pixel travel `drag_start_param_`, and applies it relative to the drag-start transform:
    - `Move` (L1025–1031): Converts pixels to mm (`gizmo_world_length() / max(25, axis_px)`), optionally snaps to `snap_step_mm_`, updates `obj->position`.
    - `Rotate` (L1032–1038): `0.65°/px`, optionally snaps to `5°` increments, updates the active Euler component.
    - `Scale` (L1039–1046): `max(0.05, 1 + param * 0.008)`, optionally snaps to `0.1×` increments, updates the active scale component.
    - Emits `transform_changed()` and repaints.
  - L1055–1081 (Live Support Hover Feedback): In `AddSupport`, continuously raycasts non-support meshes to update the live green drop-line preview; in `DeleteSupport`, continuously queries `find_closest_support_pin` to highlight the targeted pillar in red.
  - L1083–1089 (Gizmo Hover Feedback): Updates `hovered_axis_` and switches cursor to `Qt::SizeAllCursor` over any handle.
- **Lines 1092–1100 (`mouseReleaseEvent`)**: Emits `scene_mutated()` if a gizmo drag just finished, resets `drag_kind_` and `active_axis_`, and repaints.
- **Lines 1102–1109 (`wheelEvent`)**: Smooth exponential zoom `distance_ *= pow(0.88, angleDelta.y / 120.0)` clamped to `[8.0 mm, 6000.0 mm]`. Closes `namespace sandyr6`.


---

## v0.3r1 → v0.4 Addendum — Multi-Select, Auto Copy, Analytical Raycast & Live Support XY Sync

### `src/core/scene.hpp` & `src/core/scene.cpp`
- **Multi-Selection (`selected_ids_`)**: Added `set_selected_ids()`, `add_to_selection()`, `toggle_selected()`, `select_all()`, `invert_selection()`, `clear_selection()`, `selected_objects()`, and `selection_bounds()`, keeping `[A]` primary, `[B]` secondary (CSG), and Undo/Redo `Snapshot::selected_ids` synchronized.
- **Multi-Object Clipboard & Batch Ops**: Upgraded clipboard to `std::vector<SceneObject> clipboard_objs_`, added `remove_selected()`, `duplicate_selected()`, `paste_multi()`, and RAM-budgeted **`preview_auto_copy_layout()` / `auto_copy_selected()`** (`FillBuildPlate` with 90° Z auto-rotation check, `FixedCount`, `Grid`, cloning shifted support pins + meshes).
- **Exact World Normals in `Scene::pick()`**: Transforms local hit normals via `inv_w.transposed().transform_dir(hit.normal)` (with sign flip when `det < 0`) so non-uniformly scaled meshes return exact outward normals.
- **`Scene::translate_supports_xy()` (v0.4)**: Shifts a model's `support_pins` and translates its `[Supports]` mesh vertices via AVX 1.0 (`avx_transform_points` + `avx_compute_aabb` + `mark_dirty()`) in lockstep whenever the parent model moves in XY.

### `src/ui/viewport.hpp` & `src/ui/viewport.cpp`
- **Analytical `screen_to_ray()`**: Replaces float32 `inv(proj * view)` unprojection with exact camera-basis ray construction for perspective and orthographic views, paired with watertight `1e-5f` barycentric edge epsilon in `avx_raycast_mesh()`.
- **Live Routed Support Preview & Core Profile Compliance**: Hovering in `AddSupport` runs real `build_support_pin()` routing and renders the actual color-coded `tip → neck → knee → base` path + landing circle (`glLineWidth(1.0f)` strictly for Intel HD 3000 OpenGL 3.3 Core). Delete clicks immediately clear stale `sup_del_pin_idx_` highlights and force `update()`.
- **Multi-Select, Marquee Box & Group Gizmo**: `Ctrl+LMB` toggles multi-select, `Shift+LMB` adds `[B]`, dragging empty space draws a 2D marquee box (`DragKind::BoxSelect`), and Move/Rotate/Scale gizmos pivot around `selection_bounds().center()` — translating child `[Supports]` meshes live at 60 FPS during XY Move drags and baking via `translate_supports_xy()` on release.
- **Real GPU Cache Invalidation (v0.4)**: `ViewportWidget::invalidate_gpu_caches()` resets every cached `buf.revision = 0` before scheduling repaint.


---

## v0.7 Upgrade — Non-Destructive Scene Grouping & Outliner Reordering (`src/core/scene.*`)

In **SandyR6 v0.7**, `Scene` gained first-class non-destructive grouping and inspector ordering without altering any object's 3D world coordinates or mesh data:

- **`struct SceneGroup`** (`src/core/scene.hpp`):
  ```cpp
  struct SceneGroup {
      uint64_t id = 0;
      std::string name;
      bool visible = true;
      bool collapsed = false;
  };
  ```
- **`SceneObject::group_id`**: Each object holds a `uint64_t group_id` (`0` = ungrouped top-level item). Linked `[Supports]` meshes automatically inherit their parent object's `group_id` inside `sync_support_mesh_for()`.
- **Full Undo/Redo-Safe API** (`src/core/scene.cpp`):
  - `group_selected(name, push_undo)` — Creates a new `SceneGroup` and assigns every selected object (and any attached `[Supports]` mesh) to it.
  - `ungroup(gid, push_undo)` / `ungroup_selected(push_undo)` — Clears `group_id` back to `0` and removes the group.
  - `assign_object_to_group(obj_id, target_gid, push_undo)` — Moves a single object into another group or back to top-level (`0`), pruning empty groups automatically.
  - `rename_group(gid, new_name, push_undo)` & `set_group_visible(gid, vis, push_undo)` — Renames or toggles visibility across the group and every member object simultaneously.
  - `select_group(gid, additive)` — Selects every member object of `gid` in one call.
  - `move_object_in_order(obj_id, delta, push_undo)` & `move_group_in_order(gid, delta, push_undo)` — Swaps items/groups up (`-1`) or down (`+1`) within `objects_` / `groups_`.
  - `reorder_from_outliner(ordered_object_ids, assignments, ordered_group_ids, push_undo)` — Atomically applies a full drag-and-drop tree snapshot from Qt's `QTreeWidget` (updating group order, object order, and `group_id` memberships in one Undo step) and calls `prune_empty_groups()`.
- **Undo/Redo Snapshot Parity**: `Scene::Snapshot` now stores `std::vector<SceneGroup> groups` alongside `objects`, so every group creation, rename, drag-and-drop move, or ungroup undoes/redoes cleanly.
