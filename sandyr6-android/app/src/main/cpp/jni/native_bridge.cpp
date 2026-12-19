// JNI Native Bridge connecting Android Kotlin UI / GLSurfaceView to SandyR6 ARM64 NEON Core
// Zero Qt, Zero Wayland — 100% Android NDK native (vivo V60 Lite 5G / Dimensity 7360-Turbo).

#include "core/bolt_factory.hpp"
#include "core/csg.hpp"
#include "core/cure_calc.hpp"
#include "core/memory_budget.hpp"
#include "core/mesh_ops.hpp"
#include "core/neon_math.hpp"
#include "core/obj_io.hpp"
#include "core/primitives.hpp"
#include "core/project_io.hpp"
#include "core/scene.hpp"
#include "core/slicer_cxdlpv4.hpp"
#include "core/stl_io.hpp"
#include "core/structural_calc.hpp"
#include "core/supports.hpp"
#include "core/uv_sim.hpp"
#include "renderer/gles3_viewport.hpp"

#include <jni.h>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>

namespace {
struct EngineState {
    std::mutex mtx;
    sandyr6::Scene scene;
    sandyr6::android_gfx::Gles3Viewport viewport{&scene};
    sandyr6::HalotR6SliceSettings slice_settings;
    sandyr6::SupportSettings support_settings = sandyr6::SupportSettings::from_preset(sandyr6::SupportPreset::Medium);

    EngineState() {
        scene.add_object("Starter Block", sandyr6::make_box(30.0f, 30.0f, 20.0f, 2, 2, 2), false);
    }
};

EngineState& eng() {
    static EngineState state;
    return state;
}

std::string jstr_to_std(JNIEnv* env, jstring js) {
    if (!js) return {};
    const char* p = env->GetStringUTFChars(js, nullptr);
    std::string out(p ? p : "");
    if (p) env->ReleaseStringUTFChars(js, p);
    return out;
}

std::string json_esc(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out.push_back(c);
    }
    return out;
}
} // namespace

