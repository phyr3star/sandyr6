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

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>

using namespace sandyr6;

#define CHECK(c) do { if (!(c)) { std::cerr << "FAIL line " << __LINE__ << ": " #c "\n"; std::exit(1); } } while (0)

int main() {
    auto cpu = detect_cpu_info();
    std::cout << "[ANDROID CORE] CPU=" << cpu.brand << " | cores=" << cpu.logical_cores
              << " | NEON=" << cpu.has_neon << " | CRC32=" << cpu.has_crc32 << "\n";

    // 1. NEON-interface primitives, transform, AABB, raycast
    Mesh box = make_box(20.0f, 20.0f, 20.0f, 2, 2, 2);
    CHECK(box.compute_diagnostics().is_watertight);
    neon_transform_points(box.vx.data(), box.vy.data(), box.vz.data(),
                          box.vertex_count(), Mat4::translation({0.0f, 0.0f, 5.0f}));
    box.recompute_normals_and_bounds();
    CHECK(std::fabs(box.local_bounds.min_pt.z - 5.0f) < 1e-3f);

    Ray ray{{0.0f, 0.0f, 80.0f}, {0.0f, 0.0f, -1.0f}};
    auto hit = neon_raycast_mesh(box.vx.data(), box.vy.data(), box.vz.data(),
                                 box.i0.data(), box.i1.data(), box.i2.data(),
                                 box.triangle_count(), ray);
    CHECK(hit.hit && std::fabs(hit.point.z - 25.0f) < 1e-3f);

    // 2. v0.3-r0 Scene Copy/Paste, mm scaling, v0.3 Hollow/Spherize/Bulge/Array
    Scene sc;
    uint64_t id = sc.add_object("Cone", make_cone(12.0f, 2.0f, 30.0f, 24), false);
    CHECK(sc.find(id)->scale_to_size_mm(2, 40.0f, true));
    CHECK(std::fabs(sc.find(id)->world_aabb().size().z - 40.0f) < 1e-2f);
    CHECK(sc.copy_selected());
    uint64_t pasted = sc.paste(false);
    CHECK(pasted != 0 && sc.objects().size() == 2);
    sc.select_all(true, false);
    CHECK(sc.selection_count() == 2);
    CHECK(sc.duplicate_selected().size() == 2 && sc.objects().size() == 4);
    CHECK(sc.remove_selected(true) && sc.objects().size() == 2);
    sc.set_selected(id);
    AutoCopyOptions ac;
    ac.mode = AutoCopyMode::Grid; ac.grid_cols = 2; ac.grid_rows = 2;
    auto acr = sc.auto_copy_selected(ac);
    CHECK(acr.ok && acr.total_instances == 4 && sc.undo());

    Mesh sph = make_sphere(16.0f, 14, 24);
    CHECK(hollow_mesh(sph, 2.0f).ok);
    CHECK(sph.compute_diagnostics().is_watertight);

    // 3. Chitubox supports (v0.3r1 welded plateau BFS + density) + Halot R6 .cxdlpv4 slicer
    auto* cone = sc.find(id);
    cone->position.z = 5.0f;
    auto sup_cfg = SupportSettings::from_preset(SupportPreset::Medium);
    auto gr = generate_auto_supports(cone->mesh, cone->world_matrix(), sup_cfg,
                                     cone->support_pins, sc.next_pin_id(), true);
    CHECK(gr.ok && gr.pins_placed >= 4 && gr.pins_placed <= 30);
    auto* sup1 = sc.sync_support_mesh_for(id, sup_cfg);
    CHECK(sup1 != nullptr);
    uint64_t r1 = sup1->mesh.revision;
    sc.find(id)->support_pins.pop_back();
    auto* sup2 = sc.sync_support_mesh_for(id, sup_cfg);
    CHECK(sup2 != nullptr && sup2->mesh.revision != r1);
    uint64_t standalone_sup = sc.copy_supports_as_standalone(id, true);
    CHECK(standalone_sup != 0 && !sc.find(standalone_sup)->is_support_mesh && !sc.find(standalone_sup)->locked);
    sc.set_selected_ids({id, standalone_sup}, id);
    uint64_t rep_id = 0;
    CHECK(sc.merge_and_repair_selected(rep_id, true, true).ok && rep_id != 0);
    CHECK(sc.find(rep_id)->mesh.compute_diagnostics().is_watertight);

    HalotR6SliceSettings scfg;
    scfg.layer_height_mm = 0.10f;
    SlicedJob job;
    CHECK(slice_meshes_for_halot_r6({&sph}, {Mat4::identity()}, scfg, job).ok);
    auto out_file = (std::filesystem::temp_directory_path() / "sandyr6_android_test.cxdlpv4").string();
    CHECK(write_cxdlpv4_file(out_file, job).ok);
    auto info = inspect_cxdlpv4_file(out_file, true);
    CHECK(info.ok && info.checksum_valid && info.machine_name == "HALOT-R6");
    std::filesystem::remove(out_file);

    ResinExposureInput rin_std, rin_abs;
    rin_std.resin_type = ResinType::Standard; rin_std.resin_density_g_ml = 1.10f;
    rin_abs.resin_type = ResinType::AbsLike;  rin_abs.resin_density_g_ml = 1.25f;
    auto e1 = estimate_resin_exposure(rin_std);
    auto e2 = estimate_resin_exposure(rin_abs);
    CHECK(e2.recommended_normal_exposure_s > e1.recommended_normal_exposure_s);

    SupportThicknessInput st_cold, st_warm;
    st_cold.resin_type = st_warm.resin_type = ResinType::PlantBased;
    st_cold.room_temp_c = 15.0f;
    st_warm.room_temp_c = 25.0f;
    auto st1 = estimate_support_thickness(st_cold);
    auto st2 = estimate_support_thickness(st_warm);
    CHECK(st1.recommended_settings.top_diameter_mm > st2.recommended_settings.top_diameter_mm);
    CHECK(st1.recommended_lift_speed_mm_m < st2.recommended_lift_speed_mm_m);

    // Anti-Snap Engine v2: Creality presets + 30% PLA / 70% Standard blend + suction cup check
    SupportThicknessInput st_blend;
    st_blend.room_temp_c = 22.0f;
    st_blend.resin_blend = {
        {CrealityResinPreset::CrealityPlantBasedPla, 30.0f},
        {CrealityResinPreset::CrealityStandard,      70.0f}
    };
    auto bres = estimate_support_thickness(st_blend);
    CHECK(bres.effective_blend_summary.find("30% Creality Plant-Based PLA") != std::string::npos);
    CHECK(bres.effective_viscosity_mpa_s > 280.0f && bres.effective_viscosity_mpa_s < 450.0f);
    SupportThicknessInput st_cup = st_blend;
    st_cup.cavity_type = ModelCavityType::HollowUnventedSuctionCup;
    CHECK(estimate_support_thickness(st_cup).estimated_peel_force_n > bres.estimated_peel_force_n * 1.4f);

    StructuralCalcInput sin;
    sin.resin_type = ResinType::AbsLike;
    sin.shape = StructuralShape::PlateBeam;
    sin.span_mm = 50.0f; sin.width_mm = 30.0f; sin.thickness_mm = 3.0f; sin.target_load_kg = 5.0f;
    auto sres = evaluate_structural_capacity(sin);
    CHECK(sres.governing_safe_n > 50.0f && sres.governing_safe_kg > 5.0f && sres.status == StructuralStatus::Pass);

    // Exposure v2 & Structural Strength v2 Creality blend + viscosity/creep checks
    ResinExposureInput eb;
    eb.ambient_temp_c = 22.0f;
    eb.lcd_age_hours = 800;
    eb.resin_blend = {{CrealityResinPreset::CrealityPlantBasedPla, 30.0f}, {CrealityResinPreset::CrealityStandard, 70.0f}};
    auto ebres = estimate_resin_exposure(eb);
    CHECK(ebres.effective_viscosity_mpa_s > 280.0f && ebres.effective_uv_mw_cm2 < 5.0f);

    StructuralCalcInput sb = sin;
    sb.resin_blend = eb.resin_blend;
    sb.load_duration = LoadDuration::SustainedStaticCreep;
    auto sbres = evaluate_structural_capacity(sb);
    CHECK(sbres.combined_derating_factor < 0.70f && sbres.effective_blend_summary.find("30% Creality Plant-Based PLA") != std::string::npos);

    // Post-Cure Time Engine (NEON curve + Creality blend + Water-Submerged vs Dry Air + Water-Washable hazard)
    PostCureInput pc_dry, pc_water, pc_ww;
    pc_dry.resin_blend = eb.resin_blend;
    pc_dry.wall_thickness_mm = 3.0f;
    pc_water = pc_dry;
    pc_water.cure_method = CureMethod::WaterSubmerged;
    auto pc_r1 = estimate_post_cure_time(pc_dry);
    auto pc_r2 = estimate_post_cure_time(pc_water);
    CHECK(pc_r1.effective_blend_summary.find("30% Creality Plant-Based PLA") != std::string::npos);
    CHECK(pc_r2.recommended_cure_s < pc_r1.recommended_cure_s);
    CHECK(pc_r1.curve_cure_s[7] > pc_r1.curve_cure_s[0]);
    pc_ww.creality_preset = CrealityResinPreset::CrealityWaterWashable;
    pc_ww.cure_method = CureMethod::WaterSubmerged;
    auto pc_r3 = estimate_post_cure_time(pc_ww);
    CHECK(!pc_r3.water_cure_compatible && pc_r3.risk_level == CureRiskLevel::High);

    // 3D UV Light Source Simulator (NEON self-shadows + turntable + inverse-square check)
    Mesh uv_tor = make_torus(16.0f, 5.0f, 20, 12);
    Mat4 uv_xf = Mat4::translation({0.0f, 0.0f, 10.0f});
    UvLightSimInput u_stat, u_tt;
    u_stat.lamp_pos_mm = {0.0f, -65.0f, 50.0f};
    u_stat.foil_bounce_pct = 5.0f;
    u_tt = u_stat; u_tt.turntable_360 = true;
    auto ur1 = simulate_uv_light_source(uv_tor, uv_xf, u_stat, 1);
    auto ur2 = simulate_uv_light_source(uv_tor, uv_xf, u_tt, 1);
    CHECK(ur1.valid && ur2.valid && ur2.shadowed_area_pct < ur1.shadowed_area_pct);

    // Scene Outliner Grouping & Reordering (with Undo/Redo)
    Scene gsc;
    uint64_t ga = gsc.add_object("Part A", make_box(10, 10, 10), false);
    uint64_t gb = gsc.add_object("Part B", make_cylinder(4, 10, 12), false);
    uint64_t gc = gsc.add_object("Part C", make_sphere(5, 8, 12), false);
    gsc.set_selected_ids({ga, gb}, ga);
    uint64_t gid = gsc.group_selected("Kit", true);
    CHECK(gid != 0 && gsc.groups().size() == 1 && gsc.group_member_ids(gid).size() == 2);
    CHECK(gsc.move_object_in_order(gb, -1, true));
    CHECK(gsc.group_member_ids(gid)[0] == gb);
    CHECK(gsc.set_group_visible(gid, false, false) && !gsc.find(ga)->visible && !gsc.find(gb)->visible && gsc.find(gc)->visible);
    CHECK(gsc.ungroup(gid, true) && gsc.groups().empty());
    CHECK(gsc.undo() && gsc.groups().size() == 1);

    // Supports Engine v3 (FineKeycap preset, single-skin pillars, Y-branches, Non-Zero Winding solid union)
    Mesh ov1 = make_box(12, 12, 6, 1, 1, 1), ov2 = make_box(12, 12, 6, 1, 1, 1);
    HalotR6SliceSettings v3ss; v3ss.auto_center_xy = false; v3ss.auto_drop_z = false; v3ss.layer_height_mm = 0.25f;
    SlicedJob j_a, j_b, j_ab;
    CHECK(slice_meshes_for_halot_r6({&ov1}, {Mat4::translation({-3, 0, 0})}, v3ss, j_a).ok);
    CHECK(slice_meshes_for_halot_r6({&ov2}, {Mat4::translation({+3, 0, 0})}, v3ss, j_b).ok);
    CHECK(slice_meshes_for_halot_r6({&ov1, &ov2}, {Mat4::translation({-3, 0, 0}), Mat4::translation({+3, 0, 0})}, v3ss, j_ab).ok);
    CHECK(j_ab.layers[4].cured_pixels > j_a.layers[4].cured_pixels);
    SupportSettings v3fine = SupportSettings::from_preset(SupportPreset::FineKeycap);
    std::vector<SupportPin> v3pins; uint64_t v3nid = 1;
    auto v3r = generate_auto_supports(ov1, Mat4::translation({0, 0, 5.0f}), v3fine, v3pins, v3nid, false);
    CHECK(v3r.ok && v3r.pins_placed >= 6 && v3r.remaining_slice_islands == 0);
    Mesh v3sup;
    CHECK(build_supports_mesh(v3pins, v3fine, v3sup).ok && v3sup.compute_diagnostics().open_boundary_edges == 0);

    // .sr6 Project Container & Save Selected (+ attached supports) round-trip
    ProjectSettings aps;
    aps.slice.normal_exposure_s = 2.4f;
    aps.post_cure.custom_uv_mw = 9.2f;
    aps.uv_sim.turntable_360 = true;
    auto sr6_tmp = (std::filesystem::temp_directory_path() / "sandyr6_android_test.sr6").string();
    CHECK(save_sr6_project(sr6_tmp, gsc, aps).ok);
    Scene loaded_gsc; ProjectSettings loaded_aps;
    CHECK(load_sr6_project(sr6_tmp, loaded_gsc, loaded_aps).ok);
    CHECK(loaded_gsc.objects().size() == gsc.objects().size() && loaded_gsc.groups().size() == 1);
    CHECK(std::fabs(loaded_aps.slice.normal_exposure_s - 2.4f) < 1e-4f);
    CHECK(std::fabs(loaded_aps.post_cure.custom_uv_mw - 9.2f) < 1e-4f && loaded_aps.uv_sim.turntable_360);
    std::filesystem::remove(sr6_tmp);

    // Bolt Factory (Bolt, Resin ThreadCutter & Threaded Hex Nut watertightness)
    {
        auto b_m6 = make_bolt(make_bolt_preset(BoltPreset::M6, BoltPartKind::Bolt, BoltResinFit::StandardUV));
        auto db = b_m6.compute_diagnostics();
        CHECK(db.is_watertight && db.open_boundary_edges == 0 && db.non_manifold_edges == 0 && db.signed_volume_mm3 > 100.0);

        auto c_pla = make_bolt(make_bolt_preset(BoltPreset::M6, BoltPartKind::ThreadCutter, BoltResinFit::PlantBasedPLA));
        auto dc = c_pla.compute_diagnostics();
        CHECK(dc.is_watertight && dc.open_boundary_edges == 0 && dc.non_manifold_edges == 0 && dc.signed_volume_mm3 > 100.0);

        auto n_m8 = make_bolt(make_bolt_preset(BoltPreset::M8, BoltPartKind::Nut, BoltResinFit::StandardUV));
        auto dn = n_m8.compute_diagnostics();
        CHECK(dn.is_watertight && dn.open_boundary_edges == 0 && dn.non_manifold_edges == 0 && dn.signed_volume_mm3 > 200.0);

        // CSG Union + Repair T-junction stitching & hole capping
        Mesh up, p1 = make_box(20, 20, 6, 1, 1, 1), b1 = make_cylinder(5, 8, 24);
        CHECK(csg_boolean(p1, Mat4::identity(), b1, Mat4::translation({0, 0, 5}), CsgOp::Union, up).ok);
        CHECK(up.compute_diagnostics().is_watertight);
    }

    std::cout << "[PASS] Android NEON-refactored core (zero Qt/Wayland) passed all checks!\n";
    return 0;
}
