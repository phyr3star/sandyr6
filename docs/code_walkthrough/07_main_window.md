# SandyR6 v0.3 Code Walkthrough — `07`: Main Window & Application Orchestration

This guide provides a complete, sequential, line-by-line technical walkthrough of the Qt6 GUI coordinator in SandyR6 v0.3:

- [`src/ui/main_window.hpp`](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.hpp) (lines 1–252)
- [`src/ui/main_window.cpp`](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp) (lines 1–2677)

Every line from line 1 to EOF in both files is accounted for below, building from C fundamentals (pointers, structs, callbacks, heap ownership, threads, and atomics) up to C++20 and Qt6's event-driven architecture.

---

## C-to-Qt6 & C++20 Mental Model Primer

If you are reading this codebase from a C background, six C++/Qt6 mechanisms govern almost every line of `MainWindow`:

1. **Qt `QObject` Parent-Child Ownership Tree (No Manual `free` for Widgets)**
   In C, every `malloc()` requires a matching `free()`. In Qt6, every `QWidget` inherits from `QObject`. When you pass `this` as a parent (`new ViewportWidget(&scene_, this)`) or add a widget to a `QLayout` attached to a parent widget (`left_lay->addWidget(prim_box)`), Qt reparents that widget onto the parent's child list. When `MainWindow` is destroyed, Qt recursively deletes every child widget, layout, `QAction`, and `QTimer`. That is why `new QPushButton(...)` inside `setup_docks()` has no corresponding `delete` and does not leak memory.
2. **`Q_OBJECT`, `CMAKE_AUTOMOC`, Signals, and Slots (Type-Safe Callbacks)**
   In C, you wire UI events with raw function pointers (`void (*on_click)(void* user_data)`). Qt replaces this with **signals** (events emitted by a widget, e.g., `QPushButton::clicked`) and **slots** (member functions or lambdas invoked in response). The `Q_OBJECT` macro instructs Qt's Meta-Object Compiler (`moc`, enabled by `set(CMAKE_AUTOMOC ON)` in [`CMakeLists.txt`](file:///home/alia/Documents/Repos/sandyr6/CMakeLists.txt#L7)) to generate metadata tables at build time so `connect(sender, &Sender::signal, receiver, &Receiver::slot)` is checked at compile time and also supports cross-thread queued delivery.
3. **C++ Lambdas as Closure Structs**
   A lambda like `[this](bool on) { viewport_->set_snap_to_grid(on, 1.0f); }` is syntactic sugar for a compiler-generated C `struct` storing the captured variables (`MainWindow* this`) plus an `operator()` method. Capturing `[&]` captures local stack variables by reference (like storing pointers to stack locals—safe only while those locals remain alive, such as inside a modal `QDialog::exec()` or before `worker.join()`).
4. **Re-entrancy Guard (`bool updating_ui_`)**
   When code programmatically calls `pos_x_->setValue(obj->position.x)`, Qt fires `QDoubleSpinBox::valueChanged`—the exact same signal fired when a user types a number. Without a guard, refreshing the UI would trigger `on_transform_spin_edited()`, which would push spurious undo snapshots and recurse. Setting `updating_ui_ = true` before programmatic updates and checking `if (updating_ui_) return;` at the top of edit slots breaks this feedback loop cleanly.
5. **Pointer Invalidation on `std::vector` Reallocation**
   `Scene` stores `SceneObject` structs inside a contiguous `std::vector<SceneObject>`. Just like C's `realloc()`, pushing a new element into a `std::vector` can move the entire buffer to a new memory address, invalidating any raw `SceneObject*` pointer held across the call. That is why `MainWindow` saves integer IDs (`uint64_t tid = target->id;`) before mutating the scene (e.g., `sync_support_mesh_for(tid, ...)`).
6. **Background `std::thread` + `std::atomic` + `QEventLoop` vs. Wayland Deadlocks**
   On Wayland (Wayfire), **all GUI operations** (painting, dialog updates, protocol dispatch) must execute strictly on the main thread. If a long OpenMP slicing loop ran on the main thread and called `QCoreApplication::processEvents()` from inside OpenMP worker threads, Qt/Wayland would crash or deadlock. Instead, `run_halot_r6_slicer()` spawns a `std::thread`, communicates progress/cancellation via lock-free `std::atomic` variables, runs a nested `QEventLoop` on the main thread with a 30 ms `QTimer` polling the atomics, and wakes the loop via `QMetaObject::invokeMethod(&loop, "quit", Qt::QueuedConnection)` when the worker finishes.

---

# Part 1: [`src/ui/main_window.hpp`](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.hpp) (Lines 1–252)

## Relationships in SandyR6 (`main_window.hpp`)