extern "C" {

// --- OpenGL ES 3.2 Renderer Lifecycle ---

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeOnSurfaceCreated(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.on_surface_created();
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeOnSurfaceChanged(JNIEnv*, jclass, jint w, jint h) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.on_surface_changed(w, h);
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeOnDrawFrame(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.on_draw_frame();
}

// --- Multi-Touch Camera, Shading & Selection ---

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeOrbit(JNIEnv*, jclass, jfloat dx, jfloat dy) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.orbit(dx, dy);
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativePan(JNIEnv*, jclass, jfloat dx, jfloat dy) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.pan(dx, dy);
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeZoom(JNIEnv*, jclass, jfloat scaleFactor) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.zoom(scaleFactor);
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeFrameAll(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.frame_all();
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeSetShadingMode(JNIEnv*, jclass, jint mode) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto m = static_cast<sandyr6::android_gfx::ShadingMode>(std::clamp<int>(mode, 0, 3));
    eng().viewport.set_shading_mode(m);
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeSetCameraPreset(JNIEnv*, jclass, jint preset) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.set_camera_preset(preset);
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeSetOverhangOverlay(JNIEnv*, jclass, jboolean enabled, jfloat angleDeg) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.set_overhang_highlight(enabled != JNI_FALSE, angleDeg);
}

JNIEXPORT jlong JNICALL Java_com_sandyr6_android_NativeEngine_nativeTapSelect(JNIEnv*, jclass, jfloat x, jfloat y, jboolean secondary) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return static_cast<jlong>(eng().viewport.tap_select(x, y, secondary != JNI_FALSE));
}

// --- Scene Management, Outliner, Delete, Copy/Cut/Paste, Undo/Redo ---

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeGetSceneObjectsJson(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{\"selectedId\":" << eng().scene.selected_id()
       << ",\"secondaryId\":" << eng().scene.secondary_id()
       << ",\"selectionCount\":" << eng().scene.selection_count()
       << ",\"canUndo\":" << (eng().scene.can_undo() ? "true" : "false")
       << ",\"canRedo\":" << (eng().scene.can_redo() ? "true" : "false")
       << ",\"hasClipboard\":" << (eng().scene.has_clipboard() ? "true" : "false")
       << ",\"objects\":[";

    const auto& objs = eng().scene.objects();
    for (std::size_t i = 0; i < objs.size(); ++i) {
        const auto& o = objs[i];
        const auto wb = o.world_aabb();
        const auto sz = wb.valid() ? wb.size() : sandyr6::Vec3{};
        if (i > 0) ss << ",";
        ss << "{"
           << "\"id\":" << o.id << ","
           << "\"name\":\"" << json_esc(o.name) << "\","
           << "\"tris\":" << o.mesh.triangle_count() << ","
           << "\"visible\":" << (o.visible ? "true" : "false") << ","
           << "\"locked\":" << (o.locked ? "true" : "false") << ","
           << "\"isSupport\":" << (o.is_support_mesh ? "true" : "false") << ","
           << "\"groupId\":" << o.group_id << ","
           << "\"pinCount\":" << o.support_pins.size() << ","
           << "\"selected\":" << (eng().scene.is_selected(o.id) ? "true" : "false") << ","
           << "\"isPrimary\":" << (o.id == eng().scene.selected_id() ? "true" : "false") << ","
           << "\"isSecondary\":" << (o.id == eng().scene.secondary_id() ? "true" : "false") << ","
           << "\"posX\":" << o.position.x << ",\"posY\":" << o.position.y << ",\"posZ\":" << o.position.z << ","
           << "\"rotX\":" << o.rotation_deg.x << ",\"rotY\":" << o.rotation_deg.y << ",\"rotZ\":" << o.rotation_deg.z << ","
           << "\"scaleX\":" << o.scale.x << ",\"scaleY\":" << o.scale.y << ",\"scaleZ\":" << o.scale.z << ","
           << "\"sizeX\":" << sz.x << ",\"sizeY\":" << sz.y << ",\"sizeZ\":" << sz.z
           << "}";
    }
    ss << "],\"groups\":[";
    const auto& grps = eng().scene.groups();
    for (std::size_t i = 0; i < grps.size(); ++i) {
        const auto& g = grps[i];
        if (i > 0) ss << ",";
        ss << "{"
           << "\"id\":" << g.id << ","
           << "\"name\":\"" << json_esc(g.name) << "\","
           << "\"visible\":" << (g.visible ? "true" : "false") << ","
           << "\"collapsed\":" << (g.collapsed ? "true" : "false") << ","
           << "\"count\":" << eng().scene.group_member_ids(g.id).size()
           << "}";
    }
    ss << "]}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeDeleteSelected(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.remove_selected(true) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeDeleteObject(JNIEnv*, jclass, jlong id) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.remove_object(static_cast<uint64_t>(id), true) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeClearScene(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().scene.clear_all(true);
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeSelectObject(JNIEnv*, jclass, jlong id, jboolean secondary) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    if (secondary != JNI_FALSE) eng().scene.set_secondary(static_cast<uint64_t>(id));
    else eng().scene.set_selected(static_cast<uint64_t>(id));
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeToggleSelectObject(JNIEnv*, jclass, jlong id) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().scene.toggle_selected(static_cast<uint64_t>(id));
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeSelectAll(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().scene.select_all(true, false);
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeClearSelection(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().scene.clear_selection();
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeToggleVisible(JNIEnv*, jclass, jlong id) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* o = eng().scene.find(static_cast<uint64_t>(id));
    if (!o) return JNI_FALSE;
    o->visible = !o->visible;
    return o->visible ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jlong JNICALL Java_com_sandyr6_android_NativeEngine_nativeGroupSelected(JNIEnv* env, jclass, jstring jname) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string name;
    if (jname) {
        const char* c = env->GetStringUTFChars(jname, nullptr);
        if (c) {
            name = c;
            env->ReleaseStringUTFChars(jname, c);
        }
    }
    return static_cast<jlong>(eng().scene.group_selected(name, true));
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeUngroup(JNIEnv*, jclass, jlong gid) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.ungroup(static_cast<uint64_t>(gid), true) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeUngroupSelected(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.ungroup_selected(true) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeSelectGroup(JNIEnv*, jclass, jlong gid, jboolean additive) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().scene.select_group(static_cast<uint64_t>(gid), additive != JNI_FALSE);
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeSetGroupVisible(JNIEnv*, jclass, jlong gid, jboolean visible) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.set_group_visible(static_cast<uint64_t>(gid), visible != JNI_FALSE, false) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeRenameGroup(JNIEnv* env, jclass, jlong gid, jstring jname) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string name;
    if (jname) {
        const char* c = env->GetStringUTFChars(jname, nullptr);
        if (c) {
            name = c;
            env->ReleaseStringUTFChars(jname, c);
        }
    }
    return eng().scene.rename_group(static_cast<uint64_t>(gid), name, true) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeAssignObjectGroup(JNIEnv*, jclass, jlong objId, jlong targetGroupId) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.assign_object_to_group(static_cast<uint64_t>(objId), static_cast<uint64_t>(targetGroupId), true)
               ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeMoveObjectOrder(JNIEnv*, jclass, jlong objId, jint delta) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.move_object_in_order(static_cast<uint64_t>(objId), static_cast<int>(delta), true)
               ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeMoveGroupOrder(JNIEnv*, jclass, jlong gid, jint delta) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.move_group_in_order(static_cast<uint64_t>(gid), static_cast<int>(delta), true)
               ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jlong JNICALL Java_com_sandyr6_android_NativeEngine_nativeAddPrimitive(
    JNIEnv*, jclass, jint kind, jfloat xMm, jfloat yMm, jfloat zMm)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    sandyr6::Mesh m;
    std::string name = "Box";
    const float sx = std::max(1.0f, xMm);
    const float sy = std::max(1.0f, yMm);
    const float sz = std::max(1.0f, zMm);
    switch (kind) {
    case 0: name = "Box";      m = sandyr6::make_box(sx, sy, sz, 2, 2, 2); break;
    case 1: name = "Cylinder"; m = sandyr6::make_cylinder(0.5f * std::min(sx, sy), sz, 36); break;
    case 2: name = "Cone";     m = sandyr6::make_cone(0.5f * std::min(sx, sy), 0.0f, sz, 36); break;
    case 3: name = "Sphere";   m = sandyr6::make_sphere(0.5f * std::min({sx, sy, sz}), 20, 36); break;
    case 4: name = "Torus";    m = sandyr6::make_torus(0.35f * std::min(sx, sy), 0.15f * std::min(sx, sy), 36, 20); break;
    case 5: name = "Tube";     m = sandyr6::make_tube(0.5f * std::min(sx, sy), 0.30f * std::min(sx, sy), sz, 36); break;
    case 6: name = "Plate";    m = sandyr6::make_plate(sx, sy, std::min(sz, 10.0f), 4, 4); break;
    case 7: {
        auto bp = sandyr6::make_bolt_preset(sandyr6::BoltPreset::M6, sandyr6::BoltPartKind::Bolt, sandyr6::BoltResinFit::StandardUV);
        name = sandyr6::format_bolt_object_name(bp);
        m = sandyr6::make_bolt(bp);
        break;
    }
    default: {
        auto bp = sandyr6::make_bolt_preset(sandyr6::BoltPreset::M6, sandyr6::BoltPartKind::ThreadCutter, sandyr6::BoltResinFit::StandardUV);
        name = sandyr6::format_bolt_object_name(bp);
        m = sandyr6::make_bolt(bp);
        break;
    }
    }
    return static_cast<jlong>(eng().scene.add_object(name, std::move(m), true));
}

JNIEXPORT jlong JNICALL Java_com_sandyr6_android_NativeEngine_nativeAddBolt(
    JNIEnv*, jclass,
    jint partKind, jint headType, jint preset, jint resinFit,
    jfloat majorMm, jfloat pitchMm, jfloat threadLenMm, jfloat shankLenMm,
    jfloat clearanceMm, jint segments)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto kind = static_cast<sandyr6::BoltPartKind>(std::clamp(static_cast<int>(partKind), 0, 2));
    auto rfit = static_cast<sandyr6::BoltResinFit>(std::clamp(static_cast<int>(resinFit), 0, 4));
    auto pr   = static_cast<sandyr6::BoltPreset>(std::clamp(static_cast<int>(preset), 0, 8));
    sandyr6::BoltParams bp = sandyr6::make_bolt_preset(pr, kind, rfit);
    bp.head_type = static_cast<sandyr6::BoltHeadType>(std::clamp(static_cast<int>(headType), 0, 4));
    if (majorMm > 1.5f) bp.major_diameter_mm = majorMm;
    if (pitchMm > 0.3f) bp.pitch_mm = pitchMm;
    if (threadLenMm > 1.0f) bp.thread_length_mm = threadLenMm;
    if (shankLenMm >= 0.0f) bp.shank_length_mm = shankLenMm;
    if (rfit == sandyr6::BoltResinFit::Custom) bp.clearance_mm = clearanceMm;
    if (segments >= 18) bp.segments = segments;
    sandyr6::Mesh m = sandyr6::make_bolt(bp);
    return static_cast<jlong>(eng().scene.add_object(sandyr6::format_bolt_object_name(bp), std::move(m), true));
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeSetSelectedTransform(
    JNIEnv*, jclass,
    jfloat px, jfloat py, jfloat pz,
    jfloat rx, jfloat ry, jfloat rz,
    jfloat sx, jfloat sy, jfloat sz)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* o = eng().scene.selected();
    if (!o || o->locked) return JNI_FALSE;
    eng().scene.push_undo_state("Transform");
    const float dx = px - o->position.x;
    const float dy = py - o->position.y;
    o->position = {px, py, pz};
    o->rotation_deg = {rx, ry, rz};
    o->scale = {std::max(0.01f, sx), std::max(0.01f, sy), std::max(0.01f, sz)};
    if (std::fabs(dx) > 1e-4f || std::fabs(dy) > 1e-4f) {
        eng().scene.translate_supports_xy(o->id, dx, dy);
    }
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeResizeSelectedMm(
    JNIEnv*, jclass, jint axis, jfloat targetMm, jboolean uniform)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* o = eng().scene.selected();
    if (!o || o->locked) return JNI_FALSE;
    eng().scene.push_undo_state("Resize mm");
    return o->scale_to_size_mm(axis, targetMm, uniform != JNI_FALSE) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeDropSelectedToBed(JNIEnv* env, jclass, jboolean centerXY) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* o = eng().scene.selected();
    if (!o || o->locked) return env->NewStringUTF("Select an unlocked object first.");
    auto wb = o->world_aabb();
    if (!wb.valid()) return env->NewStringUTF("Empty mesh.");
    eng().scene.push_undo_state("Drop to Bed");
    const float dx = (centerXY != JNI_FALSE) ? -wb.center().x : 0.0f;
    const float dy = (centerXY != JNI_FALSE) ? -wb.center().y : 0.0f;
    o->position.x += dx;
    o->position.y += dy;
    o->position.z -= wb.min_pt.z;
    if (centerXY != JNI_FALSE) eng().scene.translate_supports_xy(o->id, dx, dy);
    return env->NewStringUTF("Dropped to build plate (Z=0).");
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeFitSelectedToHalotR6(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* o = eng().scene.selected();
    if (!o || o->locked) return env->NewStringUTF("Select an unlocked object first.");
    eng().scene.push_undo_state("Fit to Halot R6");
    o->fit_within_mm({sandyr6::HalotR6Profile::kDisplayWidthMm,
                      sandyr6::HalotR6Profile::kDisplayHeightMm,
                      sandyr6::HalotR6Profile::kMachineZMm}, 2.0f);
    auto wb = o->world_aabb();
    if (wb.valid()) {
        o->position.x -= wb.center().x;
        o->position.y -= wb.center().y;
        o->position.z -= wb.min_pt.z;
    }
    eng().viewport.frame_all();
    return env->NewStringUTF("Fitted to Halot R6 (82.6 x 130.6 x 160 mm).");
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeApplyTransformSelected(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* o = eng().scene.selected();
    if (!o || o->locked) return env->NewStringUTF("Select an unlocked object first.");
    eng().scene.push_undo_state("Bake Transform");
    sandyr6::apply_transform_to_mesh(o->mesh, o->world_matrix());
    o->position = {0.0f, 0.0f, 0.0f};
    o->rotation_deg = {0.0f, 0.0f, 0.0f};
    o->scale = {1.0f, 1.0f, 1.0f};
    return env->NewStringUTF("Baked transform into vertices (NEON).");
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeCopy(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.copy_selected() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeCut(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.cut_selected() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jlong JNICALL Java_com_sandyr6_android_NativeEngine_nativePaste(JNIEnv*, jclass, jboolean inPlace) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return static_cast<jlong>(eng().scene.paste(inPlace != JNI_FALSE));
}

JNIEXPORT jint JNICALL Java_com_sandyr6_android_NativeEngine_nativeDuplicateSelected(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return static_cast<jint>(eng().scene.duplicate_selected().size());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeAutoCopy(
    JNIEnv* env, jclass, jint mode, jint count, jint cols, jint rows, jfloat spacingMm)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    sandyr6::AutoCopyOptions opts;
    opts.mode = (mode == 1) ? sandyr6::AutoCopyMode::FixedCount
              : (mode == 2) ? sandyr6::AutoCopyMode::Grid
                            : sandyr6::AutoCopyMode::FillBuildPlate;
    opts.copy_count = std::clamp<int>(count, 1, 64);
    opts.grid_cols  = std::clamp<int>(cols, 1, 12);
    opts.grid_rows  = std::clamp<int>(rows, 1, 12);
    opts.spacing_mm = std::max(0.5f, spacingMm);
    opts.plate_width_mm = sandyr6::HalotR6Profile::kDisplayWidthMm;
    opts.plate_depth_mm = sandyr6::HalotR6Profile::kDisplayHeightMm;
    opts.support_settings = eng().support_settings;
    auto res = eng().scene.auto_copy_selected(opts);
    if (res.ok) eng().viewport.frame_all();
    return env->NewStringUTF(res.message.c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeAutoCopyFillPlate(JNIEnv* env, jclass, jfloat spacingMm) {
    return Java_com_sandyr6_android_NativeEngine_nativeAutoCopy(env, nullptr, 0, 3, 2, 2, spacingMm);
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeUndo(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.undo() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeRedo(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.redo() ? JNI_TRUE : JNI_FALSE;
}

// --- Morphs, Mesh Ops & CSG Booleans ---

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeApplyModifier(
    JNIEnv* env, jclass, jint modId, jint axis, jfloat param1, jfloat param2)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* o = eng().scene.selected();
    if (!o || o->locked) return env->NewStringUTF("Select an unlocked object first.");
    eng().scene.push_undo_state("Modifier");

    sandyr6::OpResult r{true, "Applied modifier."};
    switch (modId) {
    case 0:  r = sandyr6::subdivide_midpoint(o->mesh); break;
    case 1:  sandyr6::taper_mesh(o->mesh, axis, param1); r.message = "Applied Taper."; break;
    case 2:  sandyr6::twist_mesh(o->mesh, axis, param1); r.message = "Applied Twist."; break;
    case 3:  sandyr6::bend_mesh(o->mesh, axis, param1);  r.message = "Applied Bend."; break;
    case 4:  sandyr6::bulge_pinch_mesh(o->mesh, axis, param1); r.message = "Applied Bulge/Pinch."; break;
    case 5:  sandyr6::spherize_mesh(o->mesh, param1); r.message = "Applied Spherize."; break;
    case 6:  sandyr6::shear_mesh(o->mesh, axis, param1, param2); r.message = "Applied Shear."; break;
    case 7:  r = sandyr6::hollow_mesh(o->mesh, std::max(0.4f, param1)); break;
    case 8:  sandyr6::displace_wave_noise_mesh(o->mesh, param1, std::max(0.05f, param2), false, 42); r.message = "Applied Fluted Wave."; break;
    case 9:  r = sandyr6::radial_array_mesh(o->mesh, std::clamp<int>(static_cast<int>(param1), 2, 24), param2, axis); break;
    case 10: sandyr6::laplacian_smooth(o->mesh, std::clamp<int>(static_cast<int>(param1), 1, 10), 0.35f); r.message = "Applied Smooth."; break;
    case 11: sandyr6::offset_mesh_normals(o->mesh, param1); r.message = "Applied Normal Offset."; break;
    case 12: sandyr6::mirror_mesh(o->mesh, axis); r.message = "Mirrored mesh."; break;
    case 13: sandyr6::flip_normals(o->mesh); r.message = "Flipped normals."; break;
    case 14: r = sandyr6::repair_mesh(o->mesh); break;
    case 15: sandyr6::displace_wave_noise_mesh(o->mesh, param1, std::max(0.05f, param2), true, 42); r.message = "Applied Organic Noise."; break;
    case 16: r = sandyr6::planar_cut_mesh(o->mesh, axis, param1, param2 >= 0.0f, true); break;
    default: r = {false, "Unknown modifier."}; break;
    }
    if (!r.ok) eng().scene.undo();
    return env->NewStringUTF(r.message.c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeCsgBoolean(JNIEnv* env, jclass, jint opId) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* a = eng().scene.selected();
    auto* b = eng().scene.secondary();
    if (!a || !b || a->id == b->id) {
        return env->NewStringUTF("Select primary [A] and secondary [B] objects (use Scene tab [B] or Multi-Sel).");
    }
    auto op = (opId == 1) ? sandyr6::CsgOp::Subtract
            : (opId == 2) ? sandyr6::CsgOp::Intersect
                          : sandyr6::CsgOp::Union;
    sandyr6::Mesh out_mesh;
    auto r = sandyr6::csg_boolean(a->mesh, a->world_matrix(), b->mesh, b->world_matrix(), op, out_mesh);
    if (!r.ok) return env->NewStringUTF(r.message.c_str());

    const std::string op_lbl = (opId == 1) ? "Subtract" : (opId == 2) ? "Intersect" : "Union";
    eng().scene.push_undo_state("CSG " + op_lbl);
    a->visible = false;
    b->visible = false;
    eng().scene.add_object(a->name + "_" + op_lbl, std::move(out_mesh), false);
    return env->NewStringUTF(r.message.c_str());
}

// --- Chitubox-Style Supports & Anti-Snap Calculator ---

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeAutoSupportsCustom(
    JNIEnv* env, jclass, jint preset, jfloat zLiftMm, jfloat overhangDeg, jfloat densityPct,
    jfloat topDia, jfloat midDia, jfloat botDia, jboolean addRaft, jboolean bracing)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::vector<uint64_t> target_ids;
    for (uint64_t id : eng().scene.selected_ids()) {
        if (auto* t = eng().scene.resolve_support_target(id)) {
            if (std::find(target_ids.begin(), target_ids.end(), t->id) == target_ids.end()) {
                target_ids.push_back(t->id);
            }
        }
    }
    if (target_ids.empty()) {
        if (auto* t = eng().scene.resolve_support_target(eng().scene.selected_id())) {
            target_ids.push_back(t->id);
        }
    }
    if (target_ids.empty()) return env->NewStringUTF("Select a model first.");

    if (preset >= 0) {
        auto p = (preset == 0) ? sandyr6::SupportPreset::Light
               : (preset == 2) ? sandyr6::SupportPreset::Heavy
               : (preset == 3) ? sandyr6::SupportPreset::FineKeycap
                               : sandyr6::SupportPreset::Medium;
        eng().support_settings = sandyr6::SupportSettings::from_preset(p);
    } else {
        auto& s = eng().support_settings;
        s.z_lift_mm          = std::clamp(zLiftMm, 0.0f, 20.0f);
        s.overhang_angle_deg = std::clamp(overhangDeg, 15.0f, 80.0f);
        s.density_percent    = std::clamp(densityPct, 10.0f, 100.0f);
        s.top_diameter_mm    = std::clamp(topDia, 0.2f, 2.0f);
        s.mid_diameter_mm    = std::clamp(midDia, 0.5f, 4.0f);
        s.bottom_diameter_mm = std::clamp(botDia, 1.5f, 10.0f);
        s.add_raft           = (addRaft != JNI_FALSE);
        s.cross_bracing      = (bracing != JNI_FALSE);
    }

    eng().scene.push_undo_state("Auto Supports v3");
    sandyr6::AABB grp_wb;
    bool any_pins = false;
    for (uint64_t tid : target_ids) {
        if (auto* t = eng().scene.find(tid)) {
            grp_wb.expand(t->world_aabb());
            if (!t->support_pins.empty()) any_pins = true;
        }
    }
    if (grp_wb.valid() && grp_wb.min_pt.z < 0.25f && !any_pins && eng().support_settings.z_lift_mm > 0.1f) {
        float dz = eng().support_settings.z_lift_mm - grp_wb.min_pt.z;
        for (uint64_t tid : target_ids) {
            if (auto* t = eng().scene.find(tid)) t->position.z += dz;
        }
    }

    std::size_t total_pins = 0, total_y = 0, total_healed = 0, total_rem = 0, total_braces = 0;
    std::string warn_acc;
    for (uint64_t tid : target_ids) {
        auto* target = eng().scene.find(tid);
        if (!target) continue;
        std::vector<std::pair<const sandyr6::Mesh*, sandyr6::Mat4>> siblings;
        for (const auto& other : eng().scene.objects()) {
            if (other.id == tid || other.is_support_mesh || !other.visible || other.mesh.empty()) continue;
            bool in_sel = (std::find(target_ids.begin(), target_ids.end(), other.id) != target_ids.end());
            bool same_grp = (target->group_id != 0 && other.group_id == target->group_id);
            if (in_sel || same_grp) siblings.emplace_back(&other.mesh, other.world_matrix());
        }
        auto gr = sandyr6::generate_auto_supports(
            target->mesh, target->world_matrix(), eng().support_settings,
            target->support_pins, eng().scene.next_pin_id(), true, siblings);
        total_pins += gr.pins_placed;
        total_y += gr.y_branches_merged;
        total_healed += gr.slice_islands_healed;
        total_rem += gr.remaining_slice_islands;
        if (!gr.warning_message.empty()) {
            if (!warn_acc.empty()) warn_acc += " ";
            warn_acc += gr.warning_message;
        }
        sandyr6::SupportGenResult mr;
        eng().scene.sync_support_mesh_for(tid, eng().support_settings, &mr);
        total_braces += mr.braces_added;
    }

    std::string out = "v3 Supports: " + std::to_string(total_pins) + " pins (" +
                      std::to_string(total_y) + " Y-merged, " +
                      std::to_string(total_braces) + " braces, " +
                      std::to_string(total_healed) + " healed, " +
                      std::to_string(total_rem) + " remaining).";
    if (!warn_acc.empty()) out += " " + warn_acc;
    return env->NewStringUTF(out.c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeAutoSupports(JNIEnv* env, jclass, jint preset) {
    return Java_com_sandyr6_android_NativeEngine_nativeAutoSupportsCustom(
        env, nullptr, preset, 5.0f, 45.0f, 50.0f, 0.5f, 1.2f, 4.2f, JNI_FALSE, JNI_TRUE);
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeClearSupportsSelected(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* target = eng().scene.resolve_support_target(eng().scene.selected_id());
    if (!target) return env->NewStringUTF("Select a model first.");
    eng().scene.push_undo_state("Clear Supports");
    target->support_pins.clear();
    eng().scene.sync_support_mesh_for(target->id, eng().support_settings);
    return env->NewStringUTF("Cleared all supports for selected model.");
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeCopySupportsStandalone(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    uint64_t nid = eng().scene.copy_supports_as_standalone(eng().scene.selected_id(), true);
    if (nid == 0) return env->NewStringUTF("Select a supported model first.");
    const auto* obj = eng().scene.find(nid);
    std::string msg = "Copied supports as standalone object (" +
                      std::to_string(obj ? obj->mesh.triangle_count() : 0) + " tris)";
    return env->NewStringUTF(msg.c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeMergeAndRepairSelected(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    uint64_t mid = 0;
    auto r = eng().scene.merge_and_repair_selected(mid, true, true);
    return env->NewStringUTF(r.message.c_str());
}

JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeTapManualSupport(
    JNIEnv*, jclass, jfloat x, jfloat y, jboolean deleteMode)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    if (deleteMode != JNI_FALSE) {
        return eng().viewport.tap_delete_support(x, y, eng().support_settings) ? JNI_TRUE : JNI_FALSE;
    }
    return eng().viewport.tap_add_support(x, y, eng().support_settings) ? JNI_TRUE : JNI_FALSE;
}

// --- STL / Blender OBJ I/O & Halot R6 Slicer ---

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeImportModel(JNIEnv* env, jclass, jstring jpath) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    if (path.size() >= 4 && (path.ends_with(".obj") || path.ends_with(".OBJ"))) {
        std::vector<sandyr6::ObjComponent> comps;
        auto r = sandyr6::load_obj_file(path, comps, {});
        if (!r.ok) return env->NewStringUTF(("Error: " + r.error).c_str());
        eng().scene.push_undo_state("Import OBJ");
        for (auto& c : comps) eng().scene.add_object(c.name, std::move(c.mesh), false);
        eng().viewport.frame_all();
        return env->NewStringUTF(("Imported OBJ (" + std::to_string(r.component_count) + " components, " +
                                  std::to_string(r.output_triangles) + " tris)").c_str());
    }
    sandyr6::Mesh m;
    auto r = sandyr6::load_stl_file(path, m, true);
    if (!r.ok) return env->NewStringUTF(("Error: " + r.error).c_str());
    eng().scene.add_object("Imported STL", std::move(m), true);
    eng().viewport.frame_all();
    return env->NewStringUTF(("Imported STL (" + std::to_string(r.raw_triangles) + " tris)").c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeExportStl(JNIEnv* env, jclass, jstring jpath) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    std::vector<const sandyr6::Mesh*> meshes;
    std::vector<sandyr6::Mat4> mats;
    for (const auto& o : eng().scene.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    sandyr6::Mesh merged;
    auto mr = sandyr6::merge_meshes(meshes, mats, merged);
    if (!mr.ok) return env->NewStringUTF(("Error: " + mr.message).c_str());
    auto sr = sandyr6::save_stl_file(path, merged, sandyr6::StlFormat::Binary);
    if (!sr.ok) return env->NewStringUTF(("Error: " + sr.error).c_str());
    return env->NewStringUTF(("Saved Binary STL (" + std::to_string(sr.raw_triangles) + " tris)").c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeExportObj(JNIEnv* env, jclass, jstring jpath) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    std::vector<std::string> names;
    std::vector<const sandyr6::Mesh*> meshes;
    std::vector<sandyr6::Mat4> mats;
    for (const auto& o : eng().scene.objects()) {
        if (o.visible && !o.mesh.empty()) {
            names.push_back(o.name);
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    if (meshes.empty()) return env->NewStringUTF("Error: No visible objects to save.");
    auto r = sandyr6::save_obj_file(path, names, meshes, mats, false);
    if (!r.ok) return env->NewStringUTF(("Error: " + r.error).c_str());
    return env->NewStringUTF(("Saved Blender OBJ (" + std::to_string(r.component_count) + " parts, " +
                              std::to_string(r.output_triangles) + " tris)").c_str());
}

JNIEXPORT jint JNICALL Java_com_sandyr6_android_NativeEngine_nativeCountSelectionAttachedSupports(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return static_cast<jint>(sandyr6::count_selection_attached_supports(eng().scene));
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeExportSelectedStl(
    JNIEnv* env, jclass, jstring jpath, jboolean includeAttachedSupports)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    auto objs = sandyr6::collect_scene_export_objects(eng().scene, true, includeAttachedSupports != JNI_FALSE);
    if (objs.empty()) return env->NewStringUTF("Error: Select one or more objects first.");
    std::vector<const sandyr6::Mesh*> meshes;
    std::vector<sandyr6::Mat4> mats;
    for (const auto* o : objs) {
        meshes.push_back(&o->mesh);
        mats.push_back(o->world_matrix());
    }
    sandyr6::StlIoResult sr;
    if (meshes.size() == 1) {
        sr = sandyr6::save_stl_file(path, *meshes[0], sandyr6::StlFormat::Binary, &mats[0], objs[0]->name);
    } else {
        sandyr6::Mesh merged;
        auto mr = sandyr6::merge_meshes(meshes, mats, merged);
        if (!mr.ok) return env->NewStringUTF(("Error: " + mr.message).c_str());
        sr = sandyr6::save_stl_file(path, merged, sandyr6::StlFormat::Binary);
    }
    if (!sr.ok) return env->NewStringUTF(("Error: " + sr.error).c_str());
    return env->NewStringUTF(("Saved Selected STL (" + std::to_string(objs.size()) + " obj, " +
                              std::to_string(sr.raw_triangles) + " tris)").c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeExportSelectedObj(
    JNIEnv* env, jclass, jstring jpath, jboolean includeAttachedSupports)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    auto objs = sandyr6::collect_scene_export_objects(eng().scene, true, includeAttachedSupports != JNI_FALSE);
    if (objs.empty()) return env->NewStringUTF("Error: Select one or more objects first.");
    std::vector<std::string> names;
    std::vector<const sandyr6::Mesh*> meshes;
    std::vector<sandyr6::Mat4> mats;
    for (const auto* o : objs) {
        names.push_back(o->name);
        meshes.push_back(&o->mesh);
        mats.push_back(o->world_matrix());
    }
    auto r = sandyr6::save_obj_file(path, names, meshes, mats, false);
    if (!r.ok) return env->NewStringUTF(("Error: " + r.error).c_str());
    return env->NewStringUTF(("Saved Selected OBJ (" + std::to_string(r.component_count) + " parts, " +
                              std::to_string(r.output_triangles) + " tris)").c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeSaveProjectSr6(
    JNIEnv* env, jclass, jstring jpath, jstring jsettingsJson)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    std::string json = jstr_to_std(env, jsettingsJson);
    sandyr6::ProjectSettings ps;
    if (sandyr6::parse_project_settings_json(json, ps)) {
        eng().slice_settings = ps.slice;
        eng().support_settings = ps.supports;
    }
    auto res = sandyr6::save_sr6_project_raw_json(path, eng().scene, json);
    if (!res.ok) return env->NewStringUTF(("Error: " + res.message).c_str());
    return env->NewStringUTF(res.message.c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeLoadProjectSr6(
    JNIEnv* env, jclass, jstring jpath)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    std::string raw_json;
    auto res = sandyr6::load_sr6_project_raw_json(path, eng().scene, raw_json);
    if (!res.ok) {
        std::string err = "{\"ok\":false,\"message\":\"" + json_esc(res.message) + "\"}";
        return env->NewStringUTF(err.c_str());
    }
    sandyr6::ProjectSettings ps;
    if (sandyr6::parse_project_settings_json(raw_json, ps)) {
        eng().slice_settings = ps.slice;
        eng().support_settings = ps.supports;
        eng().viewport.set_uv_sim_visible(ps.uv_sim.show_overlay);
    }
    eng().viewport.frame_all();
    std::string out = "{\"ok\":true,\"message\":\"" + json_esc(res.message) + "\",\"settings\":" +
                      (raw_json.empty() ? "{}" : raw_json) + "}";
    return env->NewStringUTF(out.c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeSliceHalotR6Full(
    JNIEnv* env, jclass, jstring jOutPath, jfloat layerH, jfloat expS, jfloat botExpS,
    jint botLayers, jfloat lightOffS, jfloat liftH, jfloat liftSpd)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string out_path = jstr_to_std(env, jOutPath);
    std::vector<const sandyr6::Mesh*> meshes;
    std::vector<sandyr6::Mat4> mats;
    for (const auto& o : eng().scene.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    eng().slice_settings.layer_height_mm    = std::clamp(layerH, 0.01f, 0.20f);
    eng().slice_settings.normal_exposure_s  = std::clamp(expS, 0.3f, 30.0f);
    eng().slice_settings.bottom_exposure_s  = std::clamp(botExpS, 5.0f, 120.0f);
    eng().slice_settings.bottom_layer_count = static_cast<uint32_t>(std::clamp<int>(botLayers, 0, 20));
    eng().slice_settings.light_off_delay_s  = std::clamp(lightOffS, 0.0f, 20.0f);
    eng().slice_settings.lift_height_mm     = std::clamp(liftH, 2.0f, 20.0f);
    eng().slice_settings.lift_speed_mm_m    = std::clamp(liftSpd, 20.0f, 300.0f);

    sandyr6::SlicedJob job;
    auto sr = sandyr6::slice_meshes_for_halot_r6(meshes, mats, eng().slice_settings, job);
    if (!sr.ok) return env->NewStringUTF(("Error: " + sr.message).c_str());
    auto wr = sandyr6::write_cxdlpv4_file(out_path, job);
    return env->NewStringUTF(wr.message.c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeSliceHalotR6(
    JNIEnv* env, jclass, jstring jOutPath, jfloat layerH, jfloat expS, jfloat botExpS, jint botLayers)
{
    return Java_com_sandyr6_android_NativeEngine_nativeSliceHalotR6Full(
        env, nullptr, jOutPath, layerH, expS, botExpS, botLayers,
        eng().slice_settings.light_off_delay_s,
        eng().slice_settings.lift_height_mm,
        eng().slice_settings.lift_speed_mm_m);
}

// --- Expanded Estimate, Anti-Snap Supports & Structural Strength JSON Calculators ---

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeGetPrintEstimateJson(
    JNIEnv* env, jclass, jfloat layerH, jfloat expS, jfloat botExpS, jint botLayers,
    jfloat lightOffS, jfloat liftH, jfloat liftSpd, jfloat densityGml, jfloat costPerLiter)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto cfg = eng().slice_settings;
    if (layerH > 0.005f) cfg.layer_height_mm = std::clamp(layerH, 0.01f, 0.20f);
    if (expS > 0.1f)     cfg.normal_exposure_s = expS;
    if (botExpS > 0.5f)  cfg.bottom_exposure_s = botExpS;
    if (botLayers >= 0)  cfg.bottom_layer_count = static_cast<uint32_t>(botLayers);
    if (lightOffS >= 0.0f) cfg.light_off_delay_s = lightOffS;
    if (liftH > 0.5f)    cfg.lift_height_mm = liftH;
    if (liftSpd > 5.0f)  cfg.lift_speed_mm_m = liftSpd;
    if (densityGml > 0.5f) cfg.resin_density_g_ml = densityGml;
    if (costPerLiter >= 0.0f) cfg.resin_cost_per_liter = costPerLiter;

    std::vector<const sandyr6::Mesh*> meshes;
    std::vector<sandyr6::Mat4> mats;
    std::vector<bool> is_sup;
    for (const auto& o : eng().scene.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
            is_sup.push_back(o.is_support_mesh);
        }
    }
    auto est = sandyr6::estimate_halot_r6_print(meshes, mats, is_sup, cfg);

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{"
       << "\"hasGeometry\":" << (est.has_geometry ? "true" : "false") << ","
       << "\"fitsHalotR6\":" << (est.fits_halot_r6 ? "true" : "false") << ","
       << "\"sizeX\":" << est.size_mm.x << ",\"sizeY\":" << est.size_mm.y << ",\"sizeZ\":" << est.size_mm.z << ","
       << "\"totalLayers\":" << est.total_layers << ","
       << "\"bottomLayers\":" << est.bottom_layers << ","
       << "\"normalLayers\":" << est.normal_layers << ","
       << "\"bottomExpS\":" << est.bottom_exposure_total_s << ","
       << "\"normalExpS\":" << est.normal_exposure_total_s << ","
       << "\"lightOffS\":" << est.light_off_total_s << ","
       << "\"zMotionS\":" << est.z_motion_total_s << ","
       << "\"totalTimeS\":" << est.total_print_time_s << ","
       << "\"modelMl\":" << est.model_volume_ml << ","
       << "\"supportMl\":" << est.support_volume_ml << ","
       << "\"washLossMl\":" << est.wash_loss_ml << ","
       << "\"totalMl\":" << est.total_resin_ml << ","
       << "\"weightG\":" << est.total_weight_g << ","
       << "\"cost\":" << est.estimated_cost << ","
       << "\"bottlePct\":" << est.bottle_percent
       << "}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEstimateResinExposureJson(
    JNIEnv* env, jclass, jint resinType, jfloat densityGml, jint pigment,
    jfloat layerH, jfloat tempC, jfloat uvMw, jboolean applyToSlicer)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    sandyr6::ResinExposureInput in;
    in.resin_type = static_cast<sandyr6::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.pigment    = static_cast<sandyr6::ResinPigment>(std::clamp<int>(pigment, 0, 3));
    in.resin_density_g_ml = (densityGml > 0.5f)
        ? densityGml
        : sandyr6::get_resin_chemistry_profile(in.resin_type).ref_density_g_ml;
    in.layer_height_mm     = std::clamp(layerH, 0.01f, 0.20f);
    in.ambient_temp_c      = std::clamp(tempC, 12.0f, 38.0f);
    in.uv_intensity_mw_cm2 = std::clamp(uvMw, 2.0f, 12.0f);
    auto sb = eng().scene.scene_bounds();
    if (sb.valid()) in.model_footprint_mm2 = sb.size().x * sb.size().y;

    auto e = sandyr6::estimate_resin_exposure(in);
    if (applyToSlicer != JNI_FALSE) {
        eng().slice_settings.layer_height_mm    = in.layer_height_mm;
        eng().slice_settings.resin_density_g_ml = in.resin_density_g_ml;
        eng().slice_settings.normal_exposure_s  = e.recommended_normal_exposure_s;
        eng().slice_settings.bottom_exposure_s  = e.recommended_bottom_exposure_s;
        eng().slice_settings.bottom_layer_count = e.recommended_bottom_layers;
        eng().slice_settings.light_off_delay_s  = e.recommended_light_off_s;
        eng().slice_settings.lift_height_mm     = e.recommended_lift_height_mm;
        eng().slice_settings.lift_speed_mm_m    = e.recommended_lift_speed_mm_m;
    }

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{"
       << "\"resinName\":\"" << json_esc(sandyr6::get_resin_chemistry_profile(in.resin_type).name) << "\","
       << "\"density\":" << in.resin_density_g_ml << ","
       << "\"normalExpS\":" << e.recommended_normal_exposure_s << ","
       << "\"bottomExpS\":" << e.recommended_bottom_exposure_s << ","
       << "\"bottomLayers\":" << e.recommended_bottom_layers << ","
       << "\"lightOffS\":" << e.recommended_light_off_s << ","
       << "\"liftHeightMm\":" << e.recommended_lift_height_mm << ","
       << "\"liftSpeedMmM\":" << e.recommended_lift_speed_mm_m << ","
       << "\"ec\":" << e.effective_ec_mj_cm2 << ","
       << "\"dp\":" << e.effective_dp_mm << ","
       << "\"advice\":\"" << json_esc(e.advice) << "\""
       << "}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEstimateResinExposureV2Json(
    JNIEnv* env, jclass,
    jint crealityPreset, jint resinType,
    jboolean blendEnabled,
    jint b1Preset, jfloat b1Pct,
    jint b2Preset, jfloat b2Pct,
    jint b3Preset, jfloat b3Pct,
    jfloat densityGml, jint pigment, jfloat layerH,
    jfloat tempC, jfloat humidityPct, jfloat uvMw,
    jint vatFilm, jint fepAgePrints, jint lcdAgeHours,
    jboolean applyToSlicer)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    sandyr6::ResinExposureInput in;
    in.resin_type = static_cast<sandyr6::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.creality_preset = static_cast<sandyr6::CrealityResinPreset>(
        std::clamp<int>(crealityPreset, 0, sandyr6::kCrealityResinPresetCount - 1));
    if (blendEnabled != JNI_FALSE) {
        if (b1Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b1Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b1Pct});
        if (b2Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b2Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b2Pct});
        if (b3Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b3Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b3Pct});
    }
    in.pigment = static_cast<sandyr6::ResinPigment>(std::clamp<int>(pigment, 0, 3));
    if (in.resin_blend.empty() && in.creality_preset == sandyr6::CrealityResinPreset::GenericFromResinType && densityGml > 0.5f) {
        in.resin_density_g_ml = std::clamp(densityGml, 0.80f, 2.50f);
    }
    in.layer_height_mm = std::clamp(layerH, 0.01f, 0.20f);
    in.ambient_temp_c = std::clamp(tempC, 10.0f, 40.0f);
    in.room_humidity_pct = std::clamp(humidityPct, 20.0f, 90.0f);
    in.uv_intensity_mw_cm2 = std::clamp(uvMw, 1.0f, 20.0f);
    in.vat_film = static_cast<sandyr6::VatFilmType>(std::clamp<int>(vatFilm, 0, 3));
    in.fep_age_prints = std::clamp<int>(fepAgePrints, 0, 250);
    in.lcd_age_hours = std::clamp<int>(lcdAgeHours, 0, 3000);
    auto sb = eng().scene.scene_bounds();
    if (sb.valid()) { auto sz = sb.size(); in.model_footprint_mm2 = sz.x * sz.y; }

    auto e = sandyr6::estimate_resin_exposure(in);
    if (applyToSlicer != JNI_FALSE) {
        eng().slice_settings.layer_height_mm        = in.layer_height_mm;
        eng().slice_settings.normal_exposure_s      = e.recommended_normal_exposure_s;
        eng().slice_settings.bottom_exposure_s      = e.recommended_bottom_exposure_s;
        eng().slice_settings.bottom_layer_count     = e.recommended_bottom_layers;
        eng().slice_settings.light_off_delay_s      = e.recommended_light_off_s;
        eng().slice_settings.lift_height_mm         = e.recommended_lift_height_mm;
        eng().slice_settings.bottom_lift_height_mm  = e.recommended_bot_lift_height_mm;
        eng().slice_settings.lift_speed_mm_m        = e.recommended_lift_speed_mm_m;
        eng().slice_settings.bottom_lift_speed_mm_m = e.recommended_bot_lift_speed_m;
        eng().slice_settings.retract_speed_mm_m     = e.recommended_retract_speed_mm_m;
        eng().slice_settings.resin_density_g_ml     = e.effective_density_g_ml;
    }

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{"
       << "\"resinName\":\"" << json_esc(e.effective_blend_summary) << "\","
       << "\"density\":" << e.effective_density_g_ml << ","
       << "\"viscMpaS\":" << e.effective_viscosity_mpa_s << ","
       << "\"effUvMw\":" << e.effective_uv_mw_cm2 << ","
       << "\"normalExpS\":" << e.recommended_normal_exposure_s << ","
       << "\"bottomExpS\":" << e.recommended_bottom_exposure_s << ","
       << "\"bottomLayers\":" << e.recommended_bottom_layers << ","
       << "\"lightOffS\":" << e.recommended_light_off_s << ","
       << "\"liftHeightMm\":" << e.recommended_lift_height_mm << ","
       << "\"liftSpeedMmM\":" << e.recommended_lift_speed_mm_m << ","
       << "\"ec\":" << e.effective_ec_mj_cm2 << ","
       << "\"dp\":" << e.effective_dp_mm << ","
       << "\"advice\":\"" << json_esc(e.advice) << "\""
       << "}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEstimateResinExposure(
    JNIEnv* env, jclass, jint resinType, jfloat densityGml, jint pigment, jfloat layerH)
{
    return Java_com_sandyr6_android_NativeEngine_nativeEstimateResinExposureJson(
        env, nullptr, resinType, densityGml, pigment, layerH, 24.0f, 5.0f, JNI_TRUE);
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEstimateSupportThicknessV2Json(
    JNIEnv* env, jclass,
    jint crealityPreset, jint resinType,
    jboolean blendEnabled,
    jint b1Preset, jfloat b1Pct,
    jint b2Preset, jfloat b2Pct,
    jint b3Preset, jfloat b3Pct,
    jfloat roomTempC, jfloat humidityPct,
    jint vatFilm, jint fepAgePrints,
    jint pigment, jint cavityType,
    jfloat tiltDeg, jfloat expMarginPct,
    jboolean applyToSelected)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    sandyr6::SupportThicknessInput in;
    in.resin_type = static_cast<sandyr6::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.creality_preset = static_cast<sandyr6::CrealityResinPreset>(
        std::clamp<int>(crealityPreset, 0, sandyr6::kCrealityResinPresetCount - 1));
    if (blendEnabled != JNI_FALSE) {
        if (b1Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b1Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b1Pct});
        if (b2Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b2Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b2Pct});
        if (b3Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b3Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b3Pct});
    }
    in.room_temp_c = std::clamp(roomTempC, 10.0f, 38.0f);
    in.room_humidity_pct = std::clamp(humidityPct, 20.0f, 90.0f);
    in.vat_film = static_cast<sandyr6::VatFilmType>(std::clamp<int>(vatFilm, 0, 3));
    in.fep_age_prints = std::clamp<int>(fepAgePrints, 0, 250);
    in.pigment = static_cast<sandyr6::ResinPigment>(std::clamp<int>(pigment, 0, 3));
    in.cavity_type = static_cast<sandyr6::ModelCavityType>(std::clamp<int>(cavityType, 0, 2));
    in.model_tilt_deg = std::clamp(tiltDeg, 0.0f, 60.0f);
    in.exposure_margin_pct = std::clamp(expMarginPct, -25.0f, 25.0f);
    in.layer_height_mm = eng().slice_settings.layer_height_mm;
    in.active_lift_speed_mm_m = eng().slice_settings.lift_speed_mm_m;
    in.active_light_off_s = eng().slice_settings.light_off_delay_s;

    auto* target = eng().scene.resolve_support_target(eng().scene.selected_id());
    if (target && !target->mesh.empty()) {
        auto wb = target->world_aabb();
        auto sz = wb.size();
        double det3 = std::fabs(static_cast<double>(target->world_matrix().determinant_3x3()));
        double vol_ml = (std::fabs(target->mesh.last_metrics.signed_volume_mm3) * det3) / 1000.0;
        in.model_footprint_mm2 = std::max(25.0f, sz.x * sz.y * 0.75f);
        in.model_volume_ml = std::max(0.5f, static_cast<float>(vol_ml));
        in.model_height_mm = std::max(5.0f, sz.z);
    }

    auto e = sandyr6::estimate_support_thickness(in);
    if (applyToSelected != JNI_FALSE) {
        eng().support_settings = e.recommended_settings;
        eng().slice_settings.lift_speed_mm_m        = e.recommended_lift_speed_mm_m;
        eng().slice_settings.bottom_lift_speed_mm_m = e.recommended_bot_lift_speed_m;
        eng().slice_settings.lift_height_mm         = e.recommended_lift_height_mm;
        eng().slice_settings.light_off_delay_s      = e.recommended_light_off_s;
        eng().slice_settings.resin_density_g_ml     = e.effective_density_g_ml;
        if (target && !target->support_pins.empty()) {
            eng().scene.push_undo_state("Apply Anti-Snap Support Thickness");
            sandyr6::apply_thickness_to_pins(target->support_pins, e.recommended_settings);
            eng().scene.sync_support_mesh_for(target->id, e.recommended_settings);
        }
    }

    const char* risk_str = (e.risk_level == sandyr6::SupportRiskLevel::Critical) ? "CRITICAL"
                         : (e.risk_level == sandyr6::SupportRiskLevel::High)     ? "HIGH"
                         : (e.risk_level == sandyr6::SupportRiskLevel::Moderate) ? "MODERATE" : "LOW";
    const auto& rs = e.recommended_settings;
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{"
       << "\"risk\":\"" << risk_str << "\","
       << "\"blendSummary\":\"" << json_esc(e.effective_blend_summary) << "\","
       << "\"dominantRisk\":\"" << json_esc(e.dominant_risk_factor) << "\","
       << "\"viscMpaS\":" << e.effective_viscosity_mpa_s << ","
       << "\"greenMpa\":" << e.effective_green_mpa << ","
       << "\"density\":" << e.effective_density_g_ml << ","
       << "\"safetyFactor\":" << e.target_safety_factor << ","
       << "\"peelMult\":" << e.viscosity_peel_multiplier << ","
       << "\"peelForceN\":" << e.estimated_peel_force_n << ","
       << "\"tipCapN\":" << e.single_tip_capacity_n << ","
       << "\"minPins\":" << e.min_recommended_pins << ","
       << "\"tipDia\":" << rs.top_diameter_mm << ","
       << "\"contactDepth\":" << rs.contact_depth_mm << ","
       << "\"midDia\":" << rs.mid_diameter_mm << ","
       << "\"botDia\":" << rs.bottom_diameter_mm << ","
       << "\"densityPct\":" << rs.density_percent << ","
       << "\"addRaft\":" << (rs.add_raft ? "true" : "false") << ","
       << "\"liftH\":" << e.recommended_lift_height_mm << ","
       << "\"liftSpd\":" << e.recommended_lift_speed_mm_m << ","
       << "\"lightOff\":" << e.recommended_light_off_s << ","
       << "\"advice\":\"" << json_esc(e.advice) << "\""
       << "}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEstimateSupportThicknessJson(
    JNIEnv* env, jclass, jint resinType, jfloat roomTempC, jint vatFilm, jboolean applyToSelected)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    sandyr6::SupportThicknessInput in;
    in.resin_type = static_cast<sandyr6::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.room_temp_c = std::clamp(roomTempC, 10.0f, 38.0f);
    in.vat_film = static_cast<sandyr6::VatFilmType>(std::clamp<int>(vatFilm, 0, 3));
    in.resin_density_g_ml = eng().slice_settings.resin_density_g_ml;

    auto* target = eng().scene.resolve_support_target(eng().scene.selected_id());
    if (target && !target->mesh.empty()) {
        auto wb = target->world_aabb();
        auto sz = wb.size();
        double det3 = std::fabs(static_cast<double>(target->world_matrix().determinant_3x3()));
        double vol_ml = (std::fabs(target->mesh.last_metrics.signed_volume_mm3) * det3) / 1000.0;
        in.model_footprint_mm2 = std::max(25.0f, sz.x * sz.y * 0.75f);
        in.model_volume_ml = std::max(0.5f, static_cast<float>(vol_ml));
        in.model_height_mm = std::max(5.0f, sz.z);
    }

    auto e = sandyr6::estimate_support_thickness(in);
    if (applyToSelected != JNI_FALSE) {
        eng().support_settings = e.recommended_settings;
        eng().slice_settings.lift_speed_mm_m        = e.recommended_lift_speed_mm_m;
        eng().slice_settings.bottom_lift_speed_mm_m = e.recommended_bot_lift_speed_m;
        eng().slice_settings.lift_height_mm         = e.recommended_lift_height_mm;
        eng().slice_settings.light_off_delay_s      = e.recommended_light_off_s;
        if (target && !target->support_pins.empty()) {
            eng().scene.push_undo_state("Apply Anti-Snap Support Thickness");
            sandyr6::apply_thickness_to_pins(target->support_pins, e.recommended_settings);
            eng().scene.sync_support_mesh_for(target->id, e.recommended_settings);
        }
    }

    const char* risk_str = (e.risk_level == sandyr6::SupportRiskLevel::Critical) ? "CRITICAL"
                         : (e.risk_level == sandyr6::SupportRiskLevel::High)     ? "HIGH"
                         : (e.risk_level == sandyr6::SupportRiskLevel::Moderate) ? "MODERATE" : "LOW";
    const auto& rs = e.recommended_settings;
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{"
       << "\"risk\":\"" << risk_str << "\","
       << "\"peelMult\":" << e.viscosity_peel_multiplier << ","
       << "\"peelForceN\":" << e.estimated_peel_force_n << ","
       << "\"tipCapN\":" << e.single_tip_capacity_n << ","
       << "\"minPins\":" << e.min_recommended_pins << ","
       << "\"tipDia\":" << rs.top_diameter_mm << ","
       << "\"contactDepth\":" << rs.contact_depth_mm << ","
       << "\"midDia\":" << rs.mid_diameter_mm << ","
       << "\"botDia\":" << rs.bottom_diameter_mm << ","
       << "\"densityPct\":" << rs.density_percent << ","
       << "\"addRaft\":" << (rs.add_raft ? "true" : "false") << ","
       << "\"liftH\":" << e.recommended_lift_height_mm << ","
       << "\"liftSpd\":" << e.recommended_lift_speed_mm_m << ","
       << "\"lightOff\":" << e.recommended_light_off_s << ","
       << "\"advice\":\"" << json_esc(e.advice) << "\""
       << "}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEstimateSupportThickness(
    JNIEnv* env, jclass, jint resinType, jfloat roomTempC, jint vatFilm, jboolean applyToSelected)
{
    return Java_com_sandyr6_android_NativeEngine_nativeEstimateSupportThicknessJson(
        env, nullptr, resinType, roomTempC, vatFilm, applyToSelected);
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEvaluateStructuralStrengthJson(
    JNIEnv* env, jclass, jint resinType, jint shapeType, jint loadMode, jint orientMode,
    jfloat spanMm, jfloat widthMm, jfloat heightMm, jfloat wallMm, jfloat targetKg, jboolean fromSelected)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    sandyr6::StructuralCalcInput in;
    in.resin_type     = static_cast<sandyr6::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.load_mode      = static_cast<sandyr6::StructuralLoadMode>(std::clamp<int>(loadMode, 0, 3));
    in.orientation    = static_cast<sandyr6::PrintOrientation>(std::clamp<int>(orientMode, 0, 2));
    in.span_mm        = std::max(2.0f, spanMm);
    in.width_mm       = std::max(2.0f, widthMm);
    in.height_mm      = std::max(2.0f, heightMm);
    in.thickness_mm   = std::max(0.4f, wallMm);
    in.target_load_kg = std::max(0.05f, targetKg);

    const auto* obj = eng().scene.selected();
    if (fromSelected != JNI_FALSE && obj && !obj->mesh.empty()) {
        auto sz = obj->world_aabb().size();
        in.span_mm   = std::max(2.0f, sz.x);
        in.width_mm  = std::max(2.0f, sz.y);
        in.height_mm = std::max(2.0f, sz.z);
        in.shape = (shapeType < 0)
            ? sandyr6::guess_structural_shape(obj->name, sz)
            : static_cast<sandyr6::StructuralShape>(std::clamp<int>(shapeType, 0, 7));
    } else {
        in.shape = static_cast<sandyr6::StructuralShape>(std::clamp<int>(shapeType < 0 ? 0 : shapeType, 0, 7));
    }

    auto r = sandyr6::evaluate_structural_capacity(in);
    const char* status_str = (r.status == sandyr6::StructuralStatus::Pass)     ? "PASS"
                           : (r.status == sandyr6::StructuralStatus::Marginal) ? "MARGINAL" : "FAIL";

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{"
       << "\"status\":\"" << status_str << "\","
       << "\"shapeName\":\"" << json_esc(sandyr6::structural_shape_name(in.shape)) << "\","
       << "\"shapeIdx\":" << static_cast<int>(in.shape) << ","
       << "\"spanMm\":" << in.span_mm << ",\"widthMm\":" << in.width_mm << ",\"heightMm\":" << in.height_mm << ","
       << "\"minWallMm\":" << r.min_printable_wall_mm << ","
       << "\"recWallMm\":" << r.recommended_thickness_mm << ","
       << "\"sfUsed\":" << r.safety_factor_used << ","
       << "\"achievedSf\":" << r.achieved_sf << ","
       << "\"deflectionMm\":" << r.deflection_at_safe_mm << ","
       << "\"govSafeN\":" << r.governing_safe_n << ",\"govSafeKg\":" << r.governing_safe_kg << ","
       << "\"govUltN\":" << r.governing_ult_n << ",\"govUltKg\":" << r.governing_ult_kg << ","
       << "\"bendSafeN\":" << r.safe_bending_n << ",\"bendSafeKg\":" << r.safe_bending_kg << ","
       << "\"compSafeN\":" << r.safe_compression_n << ",\"compSafeKg\":" << r.safe_compression_kg << ","
       << "\"tensSafeN\":" << r.safe_tension_n << ",\"tensSafeKg\":" << r.safe_tension_kg << ","
       << "\"govLabel\":\"" << json_esc(r.governing_mode_label) << "\","
       << "\"advice\":\"" << json_esc(r.advice) << "\","
       << "\"curve\":[";
    for (int i = 0; i < 8; ++i) {
        if (i > 0) ss << ",";
        ss << "{\"t\":" << r.curve_thickness_mm[i]
           << ",\"n\":" << r.curve_safe_n[i]
           << ",\"kg\":" << r.curve_safe_kg[i] << "}";
    }
    ss << "],\"groups\":[";
    const auto& grps = eng().scene.groups();
    for (std::size_t i = 0; i < grps.size(); ++i) {
        const auto& g = grps[i];
        if (i > 0) ss << ",";
        ss << "{"
           << "\"id\":" << g.id << ","
           << "\"name\":\"" << json_esc(g.name) << "\","
           << "\"visible\":" << (g.visible ? "true" : "false") << ","
           << "\"collapsed\":" << (g.collapsed ? "true" : "false") << ","
           << "\"count\":" << eng().scene.group_member_ids(g.id).size()
           << "}";
    }
    ss << "]}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEvaluateStructuralStrengthV2Json(
    JNIEnv* env, jclass,
    jint crealityPreset, jint resinType,
    jboolean blendEnabled,
    jint b1Preset, jfloat b1Pct,
    jint b2Preset, jfloat b2Pct,
    jint b3Preset, jfloat b3Pct,
    jint postCure, jint loadDuration,
    jfloat svcTempC, jfloat printTempC, jfloat humidityPct,
    jint shapeType, jint loadMode, jint orientMode,
    jfloat spanMm, jfloat widthMm, jfloat heightMm, jfloat wallMm, jfloat targetKg, jboolean fromSelected)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    sandyr6::StructuralCalcInput in;
    in.resin_type = static_cast<sandyr6::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.creality_preset = static_cast<sandyr6::CrealityResinPreset>(
        std::clamp<int>(crealityPreset, 0, sandyr6::kCrealityResinPresetCount - 1));
    if (blendEnabled != JNI_FALSE) {
        if (b1Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b1Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b1Pct});
        if (b2Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b2Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b2Pct});
        if (b3Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b3Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b3Pct});
    }
    in.post_cure       = static_cast<sandyr6::PostCureState>(std::clamp<int>(postCure, 0, 3));
    in.load_duration   = static_cast<sandyr6::LoadDuration>(std::clamp<int>(loadDuration, 0, 3));
    in.service_temp_c  = std::clamp(svcTempC, 0.0f, 75.0f);
    in.print_temp_c    = std::clamp(printTempC, 10.0f, 38.0f);
    in.humidity_pct    = std::clamp(humidityPct, 20.0f, 95.0f);
    in.layer_height_mm = eng().slice_settings.layer_height_mm;
    in.load_mode       = static_cast<sandyr6::StructuralLoadMode>(std::clamp<int>(loadMode, 0, 3));
    in.orientation     = static_cast<sandyr6::PrintOrientation>(std::clamp<int>(orientMode, 0, 2));
    in.span_mm         = std::max(2.0f, spanMm);
    in.width_mm        = std::max(2.0f, widthMm);
    in.height_mm       = std::max(2.0f, heightMm);
    in.thickness_mm    = std::max(0.4f, wallMm);
    in.target_load_kg  = std::max(0.05f, targetKg);

    const auto* obj = eng().scene.selected();
    if (fromSelected != JNI_FALSE && obj && !obj->mesh.empty()) {
        auto sz = obj->world_aabb().size();
        in.span_mm   = std::max(2.0f, sz.x);
        in.width_mm  = std::max(2.0f, sz.y);
        in.height_mm = std::max(2.0f, sz.z);
        in.shape = (shapeType < 0)
            ? sandyr6::guess_structural_shape(obj->name, sz)
            : static_cast<sandyr6::StructuralShape>(std::clamp<int>(shapeType, 0, 7));
    } else {
        in.shape = static_cast<sandyr6::StructuralShape>(std::clamp<int>(shapeType < 0 ? 0 : shapeType, 0, 7));
    }

    auto r = sandyr6::evaluate_structural_capacity(in);
    const char* status_str = (r.status == sandyr6::StructuralStatus::Pass)     ? "PASS"
                           : (r.status == sandyr6::StructuralStatus::Marginal) ? "MARGINAL" : "FAIL";

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{"
       << "\"status\":\"" << status_str << "\","
       << "\"resinName\":\"" << json_esc(r.effective_blend_summary) << "\","
       << "\"effFlexMpa\":" << r.effective_flexural_mpa << ","
       << "\"effTensMpa\":" << r.effective_tensile_mpa << ","
       << "\"effModMpa\":" << r.effective_modulus_mpa << ","
       << "\"viscMpaS\":" << r.effective_viscosity_mpa_s << ","
       << "\"hdtC\":" << r.effective_hdt_c << ","
       << "\"deratingPct\":" << (r.combined_derating_factor * 100.0f) << ","
       << "\"shapeName\":\"" << json_esc(sandyr6::structural_shape_name(in.shape)) << "\","
       << "\"shapeIdx\":" << static_cast<int>(in.shape) << ","
       << "\"spanMm\":" << in.span_mm << ",\"widthMm\":" << in.width_mm << ",\"heightMm\":" << in.height_mm << ","
       << "\"minWallMm\":" << r.min_printable_wall_mm << ","
       << "\"recWallMm\":" << r.recommended_thickness_mm << ","
       << "\"sfUsed\":" << r.safety_factor_used << ","
       << "\"achievedSf\":" << r.achieved_sf << ","
       << "\"deflectionMm\":" << r.deflection_at_safe_mm << ","
       << "\"govSafeN\":" << r.governing_safe_n << ",\"govSafeKg\":" << r.governing_safe_kg << ","
       << "\"govUltN\":" << r.governing_ult_n << ",\"govUltKg\":" << r.governing_ult_kg << ","
       << "\"bendSafeN\":" << r.safe_bending_n << ",\"bendSafeKg\":" << r.safe_bending_kg << ","
       << "\"compSafeN\":" << r.safe_compression_n << ",\"compSafeKg\":" << r.safe_compression_kg << ","
       << "\"tensSafeN\":" << r.safe_tension_n << ",\"tensSafeKg\":" << r.safe_tension_kg << ","
       << "\"govLabel\":\"" << json_esc(r.governing_mode_label) << "\","
       << "\"advice\":\"" << json_esc(r.advice) << "\","
       << "\"curve\":[";
    for (int i = 0; i < 8; ++i) {
        if (i > 0) ss << ",";
        ss << "{\"t\":" << r.curve_thickness_mm[i]
           << ",\"n\":" << r.curve_safe_n[i]
           << ",\"kg\":" << r.curve_safe_kg[i] << "}";
    }
    ss << "],\"groups\":[";
    const auto& grps = eng().scene.groups();
    for (std::size_t i = 0; i < grps.size(); ++i) {
        const auto& g = grps[i];
        if (i > 0) ss << ",";
        ss << "{"
           << "\"id\":" << g.id << ","
           << "\"name\":\"" << json_esc(g.name) << "\","
           << "\"visible\":" << (g.visible ? "true" : "false") << ","
           << "\"collapsed\":" << (g.collapsed ? "true" : "false") << ","
           << "\"count\":" << eng().scene.group_member_ids(g.id).size()
           << "}";
    }
    ss << "]}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEvaluateStructuralStrength(
    JNIEnv* env, jclass, jint resinType, jint shapeType, jint loadMode, jfloat wallMm, jfloat targetKg)
{
    return Java_com_sandyr6_android_NativeEngine_nativeEvaluateStructuralStrengthJson(
        env, nullptr, resinType, shapeType, loadMode, 1, 50.0f, 30.0f, 30.0f, wallMm, targetKg, JNI_TRUE);
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeEstimatePostCureTimeV2Json(
    JNIEnv* env, jclass,
    jint crealityPreset, jint resinType,
    jboolean blendEnabled,
    jint b1Preset, jfloat b1Pct,
    jint b2Preset, jfloat b2Pct,
    jint b3Preset, jfloat b3Pct,
    jint pigment, jint uvStation, jfloat customUvMw,
    jint cureMethod, jint targetGoal, jint partGeom,
    jfloat wallMm, jfloat chamberTempC, jfloat expMarginPct,
    jboolean readSelectedModel)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    sandyr6::PostCureInput in;
    in.resin_type = static_cast<sandyr6::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.creality_preset = static_cast<sandyr6::CrealityResinPreset>(
        std::clamp<int>(crealityPreset, 0, sandyr6::kCrealityResinPresetCount - 1));
    if (blendEnabled != JNI_FALSE) {
        if (b1Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b1Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b1Pct});
        if (b2Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b2Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b2Pct});
        if (b3Pct > 0.0f) in.resin_blend.push_back({static_cast<sandyr6::CrealityResinPreset>(std::clamp<int>(b3Preset, 1, sandyr6::kCrealityResinPresetCount - 1)), b3Pct});
    }
    in.pigment = static_cast<sandyr6::ResinPigment>(std::clamp<int>(pigment, 0, 3));
    in.uv_station = static_cast<sandyr6::UvCureStationPreset>(std::clamp<int>(uvStation, 0, 5));
    in.custom_uv_mw_cm2 = customUvMw;
    in.cure_method = static_cast<sandyr6::CureMethod>(std::clamp<int>(cureMethod, 0, 3));
    in.target_goal = static_cast<sandyr6::CureTargetGoal>(std::clamp<int>(targetGoal, 0, 2));
    in.part_geometry = static_cast<sandyr6::CurePartGeometry>(std::clamp<int>(partGeom, 0, 4));
    in.wall_thickness_mm = (readSelectedModel != JNI_FALSE) ? 0.0f : std::max(0.0f, wallMm);
    in.chamber_temp_c = std::clamp(chamberTempC, 10.0f, 65.0f);
    in.print_exposure_margin_pct = std::clamp(expMarginPct, -25.0f, 25.0f);

    std::string model_tag = "Generic 3.0 mm Specimen";
    const auto* target = eng().scene.resolve_support_target(eng().scene.selected_id());
    if (target && !target->mesh.empty()) {
        auto wb = target->world_aabb();
        auto sz = wb.size();
        double det3 = std::fabs(static_cast<double>(target->world_matrix().determinant_3x3()));
        double vol_ml = (std::fabs(target->mesh.last_metrics.signed_volume_mm3) * det3) / 1000.0;
        double area_mm2 = target->mesh.last_metrics.surface_area_mm2 * std::cbrt(det3 * det3);
        if (vol_ml > 1e-4 && area_mm2 > 1.0) {
            in.has_model_metrics = true;
            in.model_volume_ml = static_cast<float>(vol_ml);
            in.model_surface_area_mm2 = static_cast<float>(area_mm2);
            in.model_size_mm = sz;
            std::ostringstream ms;
            ms << std::fixed << std::setprecision(1) << target->name
               << " (" << sz.x << "x" << sz.y << "x" << sz.z << " mm, " << vol_ml << " mL)";
            model_tag = ms.str();
        }
    }

    auto r = sandyr6::estimate_post_cure_time(in);
    const char* risk_str = (r.risk_level == sandyr6::CureRiskLevel::High)     ? "HIGH"
                         : (r.risk_level == sandyr6::CureRiskLevel::Moderate) ? "MODERATE" : "LOW";

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{"
       << "\"risk\":\"" << risk_str << "\","
       << "\"resinName\":\"" << json_esc(r.effective_blend_summary) << "\","
       << "\"modelTag\":\"" << json_esc(model_tag) << "\","
       << "\"regime\":\"" << json_esc(r.inferred_regime_label) << "\","
       << "\"recCureS\":" << r.recommended_cure_s << ","
       << "\"recCureStr\":\"" << json_esc(sandyr6::format_cure_duration(r.recommended_cure_s)) << "\","
       << "\"safeMinStr\":\"" << json_esc(sandyr6::format_cure_duration(r.safe_min_s)) << "\","
       << "\"safeMaxStr\":\"" << json_esc(sandyr6::format_cure_duration(r.safe_max_s)) << "\","
       << "\"flipStr\":\"" << json_esc(sandyr6::format_cure_duration(r.recommended_flip_interval_s)) << "\","
       << "\"cycles\":" << r.recommended_cycles << ","
       << "\"dryAirStr\":\"" << json_esc(sandyr6::format_cure_duration(r.dry_air_cure_s)) << "\","
       << "\"waterStr\":\"" << json_esc(sandyr6::format_cure_duration(r.water_submerged_cure_s)) << "\","
       << "\"heatedStr\":\"" << json_esc(sandyr6::format_cure_duration(r.heated_chamber_cure_s)) << "\","
       << "\"waterCompat\":" << (r.water_cure_compatible ? "true" : "false") << ","
       << "\"optTempC\":" << r.optimal_chamber_temp_c << ","
       << "\"effUvMw\":" << r.effective_uv_mw_cm2 << ","
       << "\"effDoseJ\":" << r.effective_dose_j_cm2 << ","
       << "\"effDp\":" << r.effective_dp_mm << ","
       << "\"effThickMm\":" << r.effective_thickness_mm << ","
       << "\"psi\":" << r.surface_complexity_psi << ","
       << "\"shadowMult\":" << r.geometry_shadow_factor << ","
       << "\"yellowPct\":" << std::clamp(r.yellowing_risk_index * 100.0f, 0.0f, 100.0f) << ","
       << "\"advice\":\"" << json_esc(r.advice) << "\","
       << "\"curve\":[";
    for (int i = 0; i < 8; ++i) {
        if (i > 0) ss << ",";
        ss << "{\"w\":" << sandyr6::PostCureEstimate::kCurveThicknessMm[i]
           << ",\"min\":" << (r.curve_cure_s[i] / 60.0f)
           << ",\"j\":" << r.curve_dose_j_cm2[i] << "}";
    }
    ss << "],\"groups\":[";
    const auto& grps = eng().scene.groups();
    for (std::size_t i = 0; i < grps.size(); ++i) {
        const auto& g = grps[i];
        if (i > 0) ss << ",";
        ss << "{"
           << "\"id\":" << g.id << ","
           << "\"name\":\"" << json_esc(g.name) << "\","
           << "\"visible\":" << (g.visible ? "true" : "false") << ","
           << "\"collapsed\":" << (g.collapsed ? "true" : "false") << ","
           << "\"count\":" << eng().scene.group_member_ids(g.id).size()
           << "}";
    }
    ss << "]}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeRunUvLightSimJson(
    JNIEnv* env, jclass,
    jfloat lampX, jfloat lampY, jfloat lampZ,
    jfloat watts, jfloat beamDeg, jfloat foilPct,
    jboolean turntable360, jboolean shadows, jboolean showOverlay)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    const auto* target = eng().scene.resolve_support_target(eng().scene.selected_id());
    if (!target || target->mesh.empty()) {
        eng().viewport.set_uv_sim_visible(false);
        return env->NewStringUTF("{\"ok\":false,\"error\":\"Select or add a 3D model first.\"}");
    }

    sandyr6::UvLightSimInput in;
    in.lamp_pos_mm         = {lampX, lampY, lampZ};
    in.auto_aim_model      = true;
    in.lamp_optical_watts  = watts;
    in.beam_half_angle_deg = beamDeg;
    in.foil_bounce_pct     = foilPct;
    in.turntable_360       = (turntable360 != JNI_FALSE);
    in.enable_self_shadows = (shadows != JNI_FALSE);

    auto r = sandyr6::simulate_uv_light_source(target->mesh, target->world_matrix(), in, target->id);
    eng().viewport.set_uv_sim_overlay(showOverlay != JNI_FALSE, r);

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "{"
       << "\"ok\":true,"
       << "\"modelName\":\"" << json_esc(target->name) << "\","
       << "\"tris\":" << target->mesh.triangle_count() << ","
       << "\"areaCm2\":" << r.total_surface_area_cm2 << ","
       << "\"lampX\":" << r.lamp_pos_mm.x << ",\"lampY\":" << r.lamp_pos_mm.y << ",\"lampZ\":" << r.lamp_pos_mm.z << ","
       << "\"distMm\":" << r.distance_to_center_mm << ","
       << "\"effUvMw\":" << r.effective_diy_uv_mw_cm2 << ","
       << "\"avgMw\":" << r.avg_irradiance_mw_cm2 << ","
       << "\"litAvgMw\":" << r.lit_avg_irradiance_mw_cm2 << ","
       << "\"maxMw\":" << r.max_irradiance_mw_cm2 << ","
       << "\"minMw\":" << r.min_irradiance_mw_cm2 << ","
       << "\"uniformityPct\":" << r.uniformity_pct << ","
       << "\"shadowPct\":" << r.shadowed_area_pct << ","
       << "\"advice\":\"" << json_esc(r.advice) << "\""
       << "}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT void JNICALL Java_com_sandyr6_android_NativeEngine_nativeSetUvOverlayVisible(
    JNIEnv*, jclass, jboolean visible)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.set_uv_sim_visible(visible != JNI_FALSE);
}

JNIEXPORT jstring JNICALL Java_com_sandyr6_android_NativeEngine_nativeGetStatusSummary(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto cpu = sandyr6::detect_cpu_info();
    auto mem = sandyr6::MemoryBudget::query_system_memory();
    const auto* sel = eng().scene.selected();

    std::ostringstream ss;
    ss << "Obj: " << eng().scene.objects().size()
       << " | Sel: " << (sel ? sel->name : "None")
       << (eng().scene.selection_count() > 1 ? (" (+" + std::to_string(eng().scene.selection_count() - 1) + ")") : "")
       << " | Tris: " << eng().scene.total_triangles()
       << " | NEON " << cpu.logical_cores << "c"
       << " | RAM: " << sandyr6::MemoryBudget::format_bytes(mem.available_ram_bytes);
    return env->NewStringUTF(ss.str().c_str());
}

} // extern "C"
