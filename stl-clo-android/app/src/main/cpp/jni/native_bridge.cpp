// JNI Native Bridge connecting Android Kotlin UI / GLSurfaceView to STL-CLO ARM64 NEON Core
// Zero Qt, Zero Wayland — 100% Android NDK native.

#include "core/csg.hpp"
#include "core/memory_budget.hpp"
#include "core/mesh_ops.hpp"
#include "core/neon_math.hpp"
#include "core/obj_io.hpp"
#include "core/primitives.hpp"
#include "core/scene.hpp"
#include "core/slicer_cxdlpv4.hpp"
#include "core/stl_io.hpp"
#include "core/structural_calc.hpp"
#include "core/supports.hpp"
#include "renderer/gles3_viewport.hpp"

#include <jni.h>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>

namespace {
struct EngineState {
    std::mutex mtx;
    stlclo::Scene scene;
    stlclo::android_gfx::Gles3Viewport viewport{&scene};
    stlclo::HalotR6SliceSettings slice_settings;
    stlclo::SupportSettings support_settings = stlclo::SupportSettings::from_preset(stlclo::SupportPreset::Medium);

    EngineState() {
        // Starter sample block on Halot R6 plate
        scene.add_object("Starter Block", stlclo::make_box(30.0f, 30.0f, 20.0f, 2, 2, 2), false);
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
} // namespace

extern "C" {

// --- OpenGL ES 3.2 Renderer Lifecycle ---

JNIEXPORT void JNICALL Java_com_stlclo_android_NativeEngine_nativeOnSurfaceCreated(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.on_surface_created();
}

JNIEXPORT void JNICALL Java_com_stlclo_android_NativeEngine_nativeOnSurfaceChanged(JNIEnv*, jclass, jint w, jint h) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.on_surface_changed(w, h);
}

JNIEXPORT void JNICALL Java_com_stlclo_android_NativeEngine_nativeOnDrawFrame(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.on_draw_frame();
}

// --- Multi-Touch Camera & Selection ---

JNIEXPORT void JNICALL Java_com_stlclo_android_NativeEngine_nativeOrbit(JNIEnv*, jclass, jfloat dx, jfloat dy) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.orbit(dx, dy);
}

JNIEXPORT void JNICALL Java_com_stlclo_android_NativeEngine_nativePan(JNIEnv*, jclass, jfloat dx, jfloat dy) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.pan(dx, dy);
}

JNIEXPORT void JNICALL Java_com_stlclo_android_NativeEngine_nativeZoom(JNIEnv*, jclass, jfloat scaleFactor) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.zoom(scaleFactor);
}

JNIEXPORT void JNICALL Java_com_stlclo_android_NativeEngine_nativeFrameAll(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    eng().viewport.frame_all();
}

JNIEXPORT jlong JNICALL Java_com_stlclo_android_NativeEngine_nativeTapSelect(JNIEnv*, jclass, jfloat x, jfloat y, jboolean secondary) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return static_cast<jlong>(eng().viewport.tap_select(x, y, secondary != JNI_FALSE));
}

// --- Primitives, Millimeter Sizing, Copy/Cut/Paste, Undo/Redo ---

JNIEXPORT jlong JNICALL Java_com_stlclo_android_NativeEngine_nativeAddPrimitive(
    JNIEnv*, jclass, jint kind, jfloat xMm, jfloat yMm, jfloat zMm)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    stlclo::Mesh m;
    std::string name = "Box";
    switch (kind) {
    case 0: name = "Box";      m = stlclo::make_box(xMm, yMm, zMm, 2, 2, 2); break;
    case 1: name = "Cylinder"; m = stlclo::make_cylinder(0.5f * std::min(xMm, yMm), zMm, 36); break;
    case 2: name = "Cone";     m = stlclo::make_cone(0.5f * std::min(xMm, yMm), 0.0f, zMm, 36); break;
    case 3: name = "Sphere";   m = stlclo::make_sphere(0.5f * std::min({xMm, yMm, zMm}), 20, 36); break;
    case 4: name = "Torus";    m = stlclo::make_torus(0.35f * std::min(xMm, yMm), 0.15f * std::min(xMm, yMm), 36, 20); break;
    case 5: name = "Tube";     m = stlclo::make_tube(0.5f * std::min(xMm, yMm), 0.30f * std::min(xMm, yMm), zMm, 36); break;
    default: name = "Plate";   m = stlclo::make_plate(xMm, yMm, std::min(zMm, 5.0f), 4, 4); break;
    }
    return static_cast<jlong>(eng().scene.add_object(name, std::move(m), true));
}