- **Who includes / calls it:**
  - [`src/main.cpp`](file:///home/alia/Documents/Repos/sandyr6/src/main.cpp#L2) instantiates `sandyr6::MainWindow win;`, calls `win.show();`, and optionally calls `win.open_model_path(arg_path, true)` when an `.stl` or `.obj` path is passed on the command line or via desktop file association.
  - [`src/ui/main_window.cpp`](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp#L1) defines every method declared here.
  - Qt's `moc` parses `main_window.hpp` because of `Q_OBJECT` (line 24) and compiles generated meta-object code into the `sandyr6` executable.
- **What it depends on (direct includes):**
  - Core types used in signatures or by-value members: `CsgOp` (`core/csg.hpp`), `ObjImportOptions` (`core/obj_io.hpp`), `Scene` & `CpuInfo` (`core/scene.hpp`), `HalotR6SliceSettings` & `SlicedJob` (`core/slicer_cxdlpv4.hpp`), `SupportPreset` & `SupportSettings` (`core/supports.hpp`).
  - Viewport widget: `ViewportWidget` (`ui/viewport.hpp`).
  - Qt6 UI classes: `QMainWindow`, `QCheckBox`, `QComboBox`, `QDoubleSpinBox`, `QLabel`, `QListWidget`, `QProgressBar`, `QPushButton`, `QSpinBox`, `QTimer`.

## Line-by-Line Walkthrough (`main_window.hpp`)

### Lines 1–20: Include Guard & Header Dependencies
- **Line 1:** `#pragma once` — non-standard but universally supported header guard preventing multiple inclusion of this header in a single translation unit (replaces C's `#ifndef ... #define ... #endif` boilerplate).
- **Line 2:** Blank separator line.
- **Lines 3–8:** Project headers included because their types appear directly in `MainWindow`'s member variables or method signatures:
  - Line 3 (`core/csg.hpp`): provides `CsgOp` enum for `on_csg_op(CsgOp)`.
  - Line 4 (`core/obj_io.hpp`): provides `ObjImportOptions` default parameter in `open_obj_path(...)`.
  - Line 5 (`core/scene.hpp`): provides `Scene` (stored by value as `scene_`) and transitively `Vec3`, `Mat4`, `Mesh`, `CpuInfo`.
  - Line 6 (`core/slicer_cxdlpv4.hpp`): provides `HalotR6SliceSettings` and `SlicedJob` (stored by value as `last_sliced_job_`).
  - Line 7 (`core/supports.hpp`): provides `SupportPreset` and `SupportSettings`.
  - Line 8 (`ui/viewport.hpp`): provides `ViewportWidget` (the central OpenGL 3.3 Core viewport).
- **Line 9:** Blank separator line.
- **Lines 10–19:** Qt6 widget and timer headers (`<QCheckBox>`, `<QComboBox>`, `<QDoubleSpinBox>`, `<QLabel>`, `<QListWidget>`, `<QMainWindow>`, `<QProgressBar>`, `<QPushButton>`, `<QSpinBox>`, `<QTimer>`). Notice that headers only needed in `.cpp` (like `QDialog`, `QFileDialog`, `QMessageBox`, `QSlider`, `QTabWidget`) are intentionally omitted here to keep compile times fast.
- **Line 20:** Blank separator line.

### Lines 21–33: Class Declaration, Constructor, Destructor & Public API
- **Line 21:** `namespace sandyr6 {` — opens the project namespace to avoid symbol collisions with Qt or third-party C/C++ libraries.
- **Line 22:** Blank line.
- **Line 23:** `class MainWindow : public QMainWindow {` — `MainWindow` inherits Qt's top-level window framework, giving it a built-in menu bar (`menuBar()`), dockable side panels (`addDockWidget()`), toolbar (`addToolBar()`), central widget (`setCentralWidget()`), and status bar (`statusBar()`).
- **Line 24:** `Q_OBJECT` — mandatory macro for any `QObject` subclass that defines custom signals, slots, or uses `qobject_cast` / `tr()`.
- **Line 25:** Blank line.
- **Line 26:** `public:` access specifier.
- **Line 27:** `explicit MainWindow(QWidget* parent = nullptr);` — `explicit` prevents accidental implicit conversion from a `QWidget*` into a `MainWindow`. Default `nullptr` means this is a top-level window.
- **Line 28:** `~MainWindow() override = default;` — explicitly uses the compiler-generated destructor while asserting it overrides `QMainWindow`'s virtual destructor. Qt's `QObject` destructor automatically frees all child widgets.
- **Line 29:** Blank line.
- **Lines 30–32:** Public file-opening entry points callable from `main.cpp` (CLI argument / Wayfire file open) as well as internal file-menu slots:
  - Line 30: `open_stl_path(const QString& path)` — loads a Binary or ASCII `.stl` file.
  - Line 31: `open_obj_path(const QString& path, const ObjImportOptions& opts = {}, bool clear_scene = false)` — loads a Blender Wavefront `.obj` file with optional import flags and optional scene clearing.
  - Line 32: `open_model_path(const QString& path, bool clear_scene = false)` — dispatches `.obj` vs `.stl` by extension.
- **Line 33:** Blank line.

### Lines 34–107: `private slots:` — All User & Signal-Driven Event Handlers
- **Line 34:** `private slots:` — Qt `moc` visibility specifier marking member functions as invocable via Qt's signal/slot system (and still private to external callers).
- **Lines 35–46 (File Operations):**
  - Line 35: Section comment `// File operations`.
  - Lines 36–45: Slots for New Scene, Import STL/OBJ, Import OBJ with Options dialog, OBJ→STL batch converter, Export Selected STL, Export All Merged STL, Export Blender OBJ, Slice & Preview Halot R6, Quick Slice & Export Halot R6, and `.cxdlpv4` file verifier.
  - Line 46: Blank line.
- **Lines 47–55 (Chitubox-style Support Actions):**
  - Line 47: Section comment `// Chitubox-style Support actions`.
  - Lines 48–52: UI button slots for Light/Medium/Heavy presets, Z-Lift, Auto-Generate supports, Rebuild support mesh geometry, and Clear supports.
  - Lines 53–54: Slots connected to `ViewportWidget` signals when the user clicks a model in `+Support` (`on_viewport_add_support`) or clicks an existing support pin in `-Support` (`on_viewport_delete_support`). Notice `quint64` (Qt's 64-bit unsigned integer typedef) matches Qt's meta-type system cleanly.
  - Line 55: Blank line.
- **Lines 56–66 (Edit Operations):**
  - Line 56: Section comment `// Edit operations`.
  - Lines 57–65: Undo, Redo, Duplicate, Delete, Rename, Color picker, Drop to Build Plate (Z=0), Bake Transform (AVX), and Fit to Creality Halot R6 build volume.
  - Line 66: Blank line.
- **Lines 67–76 (Primitives):**
  - Line 67: Section comment `// Primitives`.
  - Lines 68–75: Seven 1-click primitive generators (Box, Cylinder, Cone, Sphere, Torus, Tube, Plate) plus the modal Parametric Primitive dialog.
  - Line 76: Blank line.
- **Lines 77–97 (Mesh Modifiers & CSG):**
  - Line 77: Section comment `// Mesh modifiers & CSG`.
  - Lines 78–96: Mirror (parameterized by axis `0/1/2`), Flip Normals, Repair & Weld, Subdivide, Taper, Twist, Bend, Laplacian Smooth, Normal Offset, v0.3 Hollow Shell, Spherize, Bulge/Pinch, Shear, Wave/Noise Displace, Radial Array, Planar Cut, Merge All Visible, CSG Boolean (`CsgOp`), and Swap CSG A↔B.
  - Line 97: Blank line.
- **Lines 98–107 (UI Sync & Periodic Monitor):**
  - Line 98: Section comment `// UI sync`.
  - Lines 99–106: Full UI refresh (`refresh_all_ui`), inspector-only refresh (`sync_inspector_from_selected`), live print time/resin estimator (`update_print_estimate`), spinbox edit handlers (`on_transform_spin_edited`, `on_size_mm_spin_edited`), outliner selection & visibility checkbox handlers (`on_outliner_selection_changed`, `on_outliner_item_changed`), and periodic CPU/GPU/RAM monitor (`update_hardware_monitor`).
  - Line 107: Blank line.

### Lines 108–121: Private Helper Methods
- **Line 108:** `private:` access specifier.
- **Lines 109–113:** One-time constructor setup helpers: `setup_dark_theme()`, `setup_menus_and_toolbar()`, `setup_docks()`, `setup_status_bar()`, `populate_starter_scene()`.
- **Line 114:** `export_mesh_dialog(...)` — shared STL save dialog used by both single-object and merged-scene exports (`const Mat4* transform` is nullable: non-null applies a world transform on export, `nullptr` writes mesh vertices as-is).
- **Lines 115–117:** `const` readers and UI writer for slicer and support settings structs (`read_slicer_settings`, `read_support_settings`, `apply_support_settings_to_ui`).
- **Lines 118–120:** Three-stage Halot R6 slicing pipeline helpers: `run_halot_r6_slicer(SlicedJob& out_job)` (threaded compute), `show_slice_preview_dialog(const SlicedJob&)` (interactive layer scrubber), and `save_sliced_job_dialog(const SlicedJob&)` (disk export).
- **Line 121:** Blank line.

### Lines 122–252: Member Variables (State & Non-Owning Widget Pointers)
Every `QWidget*` / `QAction*` / `QTimer*` pointer below is default-initialized to `nullptr` (good defensive C++ hygiene preventing wild pointers before `setup_*()` runs) and is **non-owning** because Qt's parent-child tree owns their heap lifetimes:

- **Lines 122–124:** `Scene scene_;` (owns all 3D `SceneObject`s and undo/redo history by value; declared *before* `viewport_` so it outlives `viewport_` during destruction!) and `ViewportWidget* viewport_ = nullptr;`.
- **Lines 125–130:** Left dock widgets: `outliner_list_` (`QListWidget*`) and 1-click primitive default dimensions `new_x_mm_`, `new_y_mm_`, `new_z_mm_`.
- **Lines 131–148:** Tab 1 (Transform) widgets: selected object name label, 3 position spinners (`pos_x/y/z_`), 3 Euler rotation spinners (`rot_x/y/z_`), 3 scale factor spinners (`scl_x/y/z_`), 3 absolute world bounding-box mm size spinners (`size_x/y/z_`), `uniform_scale_cb_`, `lock_cb_`, and `color_btn_`.
- **Lines 149–170:** Tab 2 (Modifiers) controls: shared `deform_axis_combo_`, Taper/Twist/Bend/Smooth(iters+lambda)/Offset/Hollow/Spherize/Bulge/Shear/Displace(amp+freq+mode)/RadialArray(count+radius), and Planar Cut (axis, position, keep-above, cap) controls.
- **Lines 171–174:** CSG primary (`csg_a_label_`) and secondary (`csg_b_label_`) display labels.
- **Lines 175–191:** Tab 4 (Halot R6 Slicer) controls: layer height, bottom layer count, bottom/normal exposure, light-off delay, bottom/normal lift height, bottom/normal lift speed, retract speed, anti-aliasing combo, auto-center XY & auto-drop Z checkboxes, summary label, and `SlicedJob last_sliced_job_;` (cached by value so the Estimate tab can compare live geometric estimates against the last exact voxelized slice).
- **Lines 192–209:** Tab 3 (Supports) controls: Z-lift, overhang angle, tip spacing, top tip diameter, top neck length, contact depth, mid shaft diameter, bottom foot diameter & height, plate-only / cross-bracing / raft / highlight-overhangs checkboxes, manual add/delete toggle buttons, and pin summary label.
- **Lines 210–222:** Tab 5 (Estimate) widgets: fit-check badge, headline time & resin cards, detailed time & resin breakdown labels, exact-slice comparison label, resin bottle usage progress bar, and resin material parameters (density, price/L, bottle mL, wash/coat loss %).
- **Lines 223–231:** Tab 6 (Diagnostics & HW) widgets: mesh diagnostics summary & watertightness badge, CPU/GPU/Wayland/RAM labels, and `ram_bar_`.
- **Lines 232–245:** Toolbar actions (`act_undo_`, `act_redo_`, and the 6 mutually exclusive viewport tool modes: Select, Move, Rotate, Scale, +Support, -Support), `shading_combo_`, and 3 permanent status bar labels (`status_tris_label_`, `status_ram_label_`, `status_avx_label_`).
- **Lines 246–250:** `hw_timer_` (1.5 s periodic telemetry timer), `updating_ui_` (re-entrancy guard initialized `false`), `cpu_info_` (cached once via CPUID at startup), and `last_dir_` (remembers the user's most recent file dialog directory across Open/Save/Export/Inspect dialogs).
- **Lines 250–252:** Closing `};` of `class MainWindow`, blank line 251, and `} // namespace sandyr6` on line 252.

---

# Part 2: [`src/ui/main_window.cpp`](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp) (Lines 1–2677)

## Relationships in SandyR6 (`main_window.cpp`)

`MainWindow` is the **Mediator / Application Controller** of SandyR6. Core geometry modules know nothing about Qt, and `ViewportWidget` knows nothing about menus, docks, dialogs, or file I/O. `MainWindow` connects them all:

```text
                       ┌──────────────────┐
                       │   src/main.cpp   │ (creates MainWindow, calls open_model_path)
                       └────────┬─────────┘
                                │
                                ▼
┌──────────────────────────────────────────────────────────────────────┐
│                       MainWindow (main_window.cpp)                   │
│  Menus • Toolbar • 2 Docks (6 Tabs) • Dialogs • Slicer Thread • QSS  │
└──┬──────────┬──────────┬──────────┬──────────┬──────────┬─────────┬──┘
   │          │          │          │          │          │         │
   ▼          ▼          ▼          ▼          ▼          ▼         ▼
Viewport   Scene     stl_io /   primitives  mesh_ops   supports  slicer_cxdlpv4
Widget   (objects,    obj_io     (7 shapes)  & csg     (auto/    (OpenMP slice,
(OpenGL   undo/redo, (load/save/             (AVX ops,  manual    RLE decode,
picking,  mem acct)   convert)               booleans)  pins)     .cxdlpv4 I/O,
gizmos)                                                           estimator)
```

Every call into `MemoryBudget::instance()` and `detect_cpu_info()` also flows through `MainWindow` to drive the hardware telemetry dashboard and RAM ceiling control.

---

## Line-by-Line Walkthrough (`main_window.cpp`)

### Lines 1–53: Includes & Anonymous Helper `make_spin`
- **Line 1:** `#include "ui/main_window.hpp"` — included first to verify the header is self-contained.
- **Lines 2–8:** Blank line 2, followed by core implementation headers needed by slots: `core/csg.hpp` (line 3), `core/memory_budget.hpp` (line 4), `core/mesh_ops.hpp` (line 5), `core/primitives.hpp` (line 6), `core/stl_io.hpp` (line 7), blank line 8.
- **Lines 9–37:** Qt6 GUI and Core headers: `QActionGroup`, `QApplication`, `QColorDialog`, `QDateTime`, `QDialog`, `QDialogButtonBox`, `QDockWidget`, `QEventLoop`, `QFileDialog`, `QFileInfo`, `QFormLayout`, `QGridLayout`, `QGroupBox`, `QGuiApplication`, `QHBoxLayout`, `QImage`, `QInputDialog`, `QMenuBar`, `QMessageBox`, `QMetaObject`, `QPixmap`, `QProgressDialog`, `QScrollArea`, `QSlider`, `QStatusBar`, `QTabWidget`, `QToolBar`, `QVBoxLayout`, blank line 37.
- **Lines 38–40:** `<atomic>` and `<thread>` (C++ standard concurrency headers used exclusively by `run_halot_r6_slicer()`), blank line 40.
- **Line 41–42:** Opens `namespace sandyr6 {`.
- **Lines 43–53:** Anonymous `namespace { ... }` (the C++ equivalent of C's `static` file-local linkage) defining `make_spin(min_v, max_v, step, decimals, suffix)`:
  - Allocates a `QDoubleSpinBox`, sets range, single-step increment, decimal precision, and optional unit suffix (e.g., `" mm"`, `" s"`).
  - **Line 50:** `sp->setKeyboardTracking(false);` — crucial UX detail! Without this, typing `"25"` fires `valueChanged(2)` and then `valueChanged(25)`, triggering two undo snapshots and two expensive mesh/print recalculations mid-keystroke. With keyboard tracking disabled, `valueChanged` fires only on Enter, focus loss, or arrow/wheel step.

### Lines 55–87: `MainWindow::MainWindow(QWidget* parent)`
- **Lines 55–57:** Constructor initializer list invokes `QMainWindow(parent)` and runs `detect_cpu_info()` once to populate `cpu_info_` (CPUID brand string, logical core count, AVX 1.0 / SSE4.2 flags).
- **Lines 58–60:** Sets window title (`"SandyR6 v0.3 — ..."`), default geometry (`1380 × 860`), and applies the dark CAD QSS stylesheet via `setup_dark_theme()`.
- **Lines 62–63:** Instantiates `viewport_ = new ViewportWidget(&scene_, this);` (passing a non-owning pointer to `scene_` and `this` as Qt parent) and installs it as the central widget.
- **Lines 65–75:** Connects all 6 signals emitted by `ViewportWidget`:
  - Line 65: `selection_changed` → `refresh_all_ui` (full outliner, CSG A/B, inspector, diagnostics, and print estimate refresh).
  - Lines 66–69: `transform_changed` → lightweight lambda calling only `sync_inspector_from_selected()` and `update_print_estimate()` (avoids rebuilding the entire `QListWidget` outliner at 60 FPS during gizmo dragging!).
  - Line 70: `scene_mutated` → `refresh_all_ui` (e.g., when viewport finishes a gizmo undo push).
  - Lines 71–72: `support_add_requested` and `support_delete_requested` → `on_viewport_add_support` / `on_viewport_delete_support`.
  - Lines 73–75: `status_message` → displays transient messages in `statusBar()` for 5000 ms.
- **Lines 77–81:** Builds menus/toolbar (`setup_menus_and_toolbar`), left & right dock panels (`setup_docks`), status bar (`setup_status_bar`), initial demo objects (`populate_starter_scene`), and syncs all widgets (`refresh_all_ui`).
- **Lines 83–87:** Creates `hw_timer_ = new QTimer(this)`, connects `timeout` to `update_hardware_monitor()`, starts it at 1500 ms intervals, and schedules a `QTimer::singleShot(250, ...)` so OpenGL's renderer string (initialized during first paint) appears promptly after window creation instead of waiting 1.5 seconds.

### Lines 89–180: `setup_dark_theme()`
- **Lines 89–180:** Calls `setStyleSheet(R"(...)")` with a C++11 raw string literal (`R"( ... )"` avoids escaping quotes or newlines). Defines a cohesive dark slate palette (`#1c2026` background, `#dde3ec` foreground, `#2f5d8c` selection accent, `#8fb8e6` groupbox titles, `#3b82c4` progress bar fill) across:
  - Lines 91–95: `QMainWindow, QWidget` base background, text color, and 12 px font.
  - Lines 96–106: `QMenuBar` and `QMenu` dark surfaces and hover highlight.
  - Lines 107–112: `QToolBar` border, spacing, padding.
  - Lines 113–118: `QDockWidget::title` header bar styling.
  - Lines 119–131: `QGroupBox` and `::title` inset blue headers.
  - Lines 132–144: `QPushButton` normal, `:hover`, and `:pressed` states.
  - Lines 145–153: `QDoubleSpinBox`, `QSpinBox`, `QComboBox`, `QListWidget`, and selected item highlight.
  - Lines 154–165: `QTabWidget::pane`, `QTabBar::tab`, and `:selected` tab highlight.
  - Lines 166–178: `QProgressBar` (and `::chunk`) and `QStatusBar`.
  - Lines 179–180: Closes raw string and function.

### Lines 182–334: `setup_menus_and_toolbar()`
- **Lines 183–198 (File Menu):** Creates `&File` (`Alt+F` mnemonic via `&`) with actions:
  - `New Scene` (`Ctrl+N`), `Import STL / OBJ...` (`Ctrl+I`), `Import Blender OBJ (Options)...` (`Ctrl+O`), `Convert OBJ to STL...`, separator,
  - `Export Selected STL...` (`Ctrl+E`), `Export All Merged STL...` (`Ctrl+Shift+E`), `Export Blender OBJ...`, separator,
  - `Slice for Halot R6 (.cxdlpv4)...` (`Ctrl+L`), `Inspect .cxdlpv4 File...`, separator, `Quit` (`Ctrl+Q` connected directly to `QWidget::close`).
  - Note: `act_new`, `act_import`, `act_export_sel`, and `act_slice_r6` are stored in local pointers so the exact same `QAction` objects can be reused on the main toolbar (lines 271–274)—a core Qt pattern where one `QAction` synchronizes shortcut, enabled state, and text across both menu and toolbar.
- **Lines 199–210 (Edit Menu):** Creates `&Edit` with `act_undo_` (`Ctrl+Z`), `act_redo_` (`Ctrl+Shift+Z`), Duplicate (`Shift+D`), Delete (`Del`), Rename (`F2`), Drop to Build Plate (`Z=0`), and Apply / Bake Transform (AVX).
- **Lines 211–222 (Add Menu):** Creates `&Add` with all 7 primitives plus `Parametric Primitive...` (`Shift+A`, mirroring Blender's muscle memory).
- **Lines 223–237 (Mesh Menu):** Creates `&Mesh` with Mirror X/Y/Z (lambdas binding axis `0`, `1`, `2`), Subdivide, Flip Normals, Repair & Weld, Merge All Visible, and Boolean Union / Subtract / Intersect (lambdas binding `CsgOp`).
- **Lines 238–267 (View Menu):**
  - Lines 240–246: Frame Selected (`F`), Frame All (`A`), camera presets Isometric (`0`), Front (`1`), Right (`3`), Top (`7`)—Blender numpad-style shortcuts.
  - Lines 247–254: Checkable toggles for `Orthographic Projection` (`5`) and `Show Build Plate Grid` (default checked), wired directly to `ViewportWidget` slots.
  - Lines 256–266: `QActionGroup* plate_grp` enforces radio-button mutual exclusion between `Build Plate: Creality Halot R6 (82.62x130.56 mm)` (default checked) and `Build Plate: Generic 220x220 mm`.
- **Lines 268–334 (Main Toolbar):**
  - Lines 269–278: Non-movable toolbar `"Tools"` reusing `act_new`, `act_import`, `act_export_sel`, `act_slice_r6`, `act_undo_`, and `act_redo_`.
  - Lines 280–317: Exclusive `QActionGroup* tool_grp` for the 6 interactive viewport modes: Select (`Q`), Move (`G`, default checked), Rotate (`R`), Scale (`S`), `+Support` (`P`), and `-Support`.
    - Lines 306–310: Helper lambda `sync_sup_btns` updates `viewport_->set_tool_mode(m)` AND keeps the Supports tab's checkable `sup_manual_add_btn_` / `sup_manual_del_btn_` buttons visually synchronized with the toolbar (null-checked because `setup_docks()` runs right after `setup_menus_and_toolbar()`!).
    - Lines 311–316: Connects each tool action's `triggered` signal to `sync_sup_btns`.
  - Lines 318–321: Checkable `Snap 1mm` action wired to `viewport_->set_snap_to_grid(on, 1.0f)`.
  - Lines 323–330: `" Shading: "` label + `shading_combo_` with 6 items whose indices 0–5 map 1:1 to `enum class ShadingMode`. Uses `QOverload<int>::of(&QComboBox::currentIndexChanged)` to disambiguate Qt's overloaded signal signatures.
  - Lines 332–334: Final separator and `Frame All` button wired to `ViewportWidget::frame_all`.

### Lines 336–403: `setup_docks()` — Left Dock ("Scene & Primitives")
- **Lines 336–343:** Creates `left_dock` (allowed on left or right), container `left_w`, and `QVBoxLayout` with 6 px margins.
- **Lines 344–360:** `"Add Primitives (mm)"` group box with a 2×3 `QGridLayout` (`nsz_grid`) holding X/Y/Z column headers and `new_x_mm_`, `new_y_mm_`, `new_z_mm_` spinners (range `0.5..2000.0 mm`, default `30.0 mm`).
- **Lines 362–378:** 4×2 button grid (`prim_grid`) populated using a C++20 generic lambda `add_pbtn` (`auto slot` accepts any member-function pointer type) for Box, Cylinder, Cone, Sphere, Torus, Tube, Plate, and `Custom...`.
- **Lines 380–402:** `"Scene Outliner"` group box containing `outliner_list_` (connected to `on_outliner_selection_changed` and `on_outliner_item_changed`), plus a horizontal row of `Dup`, `Rename`, and `Delete` buttons. `left_lay->addWidget(out_box, 1)` gives the outliner stretch factor 1 so it expands vertically to fill the dock. Minimum width is 225 px; docked to `Qt::LeftDockWidgetArea`.

### Lines 404–487: `setup_docks()` — Right Dock, Tab 1 ("Transform")
- **Lines 404–415:** Creates `right_dock` and `QTabWidget* tabs`. Tab 1 (`tab_tr`) begins with gold bold label `sel_name_label_` (`"No selection"`).
- **Lines 417–441:** `"Transform"` group box with a 5×4 `QGridLayout` (`tf_grid`):
  - Row 0: `Pos (mm)` → `pos_x/y/z_` (`-5000..5000`, step `1.0`, 2 decimals).
  - Row 1: `Rot (deg)` → `rot_x/y/z_` (`-3600..3600`, step `5.0`, 1 decimal).
  - Row 2: `Scale` → `scl_x/y/z_` (`0.001..500.0`, step `0.1`, 3 decimals).
  - Row 3: `Size (mm)` → `size_x/y/z_` (`0.1..5000.0`, step `1.0`, 2 decimals).
- **Lines 443–450:** Range-based `for` over initializer lists connects all 9 TRS spinners to `on_transform_spin_edited` and the 3 absolute mm size spinners to `on_size_mm_spin_edited`.
- **Lines 452–461:** Row 4 holds `uniform_scale_cb_` (checked by default) and `lock_cb_` (inline lambda mutating `o->locked` guarded by `updating_ui_`).
- **Lines 463–486:** `"Quick Actions"` group box with 7 buttons in a 4×2 grid: Drop to Plate, Apply Transform (AVX), Fit to Halot R6, Flip Normals, Repair & Weld, Object Color, and full-width Merge All Visible, followed by `tr_lay->addStretch()` to top-align controls.

### Lines 488–684: `setup_docks()` — Right Dock, Tab 2 ("Modifiers & CSG")
- **Lines 488–493:** Wraps `tab_mod` in a `QScrollArea` (`setWidgetResizable(true)`) so all modifier panels remain accessible on smaller screens (e.g., 1366×768 ThinkPad laptops).
- **Lines 494–505 (Mirror):** Group box with 3 horizontal buttons (`Mirror X/Y/Z`) calling `on_mirror(0/1/2)`.
- **Lines 506–565 (AVX Deformers & Mesh Ops):**
  - Lines 509–513: Shared `deform_axis_combo_` (`X Axis`, `Y Axis`, `Z Axis`, default index `2` = Z).
  - Lines 515–521: Taper (`-0.9..3.0`, default `-0.35`) + button.
  - Lines 523–529: Twist (`-720..720 deg`, default `45.0`) + button.
  - Lines 531–537: Bend (`-360..360 deg`, default `45.0`) + button.
  - Lines 539–551: Smooth iterations (`QSpinBox` `1..25`, default `2`) + lambda (`0.05..0.90`, default `0.35`) in nested `QHBoxLayout` + button.
  - Lines 553–559: Inflate / Offset (`-50..50 mm`, default `1.0`) + button.
  - Lines 561–564: Full-width `Subdivide Triangles (1 -> 4)` button.
- **Lines 566–633 (Shape Sculpting & Arrays v0.3):**
  - Lines 570–576: Bulge/Pinch (`-0.80..2.00`, default `0.40`).
  - Lines 578–584: Spherize (`-0.80..1.00`, default `0.65`).
  - Lines 586–592: Shear (`-2.00..2.00`, default `0.35`).
  - Lines 594–600: Hollow Shell wall thickness (`0.5..25.0 mm`, default `2.0`).
  - Lines 602–616: Displacement mode combo (`Fluted Wave`, `Organic Noise`), amplitude (`-15..15 mm`, default `1.2`), frequency (`0.05..2.00`, default `0.30`), and `Displace` button.
  - Lines 618–632: Radial Array count (`2..48`, default `6`) and radius (`0..500 mm`, default `15.0`), plus `Radial Array` button.
- **Lines 634–655 (Planar Cut / Slice):** Axis combo (`X/Y/Z Plane`, default Z), plane position (`-2000..2000 mm`, default `10.0`), `Keep Above (>=)` and `Cap Cut Face` checkboxes (both checked), and `Execute Planar Cut` button.
- **Lines 656–683 (Boolean CSG):** Gold `csg_a_label_` (`A (Primary)`), cyan `csg_b_label_` (`B (Shift+Click)`), and 2×2 grid for Union, Subtract, Intersect, and Swap A↔B. Ends with stretch and `mod_scroll->setWidget(tab_mod)`.

### Lines 685–730: `setup_docks()` — Tab 3 Construction ("Diag / HW", Added Last as Tab 6)
- **Lines 685–698 (3D Print Diagnostics):** Creates `tab_hw` with `diag_badge_label_` (centered status pill) and word-wrapped `diag_summary_label_`.
- **Lines 700–730 (Target Hardware & 10 GB DDR3 Budget):**
  - Lines 702–710: Labels for CPU, GPU, Wayland platform, RAM breakdown, and `ram_bar_` (`0..1000` permille scale so percentages display to 0.1% granularity).
  - Lines 712–720: `"App RAM Ceiling:"` spinner (`1.0..8.5 GiB`, default `6.5 GiB`) whose `valueChanged` lambda converts GiB to bytes (`gib * 1024^3`), updates `MemoryBudget::instance().set_app_ceiling_bytes(...)`, and immediately refreshes `update_hardware_monitor()`.
  - Lines 722–729: Adds all widgets and stretch.

### Lines 731–850: `setup_docks()` — Tab 3.5 ("Supports" — Chitubox-Style Resin Supports)
- **Lines 731–748 (Presets):** Scrollable `tab_sup` with `Light`, `Medium`, and `Heavy` preset buttons wired via lambdas to `on_support_preset(...)`.
- **Lines 750–777 (Overhang Detection & Z-Lift):**
  - Lines 753–759: `sup_zlift_spin_` (`0..40 mm`, default `5.0`) + `Lift Model` button.
  - Lines 761–771: `sup_angle_spin_` (`10..80 deg`, default `45`) and `sup_highlight_ovh_cb_` (`Highlight Overhangs (Red)`). Both are live-wired to `viewport_->set_overhang_highlight(on, deg)` so adjusting the angle immediately updates red overhang highlighting in OpenGL! Also defines `sup_spacing_spin_` (`1..20 mm`, default `3.5`).
  - Lines 773–777: Adds rows to `QFormLayout`.
- **Lines 779–794 (Pillar Geometry):** 6 `QDoubleSpinBox` controls for Top Tip Diam, Top Neck Len, Contact Depth, Mid Shaft Diam, Bottom Foot Diam, and Bottom Foot H.
- **Lines 796–805 (Structure Options):** 3 checkboxes for `Touch Build Plate Only`, `Auto X-Cross-Bracing`, and `Add Beveled Skate Raft`.
- **Lines 807–850 (Action Buttons & Default Load):**
  - Lines 808–810: Green primary button `+ All (Auto Supports)` → `on_support_auto_generate`.
  - Lines 812–829: Checkable `Manual Add (P)` (blue when checked) and `Manual Delete` (red when checked). Clicking them triggers `act_tool_sup_add_->trigger()` / `act_tool_sup_del_->trigger()` (or `act_tool_move_->trigger()` when unchecked), keeping toolbar and tab states unified through a single source of truth.
  - Lines 831–837: `Rebuild Mesh` and `Clear Supports` buttons.
  - Lines 839–849: `sup_summary_label_`, layout assembly, `sup_scroll->setWidget(tab_sup)`, and line 849 calls `apply_support_settings_to_ui(SupportSettings::from_preset(SupportPreset::Medium))` to initialize all pillar spinners and structure checkboxes with Medium defaults.

### Lines 851–945: `setup_docks()` — Tab 4 ("Halot R6" Slicer)
- **Lines 851–860:** Scrollable `tab_slice` starting with the blue Creality Halot R6 hardware banner (`1620 x 2560 px | 82.62 x 130.56 x 160 mm | 0.051 mm XY`).
- **Lines 862–884 (Exposure & Layer Parameters):** `slice_lh_spin_` (`0.01..0.20 mm`, default `0.05`), `slice_bot_layers_spin_` (`0..50`, default `4`), `slice_bot_exp_spin_` (`1..180 s`, default `25.0`), `slice_exp_spin_` (`0.2..60 s`, default `1.8`), `slice_loff_spin_` (`0..30 s`, default `4.0`), and `slice_aa_combo_` (`Off`, `2x2 SSAA`, `4x4 SSAA`).
- **Lines 886–910 (Motion & Placement):** `slice_bot_lift_h_spin_` (`6.0 mm`), `slice_lift_h_spin_` (`5.0 mm`), `slice_bot_lift_spd_spin_` (`60 mm/min`), `slice_lift_spd_spin_` (`120 mm/min`), `slice_retract_spd_spin_` (`60 mm/min`), plus `slice_auto_center_cb_` and `slice_auto_drop_cb_` (both checked by default).
- **Lines 912–932 (Action Buttons & Summary):** `Slice & Preview Layers...` (blue), `Quick Slice & Save .cxdlpv4...` (green), `Inspect / Verify Existing .cxdlpv4...`, and `slice_summary_label_`.
- **Lines 934–945:** Connects all 9 `QDoubleSpinBox`es, `slice_bot_layers_spin_`, and both placement checkboxes to `update_print_estimate()` so changing any Halot R6 slicer parameter updates the Estimate tab in real time.

### Lines 946–1028: `setup_docks()` — Tab 5 ("Estimate") & Dock Registration
- **Lines 946–966:** Scrollable `tab_est` with `est_fit_badge_` (green/red build volume check), `est_headline_time_` (blue card), and `est_headline_resin_` (mint-green card).
- **Lines 967–982:** `"Print Time Breakdown"` group box (`est_time_breakdown_`) and `"Resin Volume, Weight & Cost Breakdown"` group box (`est_resin_breakdown_` + `est_bottle_bar_` ranged `0..1000`).
- **Lines 984–1002 (Material & Cost Settings):** `est_density_spin_` (`1.10 g/mL`), `est_price_spin_` (`30.0 /L`), `est_bottle_ml_spin_` (`1000 mL`), and `est_wash_loss_spin_` (`5.0 %`)—all 4 connected to `update_print_estimate()`.
- **Lines 1004–1016 (Exact Sliced Comparison):** Displays `est_exact_slice_label_` alongside a `Compute Exact Slice & Preview...` button wired to `on_slice_and_preview_halot_r6`.
- **Lines 1018–1028:** Registers the 6 tabs in presentation order (`Transform`, `Modifiers`, `Supports`, `Halot R6`, `Estimate`, `Diag / HW`), installs `tabs` into `right_dock`, enforces 360 px minimum width, and docks it on `Qt::RightDockWidgetArea`.

### Lines 1030–1058: `setup_status_bar()` & `populate_starter_scene()`
- **Lines 1030–1042 (`setup_status_bar`):** Creates `status_tris_label_`, `status_ram_label_`, and `status_avx_label_` (green `"AVX 1.0 (Sandy Bridge)"` when `cpu_info_.has_avx` is true, amber `"Scalar Fallback"` otherwise), adds them as permanent right-aligned status bar widgets, and displays the startup ready banner.
- **Lines 1044–1058 (`populate_starter_scene`):**
  - Lines 1045–1046: Adds `"Base Block"` (`40×40×18 mm`, 2×2×2 subdivisions) with `record_undo = false`.
  - Lines 1048–1052: Adds `"Center Bore"` (cylinder radius 10 mm, height 30 mm, 36 segments) and shifts its Z position to `-2.0f` so it protrudes cleanly through both top and bottom faces of the 18 mm block (avoiding coplanar CSG degeneracy).
  - Lines 1054–1057: Pre-selects `Base Block` as Primary `[A]` and `Center Bore` as Secondary `[B]` so a new user can immediately click **Subtract (A-B)** to test CSG booleans.

### Lines 1060–1131: File Loading & New Scene
- **Lines 1060–1078 (`open_stl_path`):**
  - Calls `load_stl_file(path.toStdString(), imported, true /*weld*/)`. On failure, pops a `QMessageBox::warning` and returns.
  - Extracts base filename (`QFileInfo(path).completeBaseName()`), moves `imported` into `scene_.add_object(..., true)` (recording undo), refreshes UI, frames the imported object in the viewport, and logs format (Binary/ASCII), triangle count, and welded vertex count to the status bar.
- **Lines 1080–1106 (`open_obj_path`):**
  - Calls `load_obj_file(path.toStdString(), comps, opts)` yielding one or more `ObjComponent` meshes.
  - Lines 1087–1091: Either clears the existing scene (`clear_scene == true`, e.g., CLI launch replacing starter blocks) or pushes a single grouped undo snapshot (`"Import OBJ ..."`) so all components of a multi-part Blender OBJ undo together in one Ctrl+Z.
  - Lines 1092–1096: Loops through `comps`, falling back to filename if a component has no `o`/`g` name, and moves each mesh into `scene_` with `record_undo = false`.
  - Lines 1097–1105: Refreshes UI, frames the whole scene, and reports component count (with singular/plural grammar) and total triangles.
- **Lines 1108–1115 (`open_model_path`):** Dispatches `.obj` (case-insensitive) to `open_obj_path` with default `ObjImportOptions{}`, or clears (if requested) and calls `open_stl_path` for STL files.
- **Lines 1117–1122 (`on_new_scene`):** Clears scene with undo enabled (`clear_all(true)`), refreshes UI, frames camera, and shows `"Cleared scene."`.
- **Lines 1124–1131 (`on_import_stl`):** Opens `QFileDialog::getOpenFileName` supporting both `.stl` and `.obj`, updates `last_dir_`, and delegates to `open_model_path(path, false)`.

### Lines 1133–1246: Blender OBJ Import Options & OBJ→STL Converter Dialogs
- **Lines 1133–1177 (`on_import_obj_options`):**
  - Lines 1134–1138: Prompts for an `.obj` file and updates `last_dir_`.
  - Lines 1140–1167: Builds a stack-allocated modal `QDialog` with checkboxes (`split_cb`, `clear_cb`, `weld_cb`), axis convention combo (`Keep Z-Up` vs `Convert Blender Y-Up -> Z-Up (+90 deg X)`), source units combo (`mm x1`, `cm x10`, `in x25.4`, `m x1000`), and OK/Cancel `QDialogButtonBox`. Runs `dlg.exec()`; returns early if cancelled.
  - Lines 1169–1176: Maps combo indices via `const float unit_scales[4] = {1.0f, 10.0f, 25.4f, 1000.0f};` into `ObjImportOptions` and calls `open_obj_path`.
- **Lines 1179–1246 (`on_convert_obj_to_stl`):**
  - Lines 1180–1184: Picks source `.obj` file.
  - Lines 1186–1210: Modal dialog choosing Binary vs ASCII STL, axis convention, source units, and `"Also load converted model into viewport"`.
  - Lines 1212–1217: Suggests `<dir>/<base>.stl`, runs save dialog, appends `.stl` if omitted.
  - Lines 1219–1229: Builds `ObjImportOptions` and `StlFormat`, invokes `convert_obj_to_stl(...)`, warns on failure.
  - Lines 1231–1245: Logs result to status bar, shows summary `QMessageBox::information`, and optionally opens the freshly converted STL in the viewport.

### Lines 1248–1338: OBJ & STL Export Helpers
- **Lines 1248–1281 (`on_export_blender_obj`):**
  - Lines 1249–1262: Collects parallel vectors (`names`, `meshes`, `mats`) for all visible, non-empty objects; aborts with info box if none exist.
  - Lines 1264–1270: Save dialog defaulting to `scene_export.obj`, auto-appending `.obj` extension, updating `last_dir_`.
  - Lines 1272–1280: Calls `save_obj_file(..., false /*keep Z-up*/)` and reports component/triangle counts.
- **Lines 1283–1306 (`export_mesh_dialog`):**
  - Shared STL exporter accepting `const Mesh&`, optional `const Mat4* transform`, and `suggested_name`.
  - Lines 1284–1294: Uses `selected_filter` out-parameter of `QFileDialog::getSaveFileName` to detect whether the user selected `"Binary STL (*.stl)"` or `"ASCII STL (*.stl)"`.
  - Lines 1295–1305: Calls `save_stl_file(...)`, handles errors, and shows status bar confirmation.
- **Lines 1308–1316 (`on_export_selected_stl`):** Guards against empty selection, computes `obj->world_matrix()`, and calls `export_mesh_dialog` with `&m` so the exported STL includes the object's live position, rotation, and scale.
- **Lines 1318–1338 (`on_export_all_stl`):** Collects all visible non-empty objects, merges them into world space via `merge_meshes(meshes, mats, merged)`, and exports `merged` with `transform = nullptr` (already baked into world coordinates).

### Lines 1340–1452: Halot R6 Slicer Settings & Multithreaded Wayland-Safe Slicing (`run_halot_r6_slicer`)
- **Lines 1340–1359 (`read_slicer_settings`):**
  - Reads every Halot R6 spinbox, checkbox, and combo into a `HalotR6SliceSettings` value struct.
  - Line 1352–1353: Maps `slice_aa_combo_` index `0 -> 1u`, `1 -> 2u`, `2 -> 4u` SSAA samples per pixel axis.
  - Lines 1356–1357: Null-checks `est_density_spin_` and `est_price_spin_` (defensive guard in case `read_slicer_settings()` is called while docks are still being constructed) to fold resin density and price/L into the slicer settings so `.cxdlpv4` weight/cost metadata matches the Estimate tab.

- **Lines 1361–1452 (`run_halot_r6_slicer(SlicedJob& out_job)`):**
  This is the most concurrency-critical function in the entire UI layer. Here is how every line prevents Qt/Wayland deadlocks while harnessing OpenMP across all CPU cores:
  - **Lines 1362–1373:** Gathers pointers to all visible non-empty scene meshes and their world matrices. Aborts cleanly with `return false;` if nothing is visible.
  - **Lines 1375–1380:** Snapshots `settings` and shows a `Qt::WindowModal` `QProgressDialog` (`setMinimumDuration(0)` forces immediate display without Qt's default 4-second delay).
  - **Lines 1382–1388 (Lock-Free Atomic Shared State):**
    - `std::atomic<std::size_t> done_layers{0}` and `total_layers{0}`: written by the OpenMP worker threads inside the progress callback, read by the GUI thread's 30 ms timer. Because these are only for display, `std::memory_order_relaxed` is sufficient (atomicity without expensive memory fences).
    - `std::atomic<bool> cancel_requested{false}`: written by the GUI thread when the user clicks Cancel, polled by the worker threads.
    - `std::atomic<bool> worker_done{false}`: synchronization flag using **release-acquire** ordering (`store(..., memory_order_release)` on worker exit paired with `load(memory_order_acquire)` on the main thread) so all writes to `res` and `out_job` are guaranteed visible to the main thread once `worker_done` reads `true`.
    - `SliceResult res;` lives on the main stack, safely mutated exclusively by `worker` before `worker.join()`.
  - **Lines 1390–1393:** Declares a local `QEventLoop loop;` and connects `prog::canceled` to store `true` into `cancel_requested`.
  - **Lines 1395–1405 (Background `std::thread`):**
    - Spawns `worker`, which calls `slice_meshes_for_halot_r6(meshes, mats, settings, out_job, progress_cb)`.
    - Inside `progress_cb` (lines 1398–1402): updates `total_layers` and `done_layers` atomically and returns `!cancel_requested.load(relaxed)`. Crucially, **zero Qt functions are called from inside this callback**, which may execute on any OpenMP thread.
    - Line 1403: Publishes `worker_done = true` with `memory_order_release`.
    - Line 1404: `QMetaObject::invokeMethod(&loop, "quit", Qt::QueuedConnection);` — posts an asynchronous quit event onto the main thread's Qt event queue so `loop.exec()` exits immediately without waiting for the next 30 ms timer tick.
  - **Lines 1407–1425 (Main-Thread Polling & Race-Free Event Loop):**
    - A `QTimer poll_timer` ticks every 30 ms on the main GUI thread, reading `total_layers` and `done_layers` to update `prog`'s bar (clamped at `99%` until `worker.join()` finishes) and label text (`"Slicing Creality Halot R6: layer X / Y..."`).
    - Lines 1418–1420: Also checks `worker_done` inside the timer callback as a belt-and-suspenders exit path.
    - **Lines 1423–1425 (Avoiding the Lost-Wakeup Race!):** If the slice was tiny and `worker` already finished and posted `"quit"` *before* `loop.exec()` started, entering `loop.exec()` unconditionally could hang until the next timer tick or indefinitely. Checking `if (!worker_done.load(std::memory_order_acquire))` before calling `loop.exec()` eliminates that race condition.
  - **Lines 1426–1429:** Stops `poll_timer`, calls `worker.join()` (mandatory in C++ before a `std::thread` object is destroyed, otherwise `std::terminate()` aborts the process!), sets progress to 100, and closes the dialog.
  - **Lines 1431–1434:** If slicing failed or was cancelled (`!res.ok`), pops a warning and returns `false`.
  - **Lines 1436–1451:** Converts `out_job.estimated_print_time_s` into `hrs`/`mins`, formats `slice_summary_label_` (appending a clipping warning if `res.clipped_to_build_volume` is true), calls `update_print_estimate()` (which updates the Exact Sliced Comparison card), logs `res.message` to the status bar, and returns `true`.

### Lines 1454–1670: `.cxdlpv4` Export, Interactive Layer Preview & File Inspector
- **Lines 1454–1482 (`save_sliced_job_dialog`):**
  - Lines 1455–1465: Builds a Creality-style filename `<name>_<layer_height>_<exposure>_<yyyy_MM_dd_HH_mm_ss>.cxdlpv4` (replacing spaces in the selected object name with underscores) inside `last_dir_`.
  - Lines 1467–1472: Runs `QFileDialog::getSaveFileName`, enforces `.cxdlpv4` suffix, updates `last_dir_`.
  - Lines 1474–1482: Calls `write_cxdlpv4_file(...)`, warns on I/O failure, or shows a success dialog noting `"CRC-32/IEEE0 verified."`.
- **Lines 1484–1617 (`show_slice_preview_dialog`):**
  - Lines 1485–1501: Guards against empty layers, creates an 820×680 modal `QDialog`, and places `mask_label` (min `360×560`, matching Halot R6's `1620:2560` portrait aspect ratio) on the left.
  - Lines 1502–1523 (300×300 RGB565 → RGB888 Unpacking):
    - Creality `.cxdlpv4` stores printer touchscreen thumbnails as 16-bit **RGB565** (`RRRRR GGGGGG BBBBB`).
    - Lines 1516–1519 unpack each `uint16_t c` using C bit shifts and masks:
      - Red (top 5 bits): `((c >> 11) & 0x1F) * 255 / 31`
      - Green (middle 6 bits): `((c >> 5) & 0x3F) * 255 / 63`
      - Blue (bottom 5 bits): `(c & 0x1F) * 255 / 31`
    - Writes directly into `QImage::scanLine(y)` (raw `uchar*` row pointer, avoiding slow per-pixel `setPixel` calls) and scales smoothly to `256×256` inside `thumb_label`.
  - Lines 1525–1545: Adds `layer_info` panel and a bottom scrubber row containing a horizontal `QSlider` (`0 .. layers-1`) and 1-based `QSpinBox` (`1 .. layers`).
  - Lines 1547–1592 (`render_layer_idx` lambda):
    - Lines 1548–1551: Decompresses the selected layer's Creality RLE stream (`decode_cxdlp_layer_rle`) into a full `1620 × 2560` byte framebuffer (`fb`, ~4.15 MB).
    - Lines 1553–1567: Downsamples 4× (`405 × 640`) for instantaneous scrubbing while remapping 7-bit Creality grayscale intensity (`0..127`) to 8-bit (`std::min(255, src[x*4] * 2)`) and tinting cured pixels UV purple-white (`R = 200/255 * g`, `G = 215/255 * g`, `B = g`).
    - Lines 1568–1570: Scales pixmap to fit `mask_label` preserving aspect ratio.
    - Lines 1572–1591: Computes cured cross-sectional area (`cured_pixels * kPixelPitchMm^2`, where `kPixelPitchMm = 0.051 mm`) and formats per-layer telemetry (Z height, Bottom Burn-In vs Normal, exposure/light-off, lift height/speed, cured area & pixel count, compressed RLE byte size, total resin & time).
  - Lines 1594–1602: Two-way synchronization between `slider` (0-based) and `layer_spin` (1-based). Uses `layer_spin->blockSignals(true/false)` to avoid redundant re-rendering when the slider moves.
  - Lines 1604–1617: Bottom `Save .cxdlpv4 File...` and `Close` buttons, renders layer 0 immediately, and runs `dlg.exec()`.
- **Lines 1619–1629:** `on_slice_and_preview_halot_r6()` and `on_slice_and_export_halot_r6()` — thin coordinators running `run_halot_r6_slicer(last_sliced_job_)` followed by preview or save.
- **Lines 1631–1670 (`on_inspect_cxdlpv4`):** Opens any `.cxdlpv4` file, runs full binary + RLE + CRC-32 verification via `inspect_cxdlpv4_file(path, true)`, and displays an exhaustive verification report (magic, version, machine name, resolution, physical dimensions, layer counts, exposure, volume/weight/time, preview dimensions, RLE validity, and stored vs computed hex CRC-32 formatted with 8 zero-padded hex digits: `.arg(info.stored_crc32, 8, 16, QChar('0'))`).

### Lines 1672–1841: Chitubox-Style Resin Support Actions
- **Lines 1674–1689 (`read_support_settings`):** Copies all 9 support spinboxes and 3 structure checkboxes into a `SupportSettings` struct.
- **Lines 1691–1704 (`apply_support_settings_to_ui`):** Writes a `SupportSettings` struct back into all 12 UI controls.
- **Lines 1706–1718 (`on_support_preset`):** Loads Light/Medium/Heavy geometry diameters from `SupportSettings::from_preset(preset)` while **preserving** the user's current `z_lift_mm`, `overhang_angle_deg`, `touch_buildplate_only`, `cross_bracing`, and `add_raft` preferences (lines 1709–1713)—an intentional ergonomic touch so switching from Light to Heavy pins doesn't undo your raft or Z-lift setup.
- **Lines 1720–1735 (`on_support_lift_model`):** Uses `scene_.resolve_support_target(scene_.selected_id())` (which automatically maps a `[Supports]` child object back to its parent 3D model!). Guards against missing/locked targets, computes `world_aabb()`, pushes undo, shifts `target->position.z += (lift - wb.min_pt.z)` so the model's lowest point sits at exact `Z = lift`, and refreshes UI.
- **Lines 1737–1764 (`on_support_auto_generate`):**
  - Lines 1738–1745: Resolves target model, reads `SupportSettings`, pushes undo snapshot.
  - Lines 1747–1751 (Auto-Lift Heuristic): If the model is currently sitting flush on the build plate (`wb.min_pt.z < 0.25f`), `z_lift_mm >= 0.5f`, and it has no existing pins, automatically elevates it to `cfg.z_lift_mm` so supports have room underneath.
  - Lines 1753–1760: Shows `Qt::WaitCursor`, caches `uint64_t tid = target->id;` (protecting against vector reallocation when `sync_support_mesh_for` creates a new `[Supports]` object!), calls `generate_auto_supports(..., preserve_manual = true)`, rebuilds the 3D support geometry via `scene_.sync_support_mesh_for(tid, cfg, &mr)`, and restores the cursor.
  - Lines 1762–1763: Refreshes UI and concatenates pin + mesh status messages.
- **Lines 1766–1783 (`on_support_rebuild`):** Updates every existing `SupportPin`'s diameters/depths from current UI spinboxes (allowing non-destructive tuning of already-placed pins!), calls `sync_support_mesh_for`, and refreshes UI.
- **Lines 1785–1794 (`on_support_clear`):** Early-exits if the target has neither pins nor a support mesh object; otherwise pushes undo, clears `target->support_pins`, calls `sync_support_mesh_for` (which deletes the now-empty `[Supports]` companion object), and refreshes UI.
- **Lines 1796–1824 (`on_viewport_add_support`):**
  - Triggered when the user left-clicks a model surface in `+Support (P)` mode.
  - Lines 1800–1808: Calls `build_support_pin(...)` to route a single manual pin from `(hit_pos, hit_normal)` down to the build plate (or model surface); if too close to `Z=0`, shows status message and exits *before* pushing undo.
  - Lines 1810–1823: Pushes undo, increments `scene_.next_pin_id()`, saves `tid` before `sync_support_mesh_for(tid, cfg)` (again avoiding dangling `target*`!), appends `pin`, selects `tid`, rebuilds support mesh, refreshes UI, and reports exact coordinates and base destination (`"Model"` vs `"Build Plate"`).
- **Lines 1826–1841 (`on_viewport_delete_support`):**
  - Triggered when the user clicks an existing support column in `-Support` mode.
  - Lines 1827–1832: Finds the parent model and locates the pin by `pin_id` via `std::find_if`.
  - Lines 1834–1840: Pushes undo, saves `tid`, erases the pin, syncs the support mesh, refreshes UI, and reports remaining pin count.

### Lines 1843–1935: Edit & Transform Operations
- **Lines 1843–1855 (`on_undo` / `on_redo`):** Delegates to `scene_.undo()` / `scene_.redo()`, refreshes UI if state changed, and updates the status bar.
- **Lines 1857–1864 (`on_duplicate`):** Duplicates selected object; if `duplicate_object` returns `0` (indicating the 10 GB DDR3 RAM budget ceiling would be exceeded), warns the user with a `QMessageBox`.
- **Lines 1866–1870 (`on_delete`):** Removes selected object with `record_undo = true` and refreshes UI.
- **Lines 1872–1883 (`on_rename_selected`):** Opens `QInputDialog::getText` pre-filled with the current name; trims whitespace, pushes undo, updates `o->name`, and refreshes UI.
- **Lines 1885–1896 (`on_change_color`):** Opens `QColorDialog` seeded with the object's normalized `[0..1]` RGB color and writes back `picked.redF()/greenF()/blueF()`.
- **Lines 1898–1907 (`on_drop_to_plate`):** Shifts `o->position.z -= wb.min_pt.z` so the object rests flat on `Z = 0`.
- **Lines 1909–1919 (`on_apply_transform`):** Bakes `o->world_matrix()` directly into vertex coordinates via AVX-accelerated `apply_transform_to_mesh`, resets `position = {0,0,0}`, `rotation_deg = {0,0,0}`, `scale = {1,1,1}`, and refreshes UI.
- **Lines 1921–1935 (`on_fit_to_halot_r6`):** Calls `o->fit_within_mm({82.62, 130.56, 160.0}, 2.0f)` (uniformly downscaling only if needed to fit with 2 mm margin, centering XY, and dropping to `Z=0`), frames the selection, and prints the resulting world bounding box dimensions.

### Lines 1937–2078: Primitives & Parametric Dialog
- **Lines 1937–1949 (Anonymous helper `fit_new_mesh_mm`):**
  - Because `make_cylinder`, `make_cone`, `make_sphere`, `make_torus`, and `make_tube` take radii rather than independent X/Y/Z extents, `fit_new_mesh_mm` computes scale factors `(tx/cur.x, ty/cur.y, tz/cur.z)` and calls `apply_transform_to_mesh(m, Mat4::scale(...))` whenever any axis differs by more than `1e-4`. This makes elliptic cylinders, ovoid spheres, and exact mm-sized primitives effortless from the left dock's X/Y/Z spinners.
- **Lines 1951–2014 (Seven 1-Click Primitive Slots):**
  - `on_add_box` (1951–1957): Directly calls `make_box(x, y, z, 2, 2, 2)`.
  - `on_add_cylinder` (1958–1966): Radius `0.5 * min(x, y)`, height `z`, 36 segments, then `fit_new_mesh_mm`.
  - `on_add_cone` (1967–1975): Bottom radius `0.5 * min(x, y)`, top radius `0`, height `z`, 36 segments, then `fit_new_mesh_mm`.
  - `on_add_sphere` (1976–1984): Radius `0.5 * min({x, y, z})`, 20×36 segments, then `fit_new_mesh_mm`.
  - `on_add_torus` (1985–1996): Clamps `minor_r` to `[0.25, outer_r * 0.45]` and `major_r >= minor_r * 1.1` so the torus never self-intersects, then `fit_new_mesh_mm`.
  - `on_add_tube` (1997–2006): Outer radius `0.5 * min(x, y)`, inner radius `62%` of outer, then `fit_new_mesh_mm`.
  - `on_add_plate` (2007–2014): Uses `z` as plate thickness if `z <= 12 mm`, else defaults to a sensible `3.0 mm` base plate thickness.
- **Lines 2016–2078 (`on_add_parametric_dialog`):**
  - Lines 2017–2038: Builds a modal `QDialog` with shape selector (`Box`, `Cylinder`, `Cone / Frustum`, `Sphere`, `Torus`, `Hollow Tube`, `Base Plate`), three mm parameter spinboxes (`p1`, `p2`, `p3`) seeded from `new_x/y/z_mm_`, a segments spinner (`3..128`), and dynamic labels (`l1..l4`).
  - Lines 2039–2048 (`update_labels` lambda): Dynamically renames `l1/l2/l3`, enables/disables unused spinners, and populates sensible defaults whenever the shape combo changes.
  - Lines 2050–2077: Runs `dlg.exec()`, extracts `v1, v2, v3, s`, switches on `idx` (0–6) to build the exact primitive (converting user-friendly diameters `v1, v2` to radii `* 0.5f` and clamping box/plate subdivisions to `<= 32` to prevent accidental memory explosions), adds it to `scene_`, and refreshes UI.

### Lines 2080–2316: Mesh Modifiers, v0.3 Sculpting, Planar Cut, Merge & CSG
Every modifier slot follows a strict transactional pattern:
1. Check `if (!o || o->locked) return;`
2. Call `scene_.push_undo_state(...)`
3. Run the core `mesh_ops` function
4. For fallible operations returning `OpResult` (`subdivide_midpoint`, `hollow_mesh`, `radial_array_mesh`, `planar_cut_mesh`), if `!r.ok`, **roll back** with `scene_.undo()` and show a `QMessageBox::warning` so the undo stack is never polluted by a failed operation!
5. Call `refresh_all_ui()` and report status.

- **Lines 2080–2086 (`on_mirror`):** Mirrors selected mesh along axis `0/1/2` (preserving outward winding).
- **Lines 2088–2094 (`on_flip_normals`):** Reverses triangle winding and recomputes normals.
- **Lines 2096–2103 (`on_repair_mesh`):** Welds vertices, removes degenerates, fixes orientation, and displays `r.message`.
- **Lines 2105–2117 (`on_subdivide`):** 1→4 midpoint triangle subdivision with RAM-budget failure rollback via `scene_.undo()`.
- **Lines 2119–2157 (`on_apply_taper`, `on_apply_twist`, `on_apply_bend`, `on_apply_smooth`, `on_apply_offset`):** Reads shared `deform_axis_combo_->currentIndex()` and each modifier's parameters, invoking the corresponding AVX-accelerated function in `core/mesh_ops.hpp`.
- **Lines 2159–2171 (`on_apply_hollow`):** Creates a watertight hollow shell with wall thickness `hollow_wall_spin_` (with failure rollback).
- **Lines 2173–2213 (`on_apply_spherize`, `on_apply_bulge_pinch`, `on_apply_shear`, `on_apply_displace`):** Executes v0.3 sculpting ops (`displace_wave_noise_mesh` uses deterministic seed `42u` and selects Fluted Wave vs Organic 3D Noise from `disp_mode_combo_`).
- **Lines 2215–2230 (`on_apply_radial_array`):** Clones the mesh `N` times around `deform_axis_combo_` at offset radius `array_radius_spin_` (with RAM-budget failure rollback).
- **Lines 2232–2252 (`on_apply_planar_cut`):**
  - Lines 2236–2240: **Bakes the object's transform first** (`apply_transform_to_mesh` + reset TRS to identity) so the user's cut coordinate (`cut_pos_spin_` in world mm) slices at the exact world-space height shown on the viewport grid!
  - Lines 2241–2251: Runs `planar_cut_mesh(...)` with rollback on failure (e.g., if the cut plane misses the mesh completely, undoing restores the un-baked transform too!).
- **Lines 2254–2276 (`on_merge_all_visible`):** Requires at least 2 visible non-empty objects; merges them into world space via `merge_meshes` and adds `"Merged Solid"` as a new object with undo recorded.
- **Lines 2278–2307 (`on_csg_op`):**
  - Lines 2279–2286: Fetches primary `a = scene_.selected()` and secondary `b = scene_.secondary()`, ensuring both exist and `a->id != b->id`.
  - Lines 2288–2296: Sets wait cursor, computes `csg_boolean(a->mesh, a->world_matrix(), b->mesh, b->world_matrix(), op, result)`, restores cursor, warns on failure.
  - Lines 2298–2306: Builds prefix (`Union`/`Diff`/`Intersect`), caches `aid`/`bid`, pushes undo state, hides both original operands (`oa->visible = false`, `ob->visible = false`) so the boolean result is unobstructed while remaining non-destructive, adds the resulting solid (`prefix + "(" + a->name + "," + b->name + ")"`—note `a` and `b` are still valid until `add_object` executes because neither `push_undo_state` nor `find` reallocates `objects_`), refreshes UI, and notifies `"(originals hidden)"`.
- **Lines 2309–2316 (`on_swap_csg_ab`):** Exchanges primary and secondary selection IDs (useful for switching `A - B` to `B - A`) and refreshes UI.

### Lines 2318–2677: UI Synchronization, Live Print Estimator & Hardware Monitor
- **Lines 2318–2381 (`refresh_all_ui`):**
  - Line 2319: Sets `updating_ui_ = true;` to suppress outliner selection/check signals during rebuild.
  - Lines 2322–2340: Clears and repopulates `outliner_list_` with `"<name> (<tris> tris) [A|B]"`, attaches `obj.id` in `Qt::UserRole`, enables `Qt::ItemIsUserCheckable`, syncs visibility checkbox, and selects the active row.
  - Lines 2342–2345: Updates Undo/Redo enabled states and dynamic labels (`"Undo Taper"`, `"Redo Duplicate"`, etc.).
  - Lines 2348–2351: Updates `csg_a_label_` and `csg_b_label_`.
  - Lines 2354–2357: Updates permanent status bar mesh counts (`Objects | Tris | Verts`).
  - Lines 2360–2373: Counts manual vs auto pins on the active support target and updates `sup_summary_label_`.
  - Lines 2375–2380: Clears `updating_ui_ = false`, then cascades to `sync_inspector_from_selected()`, `update_print_estimate()`, `scene_.update_memory_accounting()`, `update_hardware_monitor()`, and `viewport_->update()` (schedules an OpenGL repaint).

- **Lines 2383–2493 (`update_print_estimate`):**
  - Lines 2384–2395: Null-guards `est_headline_time_`, collects parallel arrays `meshes`, `mats`, and `is_sup` (`o.is_support_mesh`) for all visible non-empty objects so the estimator can report model resin separately from support resin.
  - Lines 2397–2401: Reads live Halot R6 settings, wash/coat loss %, and bottle volume (mL), then calls `estimate_halot_r6_print(...)`.
  - Lines 2403–2410 (`fmt_duration` lambda): Rounds seconds via `std::llround`, clamps at 0, and formats `"Xh YYm ZZs"` (or `"Ym ZZs"` if under 1 hour).
  - Lines 2412–2422: Empty-scene state resets all badges/labels and sets `est_bottle_bar_` to `0%`.
  - Lines 2424–2432: Styles `est_fit_badge_` green (`FITS HALOT R6`) or red (`EXCEEDS HALOT R6 VOLUME`) with overall `W × D × H mm`.
  - Lines 2434–2442: Populates the two headline cards (duration + layer count @ layer height; resin mL + grams + `$cost`).
  - Lines 2444–2459: Populates the itemized time breakdown: Bottom Exposure, Normal Exposure, Total UV Exposure (`exp_total`), Light-Off Delay, and Z-Axis Lift & Retract with active lift/retract speeds.
  - Lines 2461–2481: Computes:
    - `raw_ml = est.model_volume_ml + est.support_volume_ml`
    - `sup_pct = (est.support_volume_ml / raw_ml) * 100.0` (support overhead percentage)
    - `prints_per_bottle = bottle_ml / est.total_resin_ml`
    - Bottle progress bar permille (`clamp(est.bottle_percent * 10.0, 0, 1000)`).
  - Lines 2483–2492: If `last_sliced_job_` is non-empty, updates `est_exact_slice_label_` with voxel-exact mL, grams, and print time for side-by-side comparison with the live geometric estimate.

- **Lines 2495–2568 (`sync_inspector_from_selected`):**
  - Lines 2496–2504: Sets `updating_ui_ = true`, enables or disables all 12 transform/size spinboxes, `lock_cb_`, and `color_btn_` depending on whether an object is selected.
  - Lines 2506–2525: Populates name, Pos/Rot/Scale, world AABB Size (mm), locked checkbox, and styles `color_btn_` with the object's RGB hex color.
  - Lines 2527–2559 (3D-Print Diagnostics):
    - Calls `obj->mesh.compute_diagnostics()`.
    - Scales local signed volume by `|scale.x * scale.y * scale.z|` (`scale_vol_mul`) to obtain `world_vol_cm3`, and estimates 100% infill PLA mass at `1.24 g/cm³`.
    - Sets green `WATERTIGHT / PRINTABLE` badge if `d.is_watertight && !d.inverted_winding`, or red warning (`INVERTED NORMALS - USE REPAIR` / `NON-WATERTIGHT / OPEN EDGES`).
    - Formats vertex/triangle counts, mm dimensions, surface area (`mm² / 100 = cm²`), volume, PLA mass, open boundary edges, non-manifold edges, degenerate triangles, and formatted mesh RAM.
  - Lines 2560–2567: Resets labels/styles when nothing is selected and restores `updating_ui_ = false`.

- **Lines 2570–2618 (`on_transform_spin_edited` & `on_size_mm_spin_edited`):**
  - Lines 2570–2601 (`on_transform_spin_edited`):
    - Guards with `updating_ui_` and `!obj || obj->locked`, pushes undo, writes `position` and `rotation_deg`.
    - Lines 2583–2596: When `uniform_scale_cb_->isChecked()`, uses Qt's `sender()` + `qobject_cast<QDoubleSpinBox*>` to check *which* spinbox fired the signal. If it was one of `scl_x/y/z_`, copies its value to all three axes and updates the sibling spinboxes under a local `updating_ui_ = true/false` block. Otherwise copies all three scale spinners independently.
    - Lines 2598–2600: Syncs inspector (so `Size (mm)` updates immediately), updates print estimate, and repaints viewport.
  - Lines 2603–2618 (`on_size_mm_spin_edited`):
    - Identifies edited axis (`0 = X`, `1 = Y`, `2 = Z`) via `qobject_cast<QDoubleSpinBox*>(sender())`, pushes undo, invokes `obj->scale_to_size_mm(axis, target_mm, uniform_scale_cb_->isChecked())`, and refreshes inspector, estimate, and viewport.

- **Lines 2620–2637 (`on_outliner_selection_changed` & `on_outliner_item_changed`):**
  - Lines 2620–2627: Reads the stored `uint64_t` object ID from `item->data(Qt::UserRole)`, updates `scene_.set_selected(id)`, and runs `refresh_all_ui()`.
  - Lines 2629–2637: Toggles `obj->visible` from the outliner row's checkbox, recalculates print estimate (since hidden objects are excluded from slicing/estimation), and repaints the viewport.

- **Lines 2639–2677 (`update_hardware_monitor` & Closing Namespace):**
  - Lines 2640–2641: Fetches `MemoryBudget::instance()` singleton and queries live OS memory (`query_system_memory()`, reading Linux `/proc/meminfo` and `/proc/self/status`).
  - Lines 2643–2651: Updates CPU brand/threads/AVX/SSE4.2 label, OpenGL renderer string from `viewport_->gl_renderer_info()`, and Qt platform name (`wayland` or `xcb`).
  - Lines 2653–2660: Computes app budget usage in permille (`0..1000`, avoiding division by zero when `ceiling == 0`), updates `ram_bar_` value and formatted percentage (`permille / 10.0`).
  - Lines 2662–2675: Displays itemized Meshes / Est. GPU VBO / Undo Stack / Process RSS / System DDR3 Avail & Total in Tab 6, plus compact RSS & Available RAM in the permanent status bar label.
  - **Line 2677:** `} // namespace sandyr6` — closes the namespace at EOF.


---

## v0.3r1 → v0.4 Addendum — Direct Save (`.stl`/`.obj`), Auto Copy Dialog, Multi-Select UI & Live Transform Feedback

### Key Additions in `src/ui/main_window.hpp` & `src/ui/main_window.cpp`
1. **Direct Document Saving (`Ctrl+S` / `Ctrl+Shift+S`, v0.3r2)**:
   - Tracks `current_file_path_`, `current_stl_format_`, and `current_obj_y_up_` with active filename display in `update_window_title()`.
   - `save_scene_to_path()` and `prompt_save_dialog()` provide unified **Save**, **Save As (`.stl` / `.obj`)...**, and **Save Selected As (`.stl` / `.obj`)...** supporting Binary STL, ASCII STL, Blender Z-Up OBJ, and Blender Y-Up OBJ.
2. **Multi-Select Outliner & Group Actions (v0.3r1)**:
   - Switched `outliner_list_` to `QAbstractItemView::ExtendedSelection` with in-place label updates (`[A]`, `[B]`, `[*]`) in `on_outliner_selection_changed()` so Shift-click anchors and scroll offsets stay intact.
   - All Inspector transforms, `Size (mm)` resizing, `Fit to Halot R6`, `Drop to Plate`, `Apply Transform`, `Merge Selected`, `Export Selected STL`, `Mirror/Flip/Repair`, and `Auto/Lift/Rebuild/Clear Supports` operate across multi-selected assemblies in a single Undo step.
3. **Auto Copy / Fill Build Plate Dialog (`Ctrl+Shift+D`)**:
   - `on_auto_copy()` drives `Scene::preview_auto_copy_layout()` live as parameters change and executes `Scene::auto_copy_selected()` on confirmation.
4. **Support Density % & Live Preview Sync**:
   - Added `sup_density_spin_` (`10%–100%`) and connected all support controls to `viewport_->set_preview_support_settings()`.
5. **Immediate Transform Spinbox Feedback & 800 ms Undo Coalescing (v0.4)**:
   - Enabled `setKeyboardTracking(true)` on `pos_x_/y_/z_`, `rot_x_/y_/z_`, and `scl_x_/y_/z_` so typing digits immediately updates the 3D viewport and `Size (mm)` without clobbering the active spinbox cursor, coalescing consecutive keystrokes within `800 ms` into one Undo step and calling `scene_.translate_supports_xy()` on XY moves.


---

## v0.7 Upgrade — `OutlinerTreeWidget` Drag-and-Drop Grouping & Supports Engine v3 UI (`src/ui/main_window.*`)

1. **Hierarchical Drag-and-Drop Scene Outliner (`OutlinerTreeWidget`)**:
   - Subclasses `QTreeWidget` with `InternalMove` drag-and-drop, `ExtendedSelection`, and `Qt::CustomContextMenu`.
   - `dropEvent()` delegates to `QTreeWidget::dropEvent(event)` and defers `emit items_reordered()` via `QTimer::singleShot(0, ...)` so Qt finishes cleaning up its internal drag state before `on_outliner_reordered()` rebuilds the tree.
   - Each `QTreeWidgetItem` stores `kOutlinerRoleId = Qt::UserRole` (`group.id` or `obj.id`) and `kOutlinerRoleIsGroup = Qt::UserRole + 1` (`bool`).
   - **Drop Constraints**: Group items carry `Qt::ItemIsDropEnabled` (so objects can be dropped inside them), whereas Object items omit `Qt::ItemIsDropEnabled` (preventing objects from nesting inside other objects). Any accidentally nested group is flattened safely during tree walk in `on_outliner_reordered()`, then committed via `scene_.reorder_from_outliner(...)`.
   - **UI Controls**: Added Row 2 buttons (`Group`, `Ungroup`, `↑ Up`, `↓ Down`), Edit menu actions (`Ctrl+G` / `Ctrl+Shift+G`), `F2` group rename support inside `on_rename_selected()`, expand/collapse persistence (`itemExpanded` / `itemCollapsed`), and a right-click context menu (`on_outliner_context_menu`).

2. **Supports Engine v3 Controls & Assembly-Aware Routing**:
   - Added the **`Fine/Keycap`** 4th preset button (`SupportPreset::FineKeycap`) and 4 v3 engine checkboxes (`sup_slice_verify_cb_`, `sup_y_branch_cb_`, `sup_rails_cb_`, `sup_internal_fb_cb_`) synced through `read_support_settings()` and `apply_support_settings_to_ui()`.
   - Added the color-coded **`sup_v3_diag_label_`** banner reporting total pins, Y-branches merged, braces, slice-healed islands, remaining floating islands, and any amber **`⚠ SUCTION CUP`** or internal fallback alerts.
   - Updated `on_support_auto_generate()` to collect all sibling non-support meshes in the active selection or matching `SceneGroup` (`other.group_id == target->group_id`) and pass them as `sibling_obstacles` into `generate_auto_supports()`.
