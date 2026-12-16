# Tier-2 Map: Desktop UI (`src/ui/`) & Tests (`tests/`)

Load with `docs/AI_MAP.md`. Keep `Q_OBJECT` headers (`viewport.hpp`, `main_window.hpp`) in `CMakeLists.txt`.

## OpenGL 3.3 Core Viewport (`src/ui/`)
- `viewport.hpp`, `viewport.cpp`: `ViewportWidget`, GLSL 330 shaders, Halot R6 & 220 mm build-plate grids, GPU mesh/UV heatmap upload, orbit/pan/zoom camera, transform gizmos, support hover/delete overlay, QPainter HUD.

## MainWindow Shell, Docks & Evaluators (`src/ui/`)
- `main_window.hpp`, `main_window.cpp`: `MainWindow`, `OutlinerTreeWidget`, dark theme, File/Edit/Add/Mesh/View menus (including Bolt & Thread Factory, Repair & Weld, Cap Open Holes), Scene/Inspector/Modifiers/CSG/Supports/Slicer/Engineering Lab docks, `.sr6`/STL/OBJ/Halot R6 `.cxdlpv4` I/O.

## Desktop Unit Tests (`tests/`)
- `test_core.cpp`: AVX 1.0 math, mesh/primitives/bolt factory, Repair & Weld / CSG, `.cxdlpv4` slicer & CRC-32, Supports v3 & Anti-Snap v2, Structural/Cure/UV Lab calculators, Scene & `.sr6` project I/O.

## Native Agnostic AI TUI (`sandy-ai-native/`)
- Zero-dependency C++20/POSIX split-pane TUI (`sandy-ai-native/src/`, `sandy-ai-native/tests/`): project-agnostic & model-agnostic OpenAI-compatible SSE client (`sandy-ai.conf`), `/dump` session export, visual filepath/command autocomplete, LCS diff writer, anti-repetition guardrails, live prefill/gen tok/s analytics.