JNIEXPORT jboolean JNICALL Java_com_stlclo_android_NativeEngine_nativeResizeSelectedMm(
    JNIEnv*, jclass, jint axis, jfloat targetMm, jboolean uniform)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* o = eng().scene.selected();
    if (!o || o->locked) return JNI_FALSE;
    eng().scene.push_undo_state("Resize mm");
    return o->scale_to_size_mm(axis, targetMm, uniform != JNI_FALSE) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_stlclo_android_NativeEngine_nativeCopy(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.copy_selected() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_stlclo_android_NativeEngine_nativeCut(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.cut_selected() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jlong JNICALL Java_com_stlclo_android_NativeEngine_nativePaste(JNIEnv*, jclass, jboolean inPlace) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return static_cast<jlong>(eng().scene.paste(inPlace != JNI_FALSE));
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeAutoCopyFillPlate(JNIEnv* env, jclass, jfloat spacingMm) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    stlclo::AutoCopyOptions opts;
    opts.mode = stlclo::AutoCopyMode::FillBuildPlate;
    opts.spacing_mm = spacingMm;
    opts.plate_width_mm = stlclo::HalotR6Profile::kDisplayWidthMm;
    opts.plate_depth_mm = stlclo::HalotR6Profile::kDisplayHeightMm;
    opts.support_settings = eng().support_settings;
    auto res = eng().scene.auto_copy_selected(opts);
    if (res.ok) eng().viewport.frame_all();
    return env->NewStringUTF(res.message.c_str());
}

JNIEXPORT jboolean JNICALL Java_com_stlclo_android_NativeEngine_nativeUndo(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.undo() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_stlclo_android_NativeEngine_nativeRedo(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    return eng().scene.redo() ? JNI_TRUE : JNI_FALSE;
}

// --- v0.3 Shape Sculpting Modifiers & Chitubox Supports ---

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeApplyModifier(
    JNIEnv* env, jclass, jint modId, jint axis, jfloat param1, jfloat param2)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* o = eng().scene.selected();
    if (!o || o->locked) return env->NewStringUTF("Select an unlocked object first.");
    eng().scene.push_undo_state("Modifier");

    stlclo::OpResult r{true, "Applied modifier."};
    switch (modId) {
    case 0: r = stlclo::subdivide_midpoint(o->mesh); break;
    case 1: stlclo::taper_mesh(o->mesh, axis, param1); break;
    case 2: stlclo::twist_mesh(o->mesh, axis, param1); break;
    case 3: stlclo::bend_mesh(o->mesh, axis, param1); break;
    case 4: stlclo::bulge_pinch_mesh(o->mesh, axis, param1); break;
    case 5: stlclo::spherize_mesh(o->mesh, param1); break;
    case 6: stlclo::shear_mesh(o->mesh, axis, param1, param2); break;
    case 7: r = stlclo::hollow_mesh(o->mesh, param1); break;
    case 8: stlclo::displace_wave_noise_mesh(o->mesh, param1, param2, true, 42); break;
    case 9: r = stlclo::radial_array_mesh(o->mesh, static_cast<int>(param1), param2, axis); break;
    case 10: stlclo::laplacian_smooth(o->mesh, std::max(1, static_cast<int>(param1)), 0.35f); break;
    default: break;
    }
    if (!r.ok) eng().scene.undo();
    return env->NewStringUTF(r.message.c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeAutoSupports(JNIEnv* env, jclass, jint preset) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto* target = eng().scene.resolve_support_target(eng().scene.selected_id());
    if (!target) return env->NewStringUTF("Select a model first.");

    if (preset >= 0) {
        auto p = (preset == 0) ? stlclo::SupportPreset::Light
               : (preset == 2) ? stlclo::SupportPreset::Heavy
                               : stlclo::SupportPreset::Medium;
        eng().support_settings = stlclo::SupportSettings::from_preset(p);
    }
    eng().scene.push_undo_state("Auto Supports");
    uint64_t tid = target->id;
    auto wb = target->world_aabb();
    if (wb.valid() && wb.min_pt.z < 0.25f && target->support_pins.empty()) {
        target->position.z += (eng().support_settings.z_lift_mm - wb.min_pt.z);
    }
    auto gr = stlclo::generate_auto_supports(
        target->mesh, target->world_matrix(), eng().support_settings,
        target->support_pins, eng().scene.next_pin_id(), true);
    stlclo::SupportGenResult mr;
    eng().scene.sync_support_mesh_for(tid, eng().support_settings, &mr);
    std::string out = gr.message + " " + mr.message;
    return env->NewStringUTF(out.c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeCopySupportsStandalone(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    uint64_t nid = eng().scene.copy_supports_as_standalone(eng().scene.selected_id(), true);
    if (nid == 0) return env->NewStringUTF("Select a supported model first.");
    const auto* obj = eng().scene.find(nid);
    std::string msg = "Copied supports as standalone object (" +
                      std::to_string(obj ? obj->mesh.triangle_count() : 0) + " tris)";
    return env->NewStringUTF(msg.c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeMergeAndRepairSelected(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    uint64_t mid = 0;
    auto r = eng().scene.merge_and_repair_selected(mid, true, true);
    return env->NewStringUTF(r.message.c_str());
}

JNIEXPORT jboolean JNICALL Java_com_stlclo_android_NativeEngine_nativeTapManualSupport(
    JNIEnv*, jclass, jfloat x, jfloat y, jboolean deleteMode)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    if (deleteMode != JNI_FALSE) {
        return eng().viewport.tap_delete_support(x, y, eng().support_settings) ? JNI_TRUE : JNI_FALSE;
    }
    return eng().viewport.tap_add_support(x, y, eng().support_settings) ? JNI_TRUE : JNI_FALSE;
}

// --- STL / Blender OBJ I/O & Creality Halot R6 .cxdlpv4 Slicer ---

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeImportModel(JNIEnv* env, jclass, jstring jpath) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    if (path.size() >= 4 && (path.ends_with(".obj") || path.ends_with(".OBJ"))) {
        std::vector<stlclo::ObjComponent> comps;
        auto r = stlclo::load_obj_file(path, comps, {});
        if (!r.ok) return env->NewStringUTF(("Error: " + r.error).c_str());
        eng().scene.push_undo_state("Import OBJ");
        for (auto& c : comps) eng().scene.add_object(c.name, std::move(c.mesh), false);
        eng().viewport.frame_all();
        return env->NewStringUTF(("Imported OBJ (" + std::to_string(r.component_count) + " components, " +
                                  std::to_string(r.output_triangles) + " tris)").c_str());
    }
    stlclo::Mesh m;
    auto r = stlclo::load_stl_file(path, m, true);
    if (!r.ok) return env->NewStringUTF(("Error: " + r.error).c_str());
    eng().scene.add_object("Imported STL", std::move(m), true);
    eng().viewport.frame_all();
    return env->NewStringUTF(("Imported STL (" + std::to_string(r.raw_triangles) + " tris)").c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeExportStl(JNIEnv* env, jclass, jstring jpath) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    std::vector<const stlclo::Mesh*> meshes;
    std::vector<stlclo::Mat4> mats;
    for (const auto& o : eng().scene.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    stlclo::Mesh merged;
    auto mr = stlclo::merge_meshes(meshes, mats, merged);
    if (!mr.ok) return env->NewStringUTF(("Error: " + mr.message).c_str());
    auto sr = stlclo::save_stl_file(path, merged, stlclo::StlFormat::Binary);
    if (!sr.ok) return env->NewStringUTF(("Error: " + sr.error).c_str());
    return env->NewStringUTF(("Saved Binary STL (" + std::to_string(sr.raw_triangles) + " tris)").c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeExportObj(JNIEnv* env, jclass, jstring jpath) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string path = jstr_to_std(env, jpath);
    std::vector<std::string> names;
    std::vector<const stlclo::Mesh*> meshes;
    std::vector<stlclo::Mat4> mats;
    for (const auto& o : eng().scene.objects()) {
        if (o.visible && !o.mesh.empty()) {
            names.push_back(o.name);
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    if (meshes.empty()) return env->NewStringUTF("Error: No visible objects to save.");
    auto r = stlclo::save_obj_file(path, names, meshes, mats, false);
    if (!r.ok) return env->NewStringUTF(("Error: " + r.error).c_str());
    return env->NewStringUTF(("Saved Blender OBJ (" + std::to_string(r.component_count) + " parts, " +
                              std::to_string(r.output_triangles) + " tris)").c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeSliceHalotR6(
    JNIEnv* env, jclass, jstring jOutPath, jfloat layerH, jfloat expS, jfloat botExpS, jint botLayers)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    std::string out_path = jstr_to_std(env, jOutPath);
    std::vector<const stlclo::Mesh*> meshes;
    std::vector<stlclo::Mat4> mats;
    for (const auto& o : eng().scene.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    eng().slice_settings.layer_height_mm = layerH;
    eng().slice_settings.normal_exposure_s = expS;
    eng().slice_settings.bottom_exposure_s = botExpS;
    eng().slice_settings.bottom_layer_count = static_cast<uint32_t>(std::max(0, botLayers));

    stlclo::SlicedJob job;
    auto sr = stlclo::slice_meshes_for_halot_r6(meshes, mats, eng().slice_settings, job);
    if (!sr.ok) return env->NewStringUTF(("Error: " + sr.message).c_str());
    auto wr = stlclo::write_cxdlpv4_file(out_path, job);
    return env->NewStringUTF(wr.message.c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeEstimateResinExposure(
    JNIEnv* env, jclass, jint resinType, jfloat densityGml, jint pigment, jfloat layerH)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    stlclo::ResinExposureInput in;
    in.resin_type = static_cast<stlclo::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.pigment    = static_cast<stlclo::ResinPigment>(std::clamp<int>(pigment, 0, 3));
    in.resin_density_g_ml = (densityGml > 0.5f)
        ? densityGml
        : stlclo::get_resin_chemistry_profile(in.resin_type).ref_density_g_ml;
    in.layer_height_mm = layerH;
    auto sb = eng().scene.scene_bounds();
    if (sb.valid()) in.model_footprint_mm2 = sb.size().x * sb.size().y;

    auto e = stlclo::estimate_resin_exposure(in);
    eng().slice_settings.resin_density_g_ml = in.resin_density_g_ml;
    eng().slice_settings.normal_exposure_s  = e.recommended_normal_exposure_s;
    eng().slice_settings.bottom_exposure_s  = e.recommended_bottom_exposure_s;
    eng().slice_settings.bottom_layer_count = e.recommended_bottom_layers;
    eng().slice_settings.light_off_delay_s  = e.recommended_light_off_s;
    eng().slice_settings.lift_height_mm     = e.recommended_lift_height_mm;
    eng().slice_settings.lift_speed_mm_m    = e.recommended_lift_speed_mm_m;

    std::ostringstream ss;
    ss << stlclo::get_resin_chemistry_profile(in.resin_type).name
       << " (" << in.resin_density_g_ml << " g/mL): "
       << e.recommended_normal_exposure_s << "s normal, "
       << e.recommended_bottom_exposure_s << "s bottom (" << e.recommended_bottom_layers
       << "L), light-off " << e.recommended_light_off_s << "s";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeEstimateSupportThickness(
    JNIEnv* env, jclass, jint resinType, jfloat roomTempC, jint vatFilm, jboolean applyToSelected)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    stlclo::SupportThicknessInput in;
    in.resin_type = static_cast<stlclo::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.room_temp_c = roomTempC;
    in.vat_film = static_cast<stlclo::VatFilmType>(std::clamp<int>(vatFilm, 0, 3));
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

    auto e = stlclo::estimate_support_thickness(in);
    if (applyToSelected) {
        eng().support_settings = e.recommended_settings;
        eng().slice_settings.lift_speed_mm_m        = e.recommended_lift_speed_mm_m;
        eng().slice_settings.bottom_lift_speed_mm_m = e.recommended_bot_lift_speed_m;
        eng().slice_settings.lift_height_mm         = e.recommended_lift_height_mm;
        eng().slice_settings.light_off_delay_s      = e.recommended_light_off_s;
        if (target && !target->support_pins.empty()) {
            eng().scene.push_undo_state("Apply Anti-Snap Support Thickness");
            stlclo::apply_thickness_to_pins(target->support_pins, e.recommended_settings);
            eng().scene.sync_support_mesh_for(target->id, e.recommended_settings);
        }
    }

    const char* risk_str = (e.risk_level == stlclo::SupportRiskLevel::Critical) ? "CRITICAL"
                         : (e.risk_level == stlclo::SupportRiskLevel::High)     ? "HIGH"
                         : (e.risk_level == stlclo::SupportRiskLevel::Moderate) ? "MODERATE" : "LOW";
    const auto& rs = e.recommended_settings;
    std::ostringstream ss;
    ss << "[" << risk_str << " RISK @ " << static_cast<int>(roomTempC) << "C] "
       << "Tip " << rs.top_diameter_mm << "mm (depth " << rs.contact_depth_mm << "mm), "
       << "Shaft " << rs.mid_diameter_mm << "mm, Foot " << rs.bottom_diameter_mm << "mm, "
       << "Density " << static_cast<int>(rs.density_percent) << "%"
       << (rs.add_raft ? " +Raft" : "")
       << " | Lift " << e.recommended_lift_height_mm << "mm @ "
       << static_cast<int>(e.recommended_lift_speed_mm_m) << "mm/m";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeEvaluateStructuralStrength(
    JNIEnv* env, jclass, jint resinType, jint shapeType, jint loadMode, jfloat wallMm, jfloat targetKg)
{
    std::lock_guard<std::mutex> lk(eng().mtx);
    stlclo::StructuralCalcInput in;
    in.resin_type     = static_cast<stlclo::ResinType>(std::clamp<int>(resinType, 0, 8));
    in.load_mode      = static_cast<stlclo::StructuralLoadMode>(std::clamp<int>(loadMode, 0, 3));
    in.thickness_mm   = wallMm;
    in.target_load_kg = targetKg;

    const auto* obj = eng().scene.selected();
    if (obj && !obj->mesh.empty()) {
        auto sz = obj->world_aabb().size();
        in.span_mm   = std::max(2.0f, sz.x);
        in.width_mm  = std::max(2.0f, sz.y);
        in.height_mm = std::max(2.0f, sz.z);
        in.shape = (shapeType < 0)
            ? stlclo::guess_structural_shape(obj->name, sz)
            : static_cast<stlclo::StructuralShape>(std::clamp<int>(shapeType, 0, 7));
    } else {
        in.shape = static_cast<stlclo::StructuralShape>(std::clamp<int>(shapeType, 0, 7));
    }

    auto r = stlclo::evaluate_structural_capacity(in);
    auto r1 = [](float v) { return std::round(v * 10.0f) / 10.0f; };
    std::ostringstream ss;
    ss << stlclo::structural_shape_name(in.shape) << " | Rec Wall: " << r.recommended_thickness_mm
       << "mm (Min " << r.min_printable_wall_mm << "mm)\nSafe: "
       << r1(r.governing_safe_n) << " N (" << r1(r.governing_safe_kg) << " kg) | Break: "
       << r1(r.governing_ult_n) << " N (" << r1(r.governing_ult_kg) << " kg)\n"
       << "Bend " << r1(r.safe_bending_kg) << "kg | Comp " << r1(r.safe_compression_kg)
       << "kg | Tens " << r1(r.safe_tension_kg) << "kg";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL Java_com_stlclo_android_NativeEngine_nativeGetStatusSummary(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(eng().mtx);
    auto cpu = stlclo::detect_cpu_info();
    auto mem = stlclo::MemoryBudget::query_system_memory();

    std::vector<const stlclo::Mesh*> meshes;
    std::vector<stlclo::Mat4> mats;
    std::vector<bool> is_sup;
    for (const auto& o : eng().scene.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
            is_sup.push_back(o.is_support_mesh);
        }
    }
    auto est = stlclo::estimate_halot_r6_print(meshes, mats, is_sup, eng().slice_settings);

    std::ostringstream ss;
    ss << "Objects: " << eng().scene.objects().size()
       << " | Tris: " << eng().scene.total_triangles()
       << " | Est: " << static_cast<int>(est.total_print_time_s / 60.0) << "m, "
       << static_cast<int>(est.total_resin_ml * 10.0) / 10.0 << " mL"
       << " | NEON=" << (cpu.has_neon ? "ON" : "OFF")
       << " (" << cpu.logical_cores << "c)"
       << " | RAM Avail: " << stlclo::MemoryBudget::format_bytes(mem.available_ram_bytes);
    return env->NewStringUTF(ss.str().c_str());
}

} // extern "C"
