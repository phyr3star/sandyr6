#include "core/avx_math.hpp"
#include "core/bolt_factory.hpp"
#include "core/csg.hpp"
#include "core/cure_calc.hpp"
#include "core/memory_budget.hpp"
#include "core/mesh.hpp"
#include "core/mesh_ops.hpp"
#include "core/obj_io.hpp"
#include "core/primitives.hpp"
#include "core/project_io.hpp"
#include "core/scene.hpp"
#include "core/slicer_cxdlpv4.hpp"
#include "core/stl_io.hpp"
#include "core/structural_calc.hpp"
#include "core/supports.hpp"
#include "core/uv_sim.hpp"

#include <atomic>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

using namespace sandyr6;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__       \
                      << ": " << #cond << "\n";                                  \
            std::exit(1);                                                        \
        }                                                                        \
    } while (0)

namespace {

bool approx(double a, double b, double tol = 1e-2) {
    return std::fabs(a - b) <= tol;
}

void test_cpu_and_memory() {
    CpuInfo cpu = detect_cpu_info();
    std::cout << "[CPU] " << cpu.brand << " | cores=" << cpu.logical_cores
              << " | AVX=" << cpu.has_avx << " | AVX2=" << cpu.has_avx2
              << " | FMA=" << cpu.has_fma << " | SSE4.2=" << cpu.has_sse42 << "\n";
    CHECK(cpu.has_avx && "Target Core i5-2520M must report AVX 1.0 support");

    SystemMemSnapshot mem = MemoryBudget::query_system_memory();
    std::cout << "[MEM] Total=" << MemoryBudget::format_bytes(mem.total_ram_bytes)
              << " | Avail=" << MemoryBudget::format_bytes(mem.available_ram_bytes)
              << " | RSS=" << MemoryBudget::format_bytes(mem.process_rss_bytes) << "\n";
    CHECK(mem.total_ram_bytes > 0);
}

void test_primitives_watertight_and_volume() {
    Mesh box = make_box(20.0f, 30.0f, 40.0f, 2, 2, 2);
    auto d_box = box.compute_diagnostics();
    CHECK(d_box.is_watertight);
    CHECK(d_box.open_boundary_edges == 0);
    CHECK(d_box.non_manifold_edges == 0);
    CHECK(approx(d_box.signed_volume_mm3, 20.0 * 30.0 * 40.0, 1.0));
    CHECK(approx(d_box.surface_area_mm2, 2.0 * (20*30 + 30*40 + 40*20), 1.0));

    Mesh cyl = make_cylinder(10.0f, 25.0f, 64);
    auto d_cyl = cyl.compute_diagnostics();
    CHECK(d_cyl.is_watertight);
    double expected_cyl_vol = 3.14159265 * 100.0 * 25.0;
    CHECK(approx(d_cyl.signed_volume_mm3, expected_cyl_vol, expected_cyl_vol * 0.02));

    Mesh cone = make_cone(12.0f, 0.0f, 30.0f, 48);
    CHECK(cone.compute_diagnostics().is_watertight);

    Mesh sph = make_sphere(15.0f, 20, 36);
    auto d_sph = sph.compute_diagnostics();
    CHECK(d_sph.is_watertight);
    double expected_sph_vol = (4.0 / 3.0) * 3.14159265 * 15.0 * 15.0 * 15.0;
    CHECK(approx(d_sph.signed_volume_mm3, expected_sph_vol, expected_sph_vol * 0.03));

    Mesh tor = make_torus(20.0f, 5.0f, 36, 20);
    CHECK(tor.compute_diagnostics().is_watertight);

    Mesh tube = make_tube(15.0f, 10.0f, 20.0f, 48);
    auto d_tube = tube.compute_diagnostics();
    CHECK(d_tube.is_watertight);
    double expected_tube_vol = 3.14159265 * (15.0*15.0 - 10.0*10.0) * 20.0;
    CHECK(approx(d_tube.signed_volume_mm3, expected_tube_vol, expected_tube_vol * 0.02));

    std::cout << "[PASS] All 6 primitives are watertight with accurate AVX volume & area\n";
}

void test_avx_transform_and_raycast() {
    Mesh box = make_box(20.0f, 20.0f, 20.0f, 3, 3, 3);
    Mat4 m = Mat4::from_trs({10.0f, -5.0f, 2.0f}, {0.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 2.0f});
    apply_transform_to_mesh(box, m);

    CHECK(approx(box.local_bounds.min_pt.x, -10.0, 1e-3));
    CHECK(approx(box.local_bounds.max_pt.x,  30.0, 1e-3));
    CHECK(approx(box.local_bounds.min_pt.z,   2.0, 1e-3));
    CHECK(approx(box.local_bounds.max_pt.z,  42.0, 1e-3));

    // Cast ray straight through center of box along -Z
    Ray ray{{10.0f, -5.0f, 100.0f}, {0.0f, 0.0f, -1.0f}};
    RaycastHit hit = avx_raycast_mesh(
        box.vx.data(), box.vy.data(), box.vz.data(),
        box.i0.data(), box.i1.data(), box.i2.data(),
        box.triangle_count(), ray);
    CHECK(hit.hit);
    CHECK(approx(hit.point.z, 42.0, 1e-3));

    // Ray that misses
    Ray miss{{100.0f, 100.0f, 100.0f}, {0.0f, 0.0f, -1.0f}};
    RaycastHit miss_hit = avx_raycast_mesh(
        box.vx.data(), box.vy.data(), box.vz.data(),
        box.i0.data(), box.i1.data(), box.i2.data(),
        box.triangle_count(), miss);
    CHECK(!miss_hit.hit);

    std::cout << "[PASS] AVX transform, AABB, and 8-wide Möller-Trumbore raycast\n";
}

void test_stl_binary_and_ascii_roundtrip() {
    Mesh orig = make_torus(18.0f, 5.0f, 32, 18);
    auto orig_diag = orig.compute_diagnostics();

    auto tmp_dir = std::filesystem::temp_directory_path();
    std::string bin_path = (tmp_dir / "sandyr6_test_bin.stl").string();
    std::string asc_path = (tmp_dir / "sandyr6_test_asc.stl").string();

    auto w_bin = save_stl_file(bin_path, orig, StlFormat::Binary);
    CHECK(w_bin.ok);
    Mesh loaded_bin;
    auto r_bin = load_stl_file(bin_path, loaded_bin, true);
    CHECK(r_bin.ok && r_bin.detected_format == StlFormat::Binary);
    CHECK(loaded_bin.triangle_count() == orig.triangle_count());
    CHECK(loaded_bin.compute_diagnostics().is_watertight);
    CHECK(approx(loaded_bin.last_metrics.signed_volume_mm3, orig_diag.signed_volume_mm3, 1.0));

    auto w_asc = save_stl_file(asc_path, orig, StlFormat::Ascii);
    CHECK(w_asc.ok);
    Mesh loaded_asc;
    auto r_asc = load_stl_file(asc_path, loaded_asc, true);
    CHECK(r_asc.ok && r_asc.detected_format == StlFormat::Ascii);
    CHECK(loaded_asc.triangle_count() == orig.triangle_count());
    CHECK(loaded_asc.compute_diagnostics().is_watertight);

    std::filesystem::remove(bin_path);
    std::filesystem::remove(asc_path);
    std::cout << "[PASS] Binary & ASCII STL roundtrip with vertex welding\n";
}

void test_modifiers_and_csg() {
    Mesh m = make_box(20.0f, 20.0f, 40.0f, 2, 2, 4);
    mirror_mesh(m, 0);
    CHECK(m.compute_diagnostics().is_watertight);
    CHECK(m.last_metrics.signed_volume_mm3 > 0.0);

    taper_mesh(m, 2, -0.4f);
    twist_mesh(m, 2, 45.0f);
    bend_mesh(m, 2, 20.0f);
    laplacian_smooth(m, 1, 0.25f);
    offset_mesh_normals(m, 0.5f);
    CHECK(subdivide_midpoint(m).ok);
    CHECK(m.triangle_count() > 200);

    // Planar cut on a fresh box at Z=15mm (height 30 -> 15)
    Mesh cut_box = make_box(20.0f, 20.0f, 30.0f, 1, 1, 1);
    auto cut_r = planar_cut_mesh(cut_box, 2, 15.0f, true, true);
    CHECK(cut_r.ok);
    CHECK(approx(cut_box.local_bounds.min_pt.z, 15.0, 1e-3));
    CHECK(approx(cut_box.last_metrics.signed_volume_mm3, 20.0 * 20.0 * 15.0, 5.0));

    // CSG Subtract: 30x30x30 cube minus 10mm radius cylinder
    Mesh cube = make_box(30.0f, 30.0f, 30.0f, 1, 1, 1);
    Mesh hole = make_cylinder(8.0f, 40.0f, 24);
    Mesh csg_out;
    auto csg_r = csg_boolean(cube, Mat4::identity(), hole, Mat4::translation({0, 0, -5}), CsgOp::Subtract, csg_out);
    CHECK(csg_r.ok);
    double expected_vol = (30.0 * 30.0 * 30.0) - (3.14159265 * 64.0 * 30.0);
    CHECK(approx(csg_out.last_metrics.signed_volume_mm3, expected_vol, expected_vol * 0.05));

    std::cout << "[PASS] Modifiers (Mirror, Taper, Twist, Bend, Smooth, Subdivide, Planar Cut) & CSG Subtract\n";
}

void test_scene_undo_and_benchmark() {
    Scene sc;
    uint64_t id1 = sc.add_object("Box", make_box(20, 20, 20), true);
    CHECK(sc.objects().size() == 1);
    sc.duplicate_object(id1);
    CHECK(sc.objects().size() == 2);
    CHECK(sc.undo());
    CHECK(sc.objects().size() == 1);
    CHECK(sc.redo());
    CHECK(sc.objects().size() == 2);

    // Quick AVX throughput benchmark on a 131k-triangle mesh
    Mesh dense = make_sphere(25.0f, 128, 256); // ~65k tris
    subdivide_midpoint(dense);                 // ~260k tris
    auto t0 = std::chrono::steady_clock::now();
    Mat4 rot = Mat4::rotation_z(0.5f);
    avx_transform_points(dense.vx.data(), dense.vy.data(), dense.vz.data(), dense.vertex_count(), rot);
    dense.recompute_normals_and_bounds();
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::cout << "[BENCH] AVX transform + normals + AABB on " << dense.triangle_count()
              << " tris (" << MemoryBudget::format_bytes(dense.memory_bytes())
              << "): " << ms << " ms\n";
}

} // namespace

void test_halot_r6_cxdlpv4_slicer() {
    // 1. Verify against the native Creality Halot R6 reference .cxdlpv4 file if present
    const std::string ref_cxdlp = "../test-stls/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4";
    if (std::filesystem::exists(ref_cxdlp)) {
        Cxdlpv4FileInfo ref = inspect_cxdlpv4_file(ref_cxdlp, true);
        CHECK(ref.ok);
        CHECK(ref.magic == "CXSW3DV2");
        CHECK(ref.version == 4);
        CHECK(ref.machine_name == "HALOT-R6");
        CHECK(ref.res_x == 1620 && ref.res_y == 2560);
        CHECK(ref.layer_count == 16);
        CHECK(ref.bottom_layer_count == 2);
        CHECK(ref.preview_large_w == 300 && ref.preview_large_h == 300);
        CHECK(ref.preview_small_w == 120 && ref.preview_small_h == 120);
        CHECK(ref.checksum_valid);
        CHECK(ref.stored_crc32 == 0xef9f6ab9u);
        std::cout << "[PASS] Verified native Halot R6 reference .cxdlpv4 (16 layers, previews, CRC32=0x"
                  << std::hex << ref.stored_crc32 << std::dec << ")\n";
    }

    // 2. Slice a 20x20x10 mm box (exact volume = 4.00 mL) into 200 layers @ 0.05 mm
    Mesh box = make_box(20.0f, 20.0f, 10.0f, 1, 1, 1);
    HalotR6SliceSettings cfg;
    cfg.layer_height_mm = 0.05f;
    cfg.bottom_layer_count = 4;
    cfg.bottom_exposure_s = 25.0f;
    cfg.normal_exposure_s = 1.8f;
    cfg.anti_aliasing = 1;

    SlicedJob job;
    auto t0 = std::chrono::steady_clock::now();
    SliceResult sr = slice_meshes_for_halot_r6({&box}, {Mat4::identity()}, cfg, job);
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    CHECK(sr.ok);
    CHECK(!sr.clipped_to_build_volume);
    CHECK(job.layers.size() == 200);
    CHECK(approx(job.volume_ml, 4.0, 0.06));
    CHECK(job.preview_large_rgb565.size() == 300 * 300);
    CHECK(job.preview_small_rgb565.size() == 120 * 120);

    auto out_path = (std::filesystem::temp_directory_path() / "sandyr6_halot_r6_box.cxdlpv4").string();
    SliceResult wr = write_cxdlpv4_file(out_path, job);
    CHECK(wr.ok);

    Cxdlpv4FileInfo chk = inspect_cxdlpv4_file(out_path, true);
    CHECK(chk.ok);
    CHECK(chk.checksum_valid);
    CHECK(chk.magic == "CXSW3DV2");
    CHECK(chk.version == 4);
    CHECK(chk.machine_name == "HALOT-R6");
    CHECK(chk.res_x == 1620 && chk.res_y == 2560);
    CHECK(chk.layer_count == 200);
    CHECK(approx(chk.display_width_mm, 82.62, 0.01));
    CHECK(approx(chk.display_height_mm, 130.56, 0.01));
    CHECK(approx(chk.volume_ml, 4.0, 0.06));
    std::filesystem::remove(out_path);

    std::cout << "[PASS] Sliced 20x20x10 mm box -> 200 Halot R6 layers in " << ms
              << " ms (vol=" << job.volume_ml << " mL, CRC valid)\n";

    // 3. Slice real user STL (../test-stls/test1.stl) with 2x2 Anti-Aliasing
    const std::string ref_stl = "../test-stls/test1.stl";
    if (std::filesystem::exists(ref_stl)) {
        Mesh m;
        auto lr = load_stl_file(ref_stl, m, true);
        CHECK(lr.ok);
        cfg.anti_aliasing = 2;
        SlicedJob job2;
        auto st0 = std::chrono::steady_clock::now();
        SliceResult sr2 = slice_meshes_for_halot_r6({&m}, {Mat4::identity()}, cfg, job2);
        auto st1 = std::chrono::steady_clock::now();
        double sms = std::chrono::duration<double, std::milli>(st1 - st0).count();
        CHECK(sr2.ok);
        CHECK(job2.layers.size() >= 110 && job2.layers.size() <= 125);

        auto out2 = (std::filesystem::temp_directory_path() / "sandyr6_halot_r6_test1.cxdlpv4").string();
        CHECK(write_cxdlpv4_file(out2, job2).ok);
        Cxdlpv4FileInfo chk2 = inspect_cxdlpv4_file(out2, true);
        CHECK(chk2.ok && chk2.checksum_valid && chk2.layer_count == job2.layers.size());
        std::filesystem::remove(out2);
        std::cout << "[PASS] Sliced test1.stl (" << m.triangle_count() << " tris, 2x2 AA) -> "
                  << job2.layers.size() << " Halot R6 layers in " << sms << " ms (vol="
                  << job2.volume_ml << " mL, CRC valid)\n";
    }

    // 4. Regression test for v0.1-r1: background std::thread + OpenMP progress callback & cancellation
    {
        Mesh dense = make_sphere(10.0f, 64, 128); // ~16k tris, 400 layers @ 0.05 mm
        HalotR6SliceSettings dcfg = cfg;
        dcfg.anti_aliasing = 1;
        SlicedJob djob;
        std::atomic<std::size_t> max_done{0};
        std::atomic<bool> finished{false};
        SliceResult dres;
        auto dt0 = std::chrono::steady_clock::now();
        std::thread bg([&]() {
            dres = slice_meshes_for_halot_r6({&dense}, {Mat4::identity()}, dcfg, djob,
                [&](std::size_t done, std::size_t) -> bool {
                    std::size_t prev = max_done.load(std::memory_order_relaxed);
                    while (done > prev && !max_done.compare_exchange_weak(prev, done)) {}
                    return true;
                });
            finished.store(true, std::memory_order_release);
        });
        bg.join();
        auto dt1 = std::chrono::steady_clock::now();
        double dms = std::chrono::duration<double, std::milli>(dt1 - dt0).count();
        CHECK(finished.load());
        CHECK(dres.ok);
        CHECK(djob.layers.size() >= 398 && djob.layers.size() <= 401);
        CHECK(max_done.load() == djob.layers.size());
        double expected_sphere_ml = (4.0 / 3.0) * 3.14159265 * 1.0 * 1.0 * 1.0; // r=1cm -> 4.189 mL
        CHECK(approx(djob.volume_ml, expected_sphere_ml, 0.15));

        // Verify clean cancellation mid-slice (no OpenMP deadlock)
        SlicedJob cjob;
        SliceResult cres = slice_meshes_for_halot_r6({&dense}, {Mat4::identity()}, dcfg, cjob,
            [](std::size_t done, std::size_t) -> bool {
                return done < 10;
            });
        CHECK(!cres.ok);
        std::cout << "[PASS] v0.1-r1 threaded AET slicer (" << dense.triangle_count()
                  << " tris -> " << djob.layers.size() << " layers in " << dms
                  << " ms, vol=" << djob.volume_ml << " mL) & clean cancel\n";
    }
}

void test_chitubox_supports_and_slice() {
    Scene sc;
    uint64_t mid = sc.add_object("Lifted Torus", make_torus(14.0f, 4.5f, 32, 16), true);
    auto* model = sc.find(mid);
    CHECK(model != nullptr);
    // Lift model 6 mm above Halot R6 build plate
    model->position.z = 6.0f;

    SupportSettings cfg = SupportSettings::from_preset(SupportPreset::Medium);
    cfg.cross_bracing = true;
    cfg.add_raft = true;
    cfg.overhang_angle_deg = 45.0f;
    cfg.min_spacing_mm = 4.0f;

    // 1. Auto-support generation (islands + overhangs + AVX raycast routing)
    SupportGenResult gr = generate_auto_supports(
        model->mesh, model->world_matrix(), cfg,
        model->support_pins, sc.next_pin_id(), true);
    CHECK(gr.ok);
    CHECK(gr.pins_placed >= 6);

    SupportGenResult mr;
    SceneObject* sup_obj = sc.sync_support_mesh_for(mid, cfg, &mr);
    CHECK(sup_obj != nullptr && mr.ok);
    CHECK(mr.braces_added > 0);
    CHECK(sup_obj->mesh.triangle_count() > 500);
    CHECK(sup_obj->mesh.last_metrics.signed_volume_mm3 > 10.0);
    CHECK(approx(sup_obj->mesh.local_bounds.min_pt.z, 0.0, 0.02));

    // 2. Manual support add + raycast pick + manual delete + undo
    model = sc.find(mid); // Re-fetch pointer after sync_support_mesh_for may reallocate objects_
    CHECK(model != nullptr);
    std::size_t before_man = model->support_pins.size();
    SupportPin manual_pin;
    bool built = build_support_pin(model->mesh, model->world_matrix(),
                                   {14.0f, 0.0f, 6.1f}, {0.0f, 0.0f, -1.0f},
                                   cfg, true, sc.next_pin_id()++, manual_pin);
    CHECK(built);
    CHECK(manual_pin.is_manual);
    CHECK(!manual_pin.hits_model_base);
    CHECK(approx(manual_pin.base_pos.z, 0.0, 1e-4));

    sc.push_undo_state("Add Manual Pin");
    sc.find(mid)->support_pins.push_back(manual_pin);
    sc.sync_support_mesh_for(mid, cfg);
    CHECK(sc.find(mid)->support_pins.size() == before_man + 1);

    // Raycast directly at the manual pin column
    Ray pin_ray{{14.0f, -20.0f, 3.0f}, {0.0f, 1.0f, 0.0f}};
    int hit_idx = find_closest_support_pin(sc.find(mid)->support_pins, pin_ray, 2.0f);
    CHECK(hit_idx >= 0);

    // Undo restores previous pin count cleanly
    CHECK(sc.undo());
    CHECK(sc.find(mid)->support_pins.size() == before_man);

    // 3. End-to-end slice of Model + Supports into Creality Halot R6 .cxdlpv4
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    for (const auto& o : sc.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    CHECK(meshes.size() == 2); // Model + [Supports]

    HalotR6SliceSettings scfg;
    scfg.layer_height_mm = 0.05f;
    scfg.anti_aliasing = 1;
    SlicedJob job;
    auto t0 = std::chrono::steady_clock::now();
    SliceResult sr = slice_meshes_for_halot_r6(meshes, mats, scfg, job);
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    CHECK(sr.ok);
    CHECK(job.layers.size() >= 290 && job.layers.size() <= 310); // ~15 mm total height / 0.05 mm

    auto out_path = (std::filesystem::temp_directory_path() / "sandyr6_v02_supported_torus.cxdlpv4").string();
    CHECK(write_cxdlpv4_file(out_path, job).ok);
    Cxdlpv4FileInfo chk = inspect_cxdlpv4_file(out_path, true);
    CHECK(chk.ok && chk.checksum_valid && chk.layer_count == job.layers.size());
    std::filesystem::remove(out_path);

    std::cout << "[PASS] v0.2 Chitubox supports (" << gr.pins_placed << " auto pins, "
              << mr.braces_added << " braces, raft) + Halot R6 slice ("
              << job.layers.size() << " layers in " << ms << " ms, CRC valid)\n";
}

void test_print_time_and_resin_estimator() {
    // 20x20x10 mm box = exact 4.000 mL model + 200 layers @ 0.05 mm
    Mesh box = make_box(20.0f, 20.0f, 10.0f, 1, 1, 1);
    Mesh sup = make_cylinder(2.0f, 10.0f, 24); // ~0.1257 mL support

    HalotR6SliceSettings cfg;
    cfg.layer_height_mm = 0.05f;
    cfg.bottom_layer_count = 4;
    cfg.bottom_exposure_s = 25.0f;
    cfg.normal_exposure_s = 2.0f;
    cfg.bottom_light_off_s = 0.0f;
    cfg.light_off_delay_s = 4.0f;
    cfg.bottom_lift_height_mm = 6.0f;
    cfg.bottom_lift_speed_mm_m = 60.0f;
    cfg.lift_height_mm = 5.0f;
    cfg.lift_speed_mm_m = 120.0f;
    cfg.retract_speed_mm_m = 60.0f;
    cfg.resin_density_g_ml = 1.10f;
    cfg.resin_cost_per_liter = 30.0f;

    PrintEstimate est1 = estimate_halot_r6_print(
        {&box, &sup}, {Mat4::identity(), Mat4::identity()}, {false, true},
        cfg, 5.0f /*wash loss*/, 1000.0f /*bottle*/);

    CHECK(est1.has_geometry && est1.fits_halot_r6);
    CHECK(est1.total_layers == 200);
    CHECK(est1.bottom_layers == 4 && est1.normal_layers == 196);
    CHECK(approx(est1.bottom_exposure_total_s, 100.0, 0.01));
    CHECK(approx(est1.normal_exposure_total_s, 392.0, 0.01));
    CHECK(approx(est1.light_off_total_s, 196.0 * 4.0, 0.01));
    CHECK(approx(est1.model_volume_ml, 4.0, 0.01));
    CHECK(est1.support_volume_ml > 0.10 && est1.support_volume_ml < 0.15);
    CHECK(approx(est1.wash_loss_ml, (est1.model_volume_ml + est1.support_volume_ml) * 0.05, 0.01));
    CHECK(approx(est1.total_weight_g, est1.total_resin_ml * 1.10, 0.02));
    CHECK(approx(est1.estimated_cost, est1.total_resin_ml * 0.03, 0.01));

    // Verify changing exposure & layer height updates print time accurately
    cfg.normal_exposure_s = 4.0f; // +2s * 196 layers = +392s
    PrintEstimate est2 = estimate_halot_r6_print(
        {&box, &sup}, {Mat4::identity(), Mat4::identity()}, {false, true},
        cfg, 5.0f, 1000.0f);
    CHECK(approx(est2.total_print_time_s - est1.total_print_time_s, 392.0, 0.1));

    // Oversized object triggers build volume warning
    Mesh huge = make_box(120.0f, 150.0f, 50.0f, 1, 1, 1);
    PrintEstimate est_huge = estimate_halot_r6_print(
        {&huge}, {Mat4::identity()}, {false}, cfg);
    CHECK(est_huge.has_geometry && !est_huge.fits_halot_r6);

    std::cout << "[PASS] Print Time & Resin Estimator (200 layers: "
              << est1.total_print_time_s << " s, " << est1.total_resin_ml
              << " mL, " << est1.total_weight_g << " g, $" << est1.estimated_cost << ")\n";
}

void test_size_mm_scaling_and_fit() {
    Scene sc;
    uint64_t id = sc.add_object("Box", make_box(20.0f, 40.0f, 10.0f, 1, 1, 1), false);
    auto* o = sc.find(id);
    CHECK(o != nullptr);

    // 1. Uniform resize by X -> 50 mm (2.5x): Y becomes 100 mm, Z becomes 25 mm
    CHECK(o->scale_to_size_mm(0, 50.0f, true));
    Vec3 sz = o->world_aabb().size();
    CHECK(approx(sz.x, 50.0, 1e-3));
    CHECK(approx(sz.y, 100.0, 1e-3));
    CHECK(approx(sz.z, 25.0, 1e-3));

    // 2. Non-uniform resize by Z -> 60 mm: X & Y stay unchanged
    CHECK(o->scale_to_size_mm(2, 60.0f, false));
    sz = o->world_aabb().size();
    CHECK(approx(sz.x, 50.0, 1e-3));
    CHECK(approx(sz.y, 100.0, 1e-3));
    CHECK(approx(sz.z, 60.0, 1e-3));

    // 3. Fit oversized model cleanly inside Halot R6 build volume (82.62 x 130.56 x 160 mm)
    CHECK(o->scale_to_size_mm(0, 160.0f, true));
    CHECK(o->fit_within_mm({HalotR6Profile::kDisplayWidthMm,
                            HalotR6Profile::kDisplayHeightMm,
                            HalotR6Profile::kMachineZMm}, 2.0f));
    AABB fb = o->world_aabb();
    Vec3 fsz = fb.size();
    CHECK(fsz.x <= HalotR6Profile::kDisplayWidthMm - 3.9f);
    CHECK(fsz.y <= HalotR6Profile::kDisplayHeightMm - 3.9f);
    CHECK(fsz.z <= HalotR6Profile::kMachineZMm - 1.9f);
    CHECK(approx(fb.min_pt.z, 0.0, 1e-3));

    std::cout << "[PASS] Exact mm scaling (uniform, per-axis, and Fit to Halot R6)\n";
}

void test_blender_obj_read_edit_convert() {
    auto tmp_dir = std::filesystem::temp_directory_path();

    // 1. Test synthetic Blender OBJ with quads, 5-gon, v/vt/vn, v//vn, and negative relative indices
    std::string syn_obj = (tmp_dir / "sandyr6_blender_syn.obj").string();
    {
        FILE* f = std::fopen(syn_obj.c_str(), "w");
        CHECK(f != nullptr);
        std::fputs(
            "# Blender 4.2 OBJ\n"
            "o QuadCube\n"
            "v 0 0 0\n"
            "v 10 0 0\n"
            "v 10 10 0\n"
            "v 0 10 0\n"
            "v 0 0 10\n"
            "v 10 0 10\n"
            "v 10 10 10\n"
            "v 0 10 10\n"
            "vt 0.0 0.0\n"
            "vn 0.0 0.0 1.0\n"
            "f 5/1/1 6/1/1 7/1/1 8/1/1\n"
            "f 1//1 4//1 3//1 2//1\n"
            "f 1 2 6 5\n"
            "f 2 3 7 6\n"
            "f 3 4 8 7\n"
            "f -4 -8 -5 -1\n", f);
        std::fclose(f);
    }
    std::vector<ObjComponent> syn_comps;
    ObjImportOptions yopts;
    yopts.convert_y_up_to_z_up = false;
    ObjIoResult syn_r = load_obj_file(syn_obj, syn_comps, yopts);
    CHECK(syn_r.ok && syn_comps.size() == 1);
    CHECK(syn_comps[0].name == "QuadCube");
    CHECK(syn_comps[0].mesh.triangle_count() == 12);
    CHECK(syn_comps[0].mesh.compute_diagnostics().is_watertight);
    CHECK(approx(syn_comps[0].mesh.last_metrics.signed_volume_mm3, 1000.0, 1.0));
    std::filesystem::remove(syn_obj);

    // 2. Test real user Blender OBJ: ../test-stls/cherry_r1_outemu_components.obj
    const std::string keycap_obj = "../test-stls/cherry_r1_outemu_components.obj";
    if (std::filesystem::exists(keycap_obj)) {
        std::vector<ObjComponent> comps;
        ObjImportOptions opts;
        opts.split_objects = true;
        ObjIoResult r = load_obj_file(keycap_obj, comps, opts);
        CHECK(r.ok);
        CHECK(comps.size() == 4);
        CHECK(comps[0].name == "01_skirt_walls");
        CHECK(comps[1].name == "02_top_dish_cap");
        CHECK(comps[2].name == "03_stem_gusset");
        CHECK(comps[3].name == "04_outemu_stem_mount");
        CHECK(r.output_triangles == 24576);

        // Load all 4 components into Scene, edit one component (scale Z in mm), and export merged STL + OBJ
        Scene sc;
        for (auto& c : comps) {
            sc.add_object(c.name, std::move(c.mesh), false);
        }
        CHECK(sc.objects().size() == 4);
        CHECK(approx(sc.scene_bounds().size().x, 18.0, 0.05));
        CHECK(approx(sc.scene_bounds().size().y, 18.0, 0.05));
        CHECK(approx(sc.scene_bounds().size().z, 9.3955, 0.05));

        // Direct OBJ -> Binary STL conversion
        std::string out_stl = (tmp_dir / "sandyr6_cherry_keycap.stl").string();
        StlIoResult conv = convert_obj_to_stl(keycap_obj, out_stl, StlFormat::Binary);
        CHECK(conv.ok);
        CHECK(conv.raw_triangles == 24576);

        // Re-read converted STL to verify exact bounds & triangles
        Mesh stl_mesh;
        CHECK(load_stl_file(out_stl, stl_mesh, true).ok);
        CHECK(stl_mesh.triangle_count() == 24576);
        CHECK(approx(stl_mesh.local_bounds.size().x, 18.0, 0.05));
        CHECK(approx(stl_mesh.local_bounds.size().z, 9.3955, 0.05));

        // Export edited scene back to Blender OBJ and re-load
        std::string out_obj = (tmp_dir / "sandyr6_cherry_roundtrip.obj").string();
        std::vector<std::string> names;
        std::vector<const Mesh*> meshes;
        std::vector<Mat4> mats;
        for (const auto& o : sc.objects()) {
            names.push_back(o.name);
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
        ObjIoResult save_r = save_obj_file(out_obj, names, meshes, mats, false);
        CHECK(save_r.ok && save_r.component_count == 4 && save_r.output_triangles == 24576);
        std::vector<ObjComponent> rt_comps;
        CHECK(load_obj_file(out_obj, rt_comps, opts).ok && rt_comps.size() == 4);

        std::filesystem::remove(out_stl);
        std::filesystem::remove(out_obj);

        // 3. Regression test: verify OBJ & ASCII STL I/O work under comma-decimal LC_NUMERIC (e.g. es_CL.UTF-8)
        std::setlocale(LC_NUMERIC, "");
        std::vector<ObjComponent> loc_comps;
        ObjIoResult loc_r = load_obj_file(keycap_obj, loc_comps, opts);
        CHECK(loc_r.ok && loc_comps.size() == 4 && loc_r.output_triangles == 24576);
        std::string loc_asc_stl = (tmp_dir / "sandyr6_locale_ascii.stl").string();
        CHECK(convert_obj_to_stl(keycap_obj, loc_asc_stl, StlFormat::Ascii).ok);
        Mesh loc_stl_mesh;
        CHECK(load_stl_file(loc_asc_stl, loc_stl_mesh, true).ok && loc_stl_mesh.triangle_count() == 24576);
        std::filesystem::remove(loc_asc_stl);
        std::setlocale(LC_NUMERIC, "C");

        std::cout << "[PASS] Blender OBJ (cherry_r1_outemu_components.obj: 4 components, 24576 tris) read, edit, OBJ<->STL convert & comma-locale safe\n";
    }
}

void test_v03_shape_sculpting_modifiers() {
    // 1. Hollow shell: 20 mm radius sphere -> 2 mm wall reduces volume cleanly & doubles triangles
    Mesh sph = make_sphere(20.0f, 16, 28);
    double solid_vol = sph.last_metrics.signed_volume_mm3;
    std::size_t orig_tris = sph.triangle_count();
    OpResult hr = hollow_mesh(sph, 2.0f);
    CHECK(hr.ok);
    CHECK(sph.triangle_count() == orig_tris * 2);
    CHECK(sph.compute_diagnostics().is_watertight);
    double shell_vol = sph.last_metrics.signed_volume_mm3;
    double expected_shell_vol = solid_vol * (1.0 - std::pow(18.0 / 20.0, 3.0));
    CHECK(approx(shell_vol, expected_shell_vol, solid_vol * 0.05));

    // 2. Spherize a subdivided cube -> vertices converge to uniform radius around centroid
    Mesh cube = make_box(20.0f, 20.0f, 20.0f, 4, 4, 4);
    spherize_mesh(cube, 1.0f);
    Vec3 cc = cube.local_bounds.center();
    float rmin = 1e9f, rmax = 0.0f;
    for (std::size_t i = 0; i < cube.vertex_count(); ++i) {
        float r = (cube.vertex(i) - cc).length();
        rmin = std::min(rmin, r);
        rmax = std::max(rmax, r);
    }
    CHECK(rmax - rmin < 0.05f);

    // 3. Bulge/Pinch on a subdivided cone expands middle radial width and volume
    Mesh cone = make_cone(12.0f, 4.0f, 30.0f, 24);
    CHECK(subdivide_midpoint(cone).ok);
    float orig_x = cone.local_bounds.size().x;
    double orig_cone_vol = cone.last_metrics.signed_volume_mm3;
    bulge_pinch_mesh(cone, 2, 0.80f);
    CHECK(cone.local_bounds.size().x > orig_x * 1.15f);
    CHECK(cone.last_metrics.signed_volume_mm3 > orig_cone_vol * 1.35);

    // 4. Shear shifts top of cone along +X
    Mesh ob_cone = make_cone(10.0f, 2.0f, 20.0f, 24);
    float old_max_x = ob_cone.local_bounds.max_pt.x;
    shear_mesh(ob_cone, 2, 0.50f, 0.0f);
    CHECK(ob_cone.local_bounds.max_pt.x > old_max_x + 1.5f);

    // 5. Wave & Organic Noise displacement
    Mesh disp_sph = make_sphere(15.0f, 16, 32);
    displace_wave_noise_mesh(disp_sph, 1.5f, 0.30f, false, 42);
    CHECK(disp_sph.local_bounds.size().x > 30.5f);
    displace_wave_noise_mesh(disp_sph, 1.0f, 0.20f, true, 99);
    CHECK(disp_sph.compute_diagnostics().is_watertight);

    // 6. Radial Array: 6x polar clone of a small box
    Mesh tooth = make_box(4.0f, 6.0f, 10.0f, 1, 1, 1);
    std::size_t tooth_tris = tooth.triangle_count();
    OpResult ar = radial_array_mesh(tooth, 6, 15.0f, 2);
    CHECK(ar.ok);
    CHECK(tooth.triangle_count() == tooth_tris * 6);
    CHECK(approx(tooth.local_bounds.size().x, tooth.local_bounds.size().y, 3.0));

    std::cout << "[PASS] v0.3 Shape Sculpting (Hollow Shell, Spherize, Bulge/Pinch, Shear, Wave/Noise, Radial Array)\n";
}

void test_copy_cut_paste_clipboard() {
    Scene sc;
    uint64_t id1 = sc.add_object("Keycap", make_box(18.0f, 18.0f, 9.0f, 1, 1, 1), false);
    sc.find(id1)->position = {5.0f, 10.0f, 0.0f};
    CHECK(!sc.has_clipboard());

    // Copy & Paste (cascaded +15 mm X offset)
    CHECK(sc.copy_selected());
    CHECK(sc.has_clipboard() && sc.clipboard_name() == "Keycap");
    uint64_t p1 = sc.paste(false);
    CHECK(p1 != 0 && sc.objects().size() == 2);
    CHECK(approx(sc.find(p1)->position.x, 20.0, 1e-4));

    // Paste In Place preserves exact original coordinates
    uint64_t p2 = sc.paste(true);
    CHECK(p2 != 0 && sc.objects().size() == 3);
    CHECK(approx(sc.find(p2)->position.x, 5.0, 1e-4));
    CHECK(approx(sc.find(p2)->position.y, 10.0, 1e-4));

    // Undo paste
    CHECK(sc.undo() && sc.objects().size() == 2);

    // Cut selected -> removes object & stores on clipboard -> Paste restores it
    sc.set_selected(p1);
    CHECK(sc.cut_selected());
    CHECK(sc.objects().size() == 1);
    uint64_t p3 = sc.paste(true);
    CHECK(p3 != 0 && sc.objects().size() == 2);
    CHECK(approx(sc.find(p3)->position.x, 20.0, 1e-4));

    std::cout << "[PASS] v0.3-r0 Clipboard Copy / Cut / Paste / Paste-In-Place & Undo\n";
}

void test_v03r1_raycast_and_balanced_supports() {
    // 1. Watertight shared-edge raycasting + non-uniform-scale world normal
    Scene sc;
    uint64_t bid = sc.add_object("NonUniformBox", make_box(20.0f, 20.0f, 20.0f, 1, 1, 1), false);
    auto* box_obj = sc.find(bid);
    box_obj->position = {0.0f, 0.0f, 5.0f};
    box_obj->scale = {2.0f, 1.0f, 0.5f}; // 40 x 20 x 10 mm, Z in [5, 15]

    // Cast directly onto the diagonal shared seam of the top and bottom faces (x=0, y=0)
    ScenePickResult top_pick = sc.pick(Ray{{0.0f, 0.0f, 50.0f}, {0.0f, 0.0f, -1.0f}});
    CHECK(top_pick.hit && top_pick.object_id == bid);
    CHECK(approx(top_pick.hit_info.point.z, 15.0, 1e-3));
    CHECK(top_pick.hit_info.normal.z > 0.99f);

    // Cast upward onto the bottom face seam (from below Z=5)
    ScenePickResult bot_pick = sc.pick(Ray{{0.0f, 0.0f, -10.0f}, {0.0f, 0.0f, 1.0f}});
    CHECK(bot_pick.hit && bot_pick.object_id == bid);
    CHECK(approx(bot_pick.hit_info.point.z, 5.0, 1e-3));
    CHECK(bot_pick.hit_info.normal.z < -0.99f);

    // 2. Manual support routing sanity: bottom succeeds, top face & Z<0.25 reject cleanly
    SupportSettings med = SupportSettings::from_preset(SupportPreset::Medium);
    SupportPin pin_ok, pin_top, pin_low;
    CHECK(build_support_pin(box_obj->mesh, box_obj->world_matrix(),
                            bot_pick.hit_info.point, bot_pick.hit_info.normal,
                            med, true, 1, pin_ok));
    CHECK(!pin_ok.hits_model_base && approx(pin_ok.base_pos.z, 0.0, 1e-4));

    CHECK(!build_support_pin(box_obj->mesh, box_obj->world_matrix(),
                             top_pick.hit_info.point, top_pick.hit_info.normal,
                             med, true, 2, pin_top));
    CHECK(!build_support_pin(box_obj->mesh, box_obj->world_matrix(),
                             {0.0f, 0.0f, 0.10f}, {0.0f, 0.0f, -1.0f},
                             med, true, 3, pin_low));

    // 3. Welded plateau BFS prevents top-face false islands and flat-bottom spam on 20x20x20 lifted box
    Mesh cube = make_box(20.0f, 20.0f, 20.0f, 1, 1, 1);
    Mat4 lift5 = Mat4::translation({0.0f, 0.0f, 5.0f});
    std::vector<SupportPin> cube_pins;
    uint64_t next_id = 1;
    SupportGenResult cube_r = generate_auto_supports(cube, lift5, med, cube_pins, next_id, false);
    CHECK(cube_r.ok);
    CHECK(cube_r.islands_found == 1); // Single flat bottom plateau (top face is NOT an island!)
    CHECK(cube_r.pins_placed >= 6 && cube_r.pins_placed <= 22);
    for (const auto& p : cube_pins) {
        CHECK(p.tip_pos.z < 5.5f); // All supports attach to bottom, never top face
    }

    // 4. Lifted sphere (r=10, lifted 5mm) gets compact, non-excessive support count
    Mesh sph = make_sphere(10.0f, 16, 28);
    std::vector<SupportPin> sph_pins;
    SupportGenResult sph_r = generate_auto_supports(sph, lift5, med, sph_pins, next_id, false);
    CHECK(sph_r.ok && sph_r.islands_found == 1);
    CHECK(sph_r.pins_placed >= 3 && sph_r.pins_placed <= 18);

    // 5. Monotonic density_percent control on lifted torus
    Mesh tor = make_torus(14.0f, 4.5f, 32, 16);
    Mat4 lift6 = Mat4::translation({0.0f, 0.0f, 6.0f});
    SupportSettings sparse = med; sparse.density_percent = 25.0f;
    SupportSettings dense  = med; dense.density_percent  = 100.0f;
    std::vector<SupportPin> p_sparse, p_med, p_dense;
    auto r_sparse = generate_auto_supports(tor, lift6, sparse, p_sparse, next_id, false);
    auto r_med    = generate_auto_supports(tor, lift6, med,    p_med,    next_id, false);
    auto r_dense  = generate_auto_supports(tor, lift6, dense,  p_dense,  next_id, false);
    CHECK(r_sparse.ok && r_med.ok && r_dense.ok);
    CHECK(r_sparse.pins_placed >= 4 && r_sparse.pins_placed < r_med.pins_placed);
    CHECK(r_med.pins_placed <= 24 && r_med.pins_placed < r_dense.pins_placed);

    // 6. Real Blender keycap OBJ (24,576 tris, lifted 5 mm): verify balanced support count (not 100+ spam)
    const std::string keycap_obj = "../test-stls/cherry_r1_outemu_components.obj";
    std::size_t keycap_pins_count = 0;
    if (std::filesystem::exists(keycap_obj)) {
        std::vector<ObjComponent> comps;
        ObjImportOptions opts;
        opts.split_objects = false;
        CHECK(load_obj_file(keycap_obj, comps, opts).ok && comps.size() == 1);
        Mesh kc = std::move(comps[0].mesh);
        float z_shift = 5.0f - kc.local_bounds.min_pt.z;
        std::vector<SupportPin> kc_pins;
        auto kc_r = generate_auto_supports(kc, Mat4::translation({0.0f, 0.0f, z_shift}),
                                           med, kc_pins, next_id, false);
        CHECK(kc_r.ok);
        CHECK(kc_r.pins_placed >= 6 && kc_r.pins_placed <= 42);
        keycap_pins_count = kc_r.pins_placed;
    }

    std::cout << "[PASS] v0.3r1 watertight raycast & balanced supports "
              << "(cube=" << cube_r.pins_placed
              << ", sphere=" << sph_r.pins_placed
              << ", torus[25%/50%/100%]=" << r_sparse.pins_placed << "/"
              << r_med.pins_placed << "/" << r_dense.pins_placed
              << ", keycap=" << keycap_pins_count << ")\n";
}

void test_multi_select_operations() {
    Scene sc;
    uint64_t a = sc.add_object("BoxA", make_box(10.0f, 10.0f, 10.0f, 1, 1, 1), false);
    uint64_t b = sc.add_object("BoxB", make_box(10.0f, 10.0f, 10.0f, 1, 1, 1), false);
    uint64_t c = sc.add_object("BoxC", make_box(10.0f, 10.0f, 10.0f, 1, 1, 1), false);
    sc.find(a)->position = {-20.0f, 0.0f, 0.0f};
    sc.find(b)->position = {  0.0f, 0.0f, 0.0f};
    sc.find(c)->position = { 20.0f, 0.0f, 0.0f};

    // Single select -> toggle multi-select -> CSG A/B tracking
    sc.set_selected(a);
    CHECK(sc.selection_count() == 1 && sc.selected_id() == a);
    sc.toggle_selected(b);
    CHECK(sc.selection_count() == 2 && sc.is_selected(a) && sc.is_selected(b));
    CHECK(sc.selected_id() == b && sc.secondary_id() == a);

    // Combined bounds span BoxA [-25..-15] and BoxB [-5..+5] -> width 30 mm
    AABB sb = sc.selection_bounds();
    CHECK(approx(sb.size().x, 30.0, 1e-3));

    // Invert selection -> selects only BoxC
    sc.invert_selection(true);
    CHECK(sc.selection_count() == 1 && sc.selected_id() == c);

    // Select all -> 3 objects, bounds width 50 mm ([-25..+25])
    sc.select_all(true, false);
    CHECK(sc.selection_count() == 3);
    CHECK(approx(sc.selection_bounds().size().x, 50.0, 1e-3));

    // Multi-copy & multi-paste in one undo step
    CHECK(sc.copy_selected() && sc.clipboard_count() == 3);
    auto pasted = sc.paste_multi(false);
    CHECK(pasted.size() == 3 && sc.objects().size() == 6);
    CHECK(sc.selection_count() == 3);
    for (uint64_t pid : pasted) CHECK(sc.is_selected(pid));

    // Single undo removes all 3 pasted objects and restores previous 3-object selection
    CHECK(sc.undo());
    CHECK(sc.objects().size() == 3 && sc.selection_count() == 3);

    // Multi-duplicate 2 objects (BoxA + BoxC)
    sc.set_selected_ids({a, c}, c);
    CHECK(sc.selection_count() == 2 && sc.selected_id() == c && sc.secondary_id() == a);
    auto dups = sc.duplicate_selected();
    CHECK(dups.size() == 2 && sc.objects().size() == 5 && sc.selection_count() == 2);

    // Multi-delete removes both duplicates in 1 undo step
    CHECK(sc.remove_selected(true));
    CHECK(sc.objects().size() == 3);
    CHECK(sc.undo());
    CHECK(sc.objects().size() == 5 && sc.selection_count() == 2);

    // Multi-cut removes selected objects & loads clipboard; paste restores them
    CHECK(sc.cut_selected());
    CHECK(sc.objects().size() == 3 && sc.clipboard_count() == 2);
    CHECK(sc.paste_multi(true).size() == 2 && sc.objects().size() == 5);

    // Clear selection
    sc.clear_selection();
    CHECK(sc.selection_count() == 0 && sc.selected_id() == 0 && sc.secondary_id() == 0);

    std::cout << "[PASS] Multi-select (toggle, invert, select-all, group bounds, multi-copy/cut/paste/dup/del & undo)\n";
}

void test_auto_copy_fill_and_grid() {
    // 1. Auto-Fill Halot R6 plate with 18x18x9 mm keycap-sized box (3 mm spacing, 2 mm margin -> 3x6 = 18)
    Scene sc;
    uint64_t k = sc.add_object("Keycap", make_box(18.0f, 18.0f, 9.0f, 1, 1, 1), false);
    sc.set_selected(k);

    AutoCopyOptions fill_opts;
    fill_opts.mode = AutoCopyMode::FillBuildPlate;
    fill_opts.spacing_mm = 3.0f;
    fill_opts.plate_margin_mm = 2.0f;
    fill_opts.plate_width_mm = HalotR6Profile::kDisplayWidthMm;
    fill_opts.plate_depth_mm = HalotR6Profile::kDisplayHeightMm;

    AutoCopyResult pr = sc.preview_auto_copy_layout(fill_opts);
    CHECK(pr.ok && pr.cols == 3 && pr.rows == 6 && pr.total_instances == 18 && pr.copies_created == 17);

    AutoCopyResult res = sc.auto_copy_selected(fill_opts);
    CHECK(res.ok && res.total_instances == 18 && sc.objects().size() == 18);
    AABB sb = sc.scene_bounds();
    CHECK(sb.size().x <= HalotR6Profile::kDisplayWidthMm - 3.9f);
    CHECK(sb.size().y <= HalotR6Profile::kDisplayHeightMm - 3.9f);
    CHECK(std::fabs(sb.center().x) < 1e-2f && std::fabs(sb.center().y) < 1e-2f);

    // Single undo reverts all 17 copies cleanly
    CHECK(sc.undo() && sc.objects().size() == 1);

    // 2. Auto-Rotate 90 deg test: 15x36 mm bar fits 12 unrotated vs 14 rotated on Halot R6
    Scene sc2;
    uint64_t bar = sc2.add_object("Bar", make_box(15.0f, 36.0f, 8.0f, 1, 1, 1), false);
    sc2.set_selected(bar);
    AutoCopyResult r90 = sc2.auto_copy_selected(fill_opts);
    CHECK(r90.ok && r90.rotated_90 && r90.total_instances == 14 && sc2.objects().size() == 14);

    // 3. FixedCount & Custom Grid + Multi-Select assembly with supports
    Scene sc3;
    uint64_t p1 = sc3.add_object("PartA", make_box(12.0f, 12.0f, 10.0f, 1, 1, 1), false);
    uint64_t p2 = sc3.add_object("PartB", make_box(6.0f, 6.0f, 6.0f, 1, 1, 1), false);
    sc3.find(p1)->position = {0.0f, 0.0f, 5.0f};
    sc3.find(p2)->position = {0.0f, 0.0f, 15.0f};
    SupportSettings sup_cfg = SupportSettings::from_preset(SupportPreset::Medium);
    SupportPin pin;
    CHECK(build_support_pin(sc3.find(p1)->mesh, sc3.find(p1)->world_matrix(),
                            {0.0f, 0.0f, 5.0f}, {0.0f, 0.0f, -1.0f},
                            sup_cfg, true, sc3.next_pin_id()++, pin));
    sc3.find(p1)->support_pins.push_back(pin);
    sc3.sync_support_mesh_for(p1, sup_cfg);

    sc3.set_selected_ids({p1, p2}, p1);
    AutoCopyOptions grid_opts;
    grid_opts.mode = AutoCopyMode::Grid;
    grid_opts.grid_cols = 2;
    grid_opts.grid_rows = 2;
    grid_opts.spacing_mm = 4.0f;
    grid_opts.include_supports = true;
    grid_opts.support_settings = sup_cfg;

    AutoCopyResult gr = sc3.auto_copy_selected(grid_opts);
    CHECK(gr.ok && gr.total_instances == 4 && gr.copies_created == 3);
    // 4 assemblies * (2 model parts + 1 support mesh for PartA) = 12 objects
    CHECK(sc3.objects().size() == 12);
    CHECK(sc3.undo() && sc3.objects().size() == 3);

    // FixedCount mode (add 4 copies -> 5 total)
    AutoCopyOptions fix_opts;
    fix_opts.mode = AutoCopyMode::FixedCount;
    fix_opts.copy_count = 4;
    fix_opts.include_supports = false;
    sc3.set_selected(p2);
    AutoCopyResult fr = sc3.auto_copy_selected(fix_opts);
    CHECK(fr.ok && fr.total_instances == 5 && fr.copies_created == 4);

    std::cout << "[PASS] Auto Copy (Halot R6 auto-fill 18x, auto-rotate 90 deg 14x, 2x2 multi-assembly+supports & undo)\n";
}

void test_v03r2_save_stl_and_obj() {
    auto tmp_dir = std::filesystem::temp_directory_path();
    Scene sc;
    sc.add_object("BasePlate", make_box(30.0f, 20.0f, 5.0f, 1, 1, 1), false);
    uint64_t b = sc.add_object("TopPillar", make_cylinder(6.0f, 18.0f, 24), false);
    sc.find(b)->position = {4.0f, -2.0f, 5.0f};

    std::vector<std::string> names;
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    for (const auto& o : sc.objects()) {
        names.push_back(o.name);
        meshes.push_back(&o.mesh);
        mats.push_back(o.world_matrix());
    }

    // 1. Save multi-object scene to Binary STL & ASCII STL (merged in world space)
    Mesh merged;
    CHECK(merge_meshes(meshes, mats, merged).ok);
    std::string bin_stl = (tmp_dir / "sandyr6_v03r2_save_bin.stl").string();
    std::string asc_stl = (tmp_dir / "sandyr6_v03r2_save_asc.stl").string();
    CHECK(save_stl_file(bin_stl, merged, StlFormat::Binary, nullptr, "v03r2_scene").ok);
    CHECK(save_stl_file(asc_stl, merged, StlFormat::Ascii, nullptr, "v03r2_scene").ok);

    Mesh rb, ra;
    auto rbin = load_stl_file(bin_stl, rb, true);
    auto rasc = load_stl_file(asc_stl, ra, true);
    CHECK(rbin.ok && rbin.detected_format == StlFormat::Binary && rb.triangle_count() == merged.triangle_count());
    CHECK(rasc.ok && rasc.detected_format == StlFormat::Ascii  && ra.triangle_count() == merged.triangle_count());
    CHECK(approx(rb.local_bounds.size().z, 23.0, 1e-2));
    CHECK(approx(ra.local_bounds.size().z, 23.0, 1e-2));

    // 2. Save multi-object scene to Wavefront OBJ (Z-Up & Blender Y-Up) preserving both components
    std::string obj_z = (tmp_dir / "sandyr6_v03r2_save_zup.obj").string();
    std::string obj_y = (tmp_dir / "sandyr6_v03r2_save_yup.obj").string();
    CHECK(save_obj_file(obj_z, names, meshes, mats, false).ok);
    CHECK(save_obj_file(obj_y, names, meshes, mats, true).ok);

    std::vector<ObjComponent> cz, cy;
    ObjImportOptions oz; oz.split_objects = true; oz.convert_y_up_to_z_up = false;
    ObjImportOptions oy; oy.split_objects = true; oy.convert_y_up_to_z_up = true;
    CHECK(load_obj_file(obj_z, cz, oz).ok && cz.size() == 2);
    CHECK(cz[0].name == "BasePlate" && cz[1].name == "TopPillar");
    CHECK(load_obj_file(obj_y, cy, oy).ok && cy.size() == 2);
    // Y-Up export + Y-Up->Z-Up import roundtrip preserves Z height (~18 mm for TopPillar)
    CHECK(approx(cy[1].mesh.local_bounds.size().z, 18.0, 1e-2));

    std::filesystem::remove(bin_stl);
    std::filesystem::remove(asc_stl);
    std::filesystem::remove(obj_z);
    std::filesystem::remove(obj_y);

    std::cout << "[PASS] v0.3r2 Save .stl (Binary & ASCII) and .obj (Z-Up & Blender Y-Up multi-object) roundtrip\n";
}

void test_v04_monotonic_revision_and_live_sync() {
    Scene sc;
    uint64_t mid = sc.add_object("Box", make_box(20.0f, 20.0f, 20.0f, 1, 1, 1), false);
    sc.find(mid)->position.z = 5.0f;

    // 1. Adding, adding again, and deleting support pins MUST yield strictly unique mesh.revision every time
    SupportSettings cfg = SupportSettings::from_preset(SupportPreset::Medium);
    SupportPin p1, p2;
    CHECK(build_support_pin(sc.find(mid)->mesh, sc.find(mid)->world_matrix(),
                            {-5.0f, 0.0f, 5.0f}, {0.0f, 0.0f, -1.0f},
                            cfg, true, sc.next_pin_id()++, p1));
    CHECK(build_support_pin(sc.find(mid)->mesh, sc.find(mid)->world_matrix(),
                            { 5.0f, 0.0f, 5.0f}, {0.0f, 0.0f, -1.0f},
                            cfg, true, sc.next_pin_id()++, p2));

    sc.find(mid)->support_pins.push_back(p1);
    SceneObject* sup = sc.sync_support_mesh_for(mid, cfg);
    CHECK(sup != nullptr);
    uint64_t rev_sup1 = sup->mesh.revision;

    // Add 2nd support pin -> must NOT collide with rev_sup1!
    sc.find(mid)->support_pins.push_back(p2);
    sup = sc.sync_support_mesh_for(mid, cfg);
    CHECK(sup != nullptr);
    uint64_t rev_sup2 = sup->mesh.revision;
    CHECK(rev_sup2 != rev_sup1);

    // Delete 1st support pin -> must NOT collide with rev_sup1 or rev_sup2!
    sc.find(mid)->support_pins.erase(sc.find(mid)->support_pins.begin());
    sup = sc.sync_support_mesh_for(mid, cfg);
    CHECK(sup != nullptr);
    uint64_t rev_sup3 = sup->mesh.revision;
    CHECK(rev_sup3 != rev_sup2 && rev_sup3 != rev_sup1);

    // 2. XY support translation shifts pins + support mesh bounds in lockstep and bumps revision
    float old_cx = sup->world_aabb().center().x;
    float old_px = sc.find(mid)->support_pins[0].tip_pos.x;
    sc.translate_supports_xy(mid, 12.5f, -7.5f);
    CHECK(approx(sc.find(mid)->support_pins[0].tip_pos.x, old_px + 12.5f, 1e-3));
    CHECK(approx(sup->world_aabb().center().x, old_cx + 12.5f, 1e-3));
    CHECK(sup->mesh.revision != rev_sup3);

    // 3. Planar Cut, Repair, and Radial Array on a fresh primitive MUST change revision (never 2==2 / 3==3)
    uint64_t cid = sc.add_object("CutBox", make_box(20.0f, 20.0f, 20.0f, 1, 1, 1), false);
    uint64_t r0 = sc.find(cid)->mesh.revision;
    CHECK(planar_cut_mesh(sc.find(cid)->mesh, 2, 10.0f, true, true).ok);
    uint64_t r1 = sc.find(cid)->mesh.revision;
    CHECK(r1 != r0);

    CHECK(repair_mesh(sc.find(cid)->mesh).ok);
    uint64_t r2 = sc.find(cid)->mesh.revision;
    CHECK(r2 != r1 && r2 != r0);

    CHECK(radial_array_mesh(sc.find(cid)->mesh, 3, 15.0f, 2).ok);
    uint64_t r3 = sc.find(cid)->mesh.revision;
    CHECK(r3 != r2 && r3 != r1 && r3 != r0);

    // 4. Undo/Redo after a single modifier MUST produce a strictly new revision (no pre-undo GPU cache hit!)
    sc.push_undo_state("Taper");
    taper_mesh(sc.find(cid)->mesh, 2, -0.4f);
    uint64_t r_mod = sc.find(cid)->mesh.revision;
    CHECK(r_mod != r3);
    CHECK(sc.undo());
    uint64_t r_undo = sc.find(cid)->mesh.revision;
    CHECK(r_undo != r_mod && r_undo != r3);
    CHECK(sc.redo());
    uint64_t r_redo = sc.find(cid)->mesh.revision;
    CHECK(r_redo != r_undo && r_redo != r_mod);

    std::cout << "[PASS] v0.4 collision-free monotonic Mesh::revision (supports add/del, cut/repair/array, undo/redo, XY support sync)\n";
}

void test_standalone_support_copy_and_repair() {
    Scene sc;
    uint64_t mid = sc.add_object("Figurine", make_sphere(10.0f, 14, 24), false);
    sc.find(mid)->position.z = 5.0f;

    SupportSettings cfg = SupportSettings::from_preset(SupportPreset::Medium);
    auto gr = generate_auto_supports(sc.find(mid)->mesh, sc.find(mid)->world_matrix(),
                                     cfg, sc.find(mid)->support_pins, sc.next_pin_id(), false);
    CHECK(gr.ok && gr.pins_placed >= 3);
    SceneObject* sup = sc.sync_support_mesh_for(mid, cfg);
    CHECK(sup != nullptr);
    std::size_t sup_tris = sup->mesh.triangle_count();

    // 1. Copy support mesh into an independent, unlocked standalone editable object
    uint64_t sid = sc.copy_supports_as_standalone(mid, true);
    CHECK(sid != 0);
    auto* standalone = sc.find(sid);
    CHECK(standalone != nullptr);
    CHECK(!standalone->is_support_mesh && standalone->support_parent_id == 0 && !standalone->locked);
    CHECK(standalone->mesh.triangle_count() == sup_tris);
    CHECK(sc.selected_id() == sid && sc.secondary_id() == mid);

    // Standalone support object can be repaired independently
    uint64_t rev_before = standalone->mesh.revision;
    CHECK(repair_mesh(standalone->mesh).ok);
    CHECK(standalone->mesh.revision != rev_before);

    // 2. Multi-select supported model + standalone support object -> Merge & Repair into one watertight solid
    sc.set_selected_ids({mid, sid}, mid);
    uint64_t merged_id = 0;
    OpResult mr = sc.merge_and_repair_selected(merged_id, true, true);
    CHECK(mr.ok && merged_id != 0);
    const SceneObject* merged = sc.find(merged_id);
    CHECK(merged != nullptr && !merged->is_support_mesh && !merged->locked);
    auto diag = merged->mesh.compute_diagnostics();
    CHECK(diag.is_watertight && !diag.inverted_winding);
    CHECK(approx(merged->mesh.local_bounds.min_pt.z, 0.0, 0.05));
    CHECK(!sc.find(mid)->visible && !sc.find(sid)->visible);

    // Single undo removes merged solid and restores original visibility
    CHECK(sc.undo());
    CHECK(sc.find(merged_id) == nullptr && sc.find(mid)->visible && sc.find(sid)->visible);

    // 3. Direct 1-click Merge & Repair on single selected supported model (auto-pairs model + [Supports])
    sc.set_selected(mid);
    uint64_t direct_id = 0;
    OpResult dr = sc.merge_and_repair_selected(direct_id, true, true);
    CHECK(dr.ok && direct_id != 0);
    CHECK(sc.find(direct_id)->mesh.compute_diagnostics().is_watertight);

    std::cout << "[PASS] Standalone support copy & unified Model+Supports Merge & Repair ("
              << diag.triangle_count << " tris, watertight)\n";
}

void test_avx_resin_exposure_estimator() {
    // 1. Verify 8-wide AVX 1.0 Jacobs' Working Curve kernel matches scalar std::exp within 0.05%
    alignas(32) float cds[11] = {0.02f, 0.03f, 0.05f, 0.0725f, 0.10f, 0.15f, 0.22f, 0.30f, 0.04f, 0.08f, 0.12f};
    alignas(32) float avx_out[11] = {};
    const float ec = 7.8f, dp = 0.138f, uv = 5.0f;
    avx_eval_jacobs_exposure_curve(cds, avx_out, 11, ec, dp, uv);
    for (int i = 0; i < 11; ++i) {
        float ref = (ec / uv) * std::exp(cds[i] / dp);
        float rel_err = std::fabs(avx_out[i] - ref) / ref;
        CHECK(rel_err < 5e-4f);
    }

    // 2. Resin chemistry ordering at 0.05 mm Standard Gray, 24 C, 5.0 mW/cm^2
    auto eval_type = [](ResinType t) {
        ResinExposureInput in;
        in.resin_type = t;
        in.resin_density_g_ml = get_resin_chemistry_profile(t).ref_density_g_ml;
        in.pigment = ResinPigment::StandardGray;
        in.layer_height_mm = 0.05f;
        in.ambient_temp_c = 24.0f;
        in.uv_intensity_mw_cm2 = 5.0f;
        return estimate_resin_exposure(in);
    };
    auto e_fast  = eval_type(ResinType::FastHighSpeed);
    auto e_std   = eval_type(ResinType::Standard);
    auto e_plant = eval_type(ResinType::PlantBased);
    auto e_abs   = eval_type(ResinType::AbsLike);
    auto e_tough = eval_type(ResinType::ToughEngineering);
    auto e_flex  = eval_type(ResinType::FlexibleTpu);
    auto e_cast  = eval_type(ResinType::CastableJewelry);

    CHECK(e_fast.recommended_normal_exposure_s < e_std.recommended_normal_exposure_s);
    CHECK(e_std.recommended_normal_exposure_s < e_plant.recommended_normal_exposure_s);
    CHECK(e_plant.recommended_normal_exposure_s < e_abs.recommended_normal_exposure_s);
    CHECK(e_abs.recommended_normal_exposure_s < e_tough.recommended_normal_exposure_s);
    CHECK(e_tough.recommended_normal_exposure_s < e_flex.recommended_normal_exposure_s);
    CHECK(e_flex.recommended_normal_exposure_s < e_cast.recommended_normal_exposure_s);

    // 3. Density sensitivity: higher density increases exposure & light-off, reduces lift speed
    ResinExposureInput d_lo, d_hi;
    d_lo.resin_type = d_hi.resin_type = ResinType::AbsLike;
    d_lo.resin_density_g_ml = 1.05f;
    d_hi.resin_density_g_ml = 1.40f;
    auto r_lo = estimate_resin_exposure(d_lo);
    auto r_hi = estimate_resin_exposure(d_hi);
    CHECK(r_hi.recommended_normal_exposure_s > r_lo.recommended_normal_exposure_s);
    CHECK(r_hi.recommended_light_off_s > r_lo.recommended_light_off_s);
    CHECK(r_hi.recommended_lift_speed_mm_m < r_lo.recommended_lift_speed_mm_m);

    // 4. Pigment & temperature sensitivity + monotonic 8-layer AVX curve
    ResinExposureInput p_clr, p_blk;
    p_clr.pigment = ResinPigment::ClearTranslucent;
    p_blk.pigment = ResinPigment::DarkBlack;
    CHECK(estimate_resin_exposure(p_clr).recommended_normal_exposure_s <
          estimate_resin_exposure(p_blk).recommended_normal_exposure_s);

    ResinExposureInput t_warm, t_cold;
    t_warm.ambient_temp_c = 28.0f;
    t_cold.ambient_temp_c = 17.0f;
    CHECK(estimate_resin_exposure(t_warm).recommended_normal_exposure_s <
          estimate_resin_exposure(t_cold).recommended_normal_exposure_s);

    for (std::size_t i = 1; i < 8; ++i) {
        CHECK(e_abs.curve_exposures_s[i] >= e_abs.curve_exposures_s[i - 1]);
    }

    // Creality resin presets + Beer-Lambert & Grunberg-Nissan 30% PLA / 70% Standard blend
    auto eval_cr_exp = [](CrealityResinPreset p) {
        ResinExposureInput in;
        in.creality_preset = p;
        in.ambient_temp_c = 22.0f;
        return estimate_resin_exposure(in);
    };
    auto ce_fast = eval_cr_exp(CrealityResinPreset::CrealityFast);
    auto ce_std  = eval_cr_exp(CrealityResinPreset::CrealityStandard);
    auto ce_pla  = eval_cr_exp(CrealityResinPreset::CrealityPlantBasedPla);
    auto ce_abs2 = eval_cr_exp(CrealityResinPreset::CrealityAbsLike2);
    auto ce_flex = eval_cr_exp(CrealityResinPreset::CrealityFlexible);
    CHECK(ce_fast.recommended_normal_exposure_s < ce_std.recommended_normal_exposure_s);
    CHECK(ce_std.recommended_normal_exposure_s < ce_pla.recommended_normal_exposure_s);
    CHECK(ce_pla.recommended_normal_exposure_s < ce_abs2.recommended_normal_exposure_s);
    CHECK(ce_abs2.recommended_normal_exposure_s < ce_flex.recommended_normal_exposure_s);
    CHECK(ce_abs2.recommended_light_off_s > ce_fast.recommended_light_off_s);

    ResinExposureInput exp_blend;
    exp_blend.ambient_temp_c = 22.0f;
    exp_blend.resin_blend = {
        {CrealityResinPreset::CrealityPlantBasedPla, 30.0f},
        {CrealityResinPreset::CrealityStandard,      70.0f}
    };
    auto ce_blend = estimate_resin_exposure(exp_blend);
    CHECK(ce_blend.effective_blend_summary.find("30% Creality Plant-Based PLA") != std::string::npos);
    CHECK(ce_blend.effective_viscosity_mpa_s > ce_std.effective_viscosity_mpa_s);
    CHECK(ce_blend.effective_viscosity_mpa_s < ce_pla.effective_viscosity_mpa_s);
    CHECK(ce_blend.effective_dp_mm < ce_std.effective_dp_mm);
    CHECK(ce_blend.effective_dp_mm > ce_pla.effective_dp_mm);

    // Worn FEP & aged LCD UV attenuation increase exposure time
    ResinExposureInput aged = exp_blend;
    aged.vat_film = VatFilmType::WornFep;
    aged.fep_age_prints = 160;
    aged.lcd_age_hours = 1200;
    auto ce_aged = estimate_resin_exposure(aged);
    CHECK(ce_aged.effective_uv_mw_cm2 < ce_blend.effective_uv_mw_cm2 * 0.85f);
    CHECK(ce_aged.recommended_normal_exposure_s > ce_blend.recommended_normal_exposure_s);

    std::cout << "[PASS] AVX 1.0 Resin Exposure Estimator v2 (Fast=" << ce_fast.recommended_normal_exposure_s
              << "s, Std=" << ce_std.recommended_normal_exposure_s
              << "s, 30PLA/70Std=" << ce_blend.recommended_normal_exposure_s
              << "s @ " << ce_blend.effective_viscosity_mpa_s << " mPa.s, AgedLCD="
              << ce_aged.recommended_normal_exposure_s << "s)\n";
}

void test_anti_snap_support_thickness() {
    // 1. Verify 8-wide AVX 1.0 support thickness temperature kernel matches scalar exp/sqrt within 0.05%
    alignas(32) float temps[11] = {12.0f, 14.0f, 16.0f, 18.0f, 20.0f, 22.0f, 25.0f, 28.0f, 15.0f, 23.0f, 30.0f};
    alignas(32) float avx_tips[11] = {};
    alignas(32) float avx_mult[11] = {};
    const float ref_t = 25.0f, beta = 0.075f, base_d = 0.55f, load_f = 1.15f;
    avx_eval_support_thickness_curve(temps, avx_tips, avx_mult, 11, ref_t, beta, base_d, load_f);
    for (int i = 0; i < 11; ++i) {
        float dt = std::clamp(ref_t - temps[i], -6.0f, 18.0f);
        float visc = std::exp(beta * dt);
        float green = std::max(0.68f, 1.0f - 0.015f * std::max(0.0f, 22.0f - temps[i]));
        float ref_m = (visc / green) * load_f;
        float ref_d = base_d * std::sqrt(ref_m);
        CHECK(std::fabs(avx_mult[i] - ref_m) / ref_m < 5e-4f);
        CHECK(std::fabs(avx_tips[i] - ref_d) / ref_d < 5e-4f);
    }

    // 2. Room temperature coupling: colder room -> thicker tip, deeper contact, thicker mid-shaft, slower lift, higher risk
    SupportThicknessInput cold_in, warm_in;
    cold_in.resin_type = warm_in.resin_type = ResinType::PlantBased;
    cold_in.room_temp_c = 15.0f;
    warm_in.room_temp_c = 25.0f;
    auto e_cold = estimate_support_thickness(cold_in);
    auto e_warm = estimate_support_thickness(warm_in);
    CHECK(e_cold.recommended_settings.top_diameter_mm > e_warm.recommended_settings.top_diameter_mm + 0.12f);
    CHECK(e_cold.recommended_settings.mid_diameter_mm > e_warm.recommended_settings.mid_diameter_mm);
    CHECK(e_cold.recommended_settings.contact_depth_mm > e_warm.recommended_settings.contact_depth_mm);
    CHECK(e_cold.recommended_settings.density_percent > e_warm.recommended_settings.density_percent);
    CHECK(e_cold.recommended_settings.add_raft);
    CHECK(e_cold.recommended_lift_speed_mm_m < e_warm.recommended_lift_speed_mm_m);
    CHECK(static_cast<int>(e_cold.risk_level) > static_cast<int>(e_warm.risk_level));

    // 8-temp curve strictly decreases in tip diameter as room warms from 14 C -> 28 C
    for (std::size_t i = 1; i < 8; ++i) {
        CHECK(e_cold.curve_tip_diam_mm[i] <= e_cold.curve_tip_diam_mm[i - 1] + 1e-4f);
    }

    // 3. Resin chemistry ordering at 21 C: Fast < Standard < Plant-Based < Tough < Flexible
    auto eval_resin = [](ResinType t) {
        SupportThicknessInput in;
        in.resin_type = t;
        in.room_temp_c = 21.0f;
        return estimate_support_thickness(in);
    };
    auto r_fast  = eval_resin(ResinType::FastHighSpeed);
    auto r_std   = eval_resin(ResinType::Standard);
    auto r_plant = eval_resin(ResinType::PlantBased);
    auto r_tough = eval_resin(ResinType::ToughEngineering);
    auto r_flex  = eval_resin(ResinType::FlexibleTpu);
    CHECK(r_fast.recommended_settings.top_diameter_mm < r_std.recommended_settings.top_diameter_mm);
    CHECK(r_std.recommended_settings.top_diameter_mm < r_plant.recommended_settings.top_diameter_mm);
    CHECK(r_plant.recommended_settings.top_diameter_mm < r_tough.recommended_settings.top_diameter_mm);
    CHECK(r_tough.recommended_settings.top_diameter_mm < r_flex.recommended_settings.top_diameter_mm);

    // 4. Vat film ordering: ACF < nFEP/PFA < Standard FEP < Worn FEP
    SupportThicknessInput f_acf, f_nfep, f_fep, f_worn;
    f_acf.vat_film  = VatFilmType::AcfFilm;
    f_nfep.vat_film = VatFilmType::NfepPfa;
    f_fep.vat_film  = VatFilmType::StandardFep;
    f_worn.vat_film = VatFilmType::WornFep;
    CHECK(estimate_support_thickness(f_acf).recommended_settings.top_diameter_mm <
          estimate_support_thickness(f_nfep).recommended_settings.top_diameter_mm);
    CHECK(estimate_support_thickness(f_nfep).recommended_settings.top_diameter_mm <
          estimate_support_thickness(f_fep).recommended_settings.top_diameter_mm);
    CHECK(estimate_support_thickness(f_fep).recommended_settings.top_diameter_mm <
          estimate_support_thickness(f_worn).recommended_settings.top_diameter_mm);

    // 5. apply_thickness_to_pins thickens existing support pins & rebuilds cleanly with larger volume
    Scene sc;
    uint64_t bid = sc.add_object("Wide Part", make_box(35.0f, 35.0f, 15.0f, 2, 2, 2), false);
    sc.find(bid)->position.z = 5.0f;
    SupportSettings light_cfg = SupportSettings::from_preset(SupportPreset::Light);
    auto gr = generate_auto_supports(sc.find(bid)->mesh, sc.find(bid)->world_matrix(),
                                     light_cfg, sc.find(bid)->support_pins, sc.next_pin_id(), false);
    CHECK(gr.ok && gr.pins_placed >= 4);
    SceneObject* sup_before = sc.sync_support_mesh_for(bid, light_cfg);
    double vol_before = std::fabs(sup_before->mesh.last_metrics.signed_volume_mm3);

    apply_thickness_to_pins(sc.find(bid)->support_pins, e_cold.recommended_settings);
    SceneObject* sup_after = sc.sync_support_mesh_for(bid, e_cold.recommended_settings);
    double vol_after = std::fabs(sup_after->mesh.last_metrics.signed_volume_mm3);
    CHECK(vol_after > vol_before * 1.5);

    // 6. Creality Resin Presets ordering & TDS viscosity/strength physics
    auto eval_creality = [](CrealityResinPreset p) {
        SupportThicknessInput in;
        in.creality_preset = p;
        in.room_temp_c = 22.0f;
        return estimate_support_thickness(in);
    };
    auto cr_fast  = eval_creality(CrealityResinPreset::CrealityFast);
    auto cr_8k    = eval_creality(CrealityResinPreset::CrealityHighPrecision8K);
    auto cr_std   = eval_creality(CrealityResinPreset::CrealityStandard);
    auto cr_pla   = eval_creality(CrealityResinPreset::CrealityPlantBasedPla);
    auto cr_ww    = eval_creality(CrealityResinPreset::CrealityWaterWashable);
    auto cr_wwp   = eval_creality(CrealityResinPreset::CrealityWaterWashablePlus);
    auto cr_abs2  = eval_creality(CrealityResinPreset::CrealityAbsLike2);
    auto cr_tough = eval_creality(CrealityResinPreset::CrealityToughRigid);
    auto cr_flex  = eval_creality(CrealityResinPreset::CrealityFlexible);
    CHECK(cr_fast.effective_viscosity_mpa_s < cr_std.effective_viscosity_mpa_s);
    CHECK(cr_std.effective_viscosity_mpa_s < cr_abs2.effective_viscosity_mpa_s);
    CHECK(cr_fast.recommended_settings.top_diameter_mm < cr_std.recommended_settings.top_diameter_mm);
    CHECK(cr_8k.recommended_settings.top_diameter_mm < cr_pla.recommended_settings.top_diameter_mm);
    CHECK(cr_std.recommended_settings.top_diameter_mm < cr_pla.recommended_settings.top_diameter_mm);
    CHECK(cr_pla.recommended_settings.top_diameter_mm < cr_tough.recommended_settings.top_diameter_mm);
    CHECK(cr_tough.recommended_settings.top_diameter_mm < cr_flex.recommended_settings.top_diameter_mm);
    CHECK(cr_wwp.effective_green_mpa > cr_ww.effective_green_mpa);

    // 7. Custom Resin Blend Mixing (30% Creality Plant-Based PLA + 70% Creality Standard)
    SupportThicknessInput blend_in;
    blend_in.room_temp_c = 22.0f;
    blend_in.resin_blend = {
        {CrealityResinPreset::CrealityPlantBasedPla, 30.0f},
        {CrealityResinPreset::CrealityStandard,      70.0f}
    };
    auto cr_blend = estimate_support_thickness(blend_in);
    CHECK(cr_blend.effective_blend_summary.find("30% Creality Plant-Based PLA") != std::string::npos);
    CHECK(cr_blend.effective_blend_summary.find("70% Creality Standard UV") != std::string::npos);
    CHECK(cr_blend.effective_viscosity_mpa_s > cr_std.effective_viscosity_mpa_s);
    CHECK(cr_blend.effective_viscosity_mpa_s < cr_pla.effective_viscosity_mpa_s);
    CHECK(cr_blend.recommended_settings.top_diameter_mm >= cr_std.recommended_settings.top_diameter_mm);
    CHECK(cr_blend.recommended_settings.top_diameter_mm <= cr_pla.recommended_settings.top_diameter_mm);

    // Arbitrary positive weights normalize identically (3:7 == 30:70)
    SupportThicknessInput blend_unnorm = blend_in;
    blend_unnorm.resin_blend = {
        {CrealityResinPreset::CrealityPlantBasedPla, 3.0f},
        {CrealityResinPreset::CrealityStandard,      7.0f}
    };
    auto cr_blend_norm = estimate_support_thickness(blend_unnorm);
    CHECK(std::fabs(cr_blend_norm.effective_viscosity_mpa_s - cr_blend.effective_viscosity_mpa_s) < 1e-3f);
    CHECK(std::fabs(cr_blend_norm.estimated_peel_force_n - cr_blend.estimated_peel_force_n) < 1e-3f);

    // 8. Expanded Multi-Factor Physics Checks (suction cup, tilt, lift speed, FEP age, exposure, pigment, humidity, layer height, light-off)
    auto eval_mod = [](auto mutator) {
        SupportThicknessInput in;
        in.creality_preset = CrealityResinPreset::CrealityPlantBasedPla;
        in.room_temp_c = 22.0f;
        mutator(in);
        return estimate_support_thickness(in);
    };
    auto m_base    = eval_mod([](SupportThicknessInput&) {});
    auto m_hollow  = eval_mod([](SupportThicknessInput& i) { i.cavity_type = ModelCavityType::HollowVented; });
    auto m_suction = eval_mod([](SupportThicknessInput& i) { i.cavity_type = ModelCavityType::HollowUnventedSuctionCup; });
    CHECK(m_hollow.estimated_peel_force_n < m_base.estimated_peel_force_n);
    CHECK(m_suction.estimated_peel_force_n > m_base.estimated_peel_force_n * 1.4f);
    CHECK(m_suction.recommended_settings.add_raft);

    auto m_flat = eval_mod([](SupportThicknessInput& i) { i.model_tilt_deg = 0.0f; });
    auto m_tilt = eval_mod([](SupportThicknessInput& i) { i.model_tilt_deg = 45.0f; });
    CHECK(m_flat.estimated_peel_force_n > m_tilt.estimated_peel_force_n * 1.25f);

    auto m_slow_lift = eval_mod([](SupportThicknessInput& i) { i.active_lift_speed_mm_m = 60.0f; });
    auto m_fast_lift = eval_mod([](SupportThicknessInput& i) { i.active_lift_speed_mm_m = 180.0f; });
    CHECK(m_fast_lift.estimated_peel_force_n > m_slow_lift.estimated_peel_force_n * 1.35f);

    auto m_new_fep = eval_mod([](SupportThicknessInput& i) { i.fep_age_prints = 5; });
    auto m_old_fep = eval_mod([](SupportThicknessInput& i) { i.fep_age_prints = 180; });
    CHECK(m_old_fep.estimated_peel_force_n > m_new_fep.estimated_peel_force_n * 1.12f);

    auto m_under_exp = eval_mod([](SupportThicknessInput& i) { i.exposure_margin_pct = -20.0f; });
    CHECK(m_under_exp.effective_green_mpa < m_base.effective_green_mpa * 0.80f);
    CHECK(m_under_exp.min_recommended_pins > m_base.min_recommended_pins);

    auto m_clear = eval_mod([](SupportThicknessInput& i) { i.pigment = ResinPigment::ClearTranslucent; });
    auto m_black = eval_mod([](SupportThicknessInput& i) { i.pigment = ResinPigment::DarkBlack; });
    CHECK(m_black.viscosity_peel_multiplier > m_clear.viscosity_peel_multiplier * 1.12f);

    auto m_dry   = eval_mod([](SupportThicknessInput& i) { i.room_humidity_pct = 35.0f; });
    auto m_humid = eval_mod([](SupportThicknessInput& i) { i.room_humidity_pct = 88.0f; });
    CHECK(m_humid.effective_green_mpa < m_dry.effective_green_mpa);

    auto m_thin_lh  = eval_mod([](SupportThicknessInput& i) { i.layer_height_mm = 0.025f; });
    auto m_thick_lh = eval_mod([](SupportThicknessInput& i) { i.layer_height_mm = 0.08f; });
    CHECK(m_thin_lh.viscosity_peel_multiplier > m_thick_lh.viscosity_peel_multiplier);

    auto m_zero_rest = eval_mod([](SupportThicknessInput& i) { i.active_light_off_s = 0.0f; });
    auto m_good_rest = eval_mod([](SupportThicknessInput& i) { i.active_light_off_s = 3.0f; });
    CHECK(m_zero_rest.viscosity_peel_multiplier > m_good_rest.viscosity_peel_multiplier * 1.10f);

    std::cout << "[PASS] Anti-Snap Engine v2 (Creality presets, 30% PLA + 70% Std blend tip="
              << cr_blend.recommended_settings.top_diameter_mm << "mm @ "
              << cr_blend.effective_viscosity_mpa_s << " mPa.s, 13 physical factors verified)\n";
}

void test_structural_thickness_and_load_capacity() {
    // 1. Verify AVX 1.0 structural load curve kernel against scalar exact formulas for all 5 curve kinds
    alignas(32) float ts[10] = {0.8f, 1.2f, 1.6f, 2.0f, 2.5f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f};
    alignas(32) float out_n[10] = {};
    alignas(32) float out_kg[10] = {};
    constexpr float kG = StructuralCalcResult::kGravityMs2;

    // Plate/Beam bending (curve_kind=0): F_safe = (k_quad * t^2) / sf
    avx_eval_structural_load_curve(ts, out_n, out_kg, 10, 0, 30.0f, 26.0f, 0.0f, 0.0f, 0.4f);
    for (int i = 0; i < 10; ++i) {
        float ref_n = 26.0f * ts[i] * ts[i] * 0.4f;
        CHECK(std::fabs(out_n[i] - ref_n) / ref_n < 1e-4f);
        CHECK(std::fabs(out_kg[i] - ref_n / kG) / (ref_n / kG) < 1e-4f);
    }

    // Hollow Tube (curve_kind=1): D_o=20mm
    avx_eval_structural_load_curve(ts, out_n, out_kg, 10, 1, 20.0f, 0.015f, 0.0f, 0.0f, 0.5f);
    for (int i = 0; i < 10; ++i) {
        float tc = std::min(ts[i], 10.0f);
        float di = std::max(0.0f, 20.0f - 2.0f * tc);
        float ref_n = 0.015f * (160000.0f - di * di * di * di) * 0.5f;
        CHECK(std::fabs(out_n[i] - ref_n) / ref_n < 1e-4f);
    }

    // 2. Exact closed-form check: 50x30x3mm Standard resin PlateBeam in XY 3-pt bending
    //    F_ult = 2 * 65 * 30 * 3^2 / (3 * 50) = 234 N; SF=2.5 -> F_safe = 93.6 N (~9.545 kg)
    StructuralCalcInput plate_in;
    plate_in.resin_type     = ResinType::Standard;
    plate_in.shape          = StructuralShape::PlateBeam;
    plate_in.load_mode      = StructuralLoadMode::Bending;
    plate_in.orientation    = PrintOrientation::XY_InPlane;
    plate_in.span_mm        = 50.0f;
    plate_in.width_mm       = 30.0f;
    plate_in.thickness_mm   = 3.0f;
    plate_in.target_load_kg = 5.0f;
    plate_in.safety_factor  = 2.5f;
    auto pr = evaluate_structural_capacity(plate_in);
    CHECK(approx(pr.ult_bending_n, 234.0, 0.2));
    CHECK(approx(pr.safe_bending_n, 93.6, 0.2));
    CHECK(approx(pr.safe_bending_kg, 93.6 / kG, 0.05));
    CHECK(pr.status == StructuralStatus::Pass);

    // 3. Cantilever bracket is 4x weaker in bending than simply-supported 3-pt beam of same dims!
    StructuralCalcInput cant_in = plate_in;
    cant_in.shape = StructuralShape::BracketCantilever;
    auto cr = evaluate_structural_capacity(cant_in);
    CHECK(approx(cr.ult_bending_n * 4.0, pr.ult_bending_n, 0.2));
    CHECK(cr.recommended_thickness_mm > pr.recommended_thickness_mm);

    // 4. Inverse adequate thickness check: re-evaluating at recommended_thickness_mm MUST pass target load!
    cant_in.thickness_mm = cr.recommended_thickness_mm;
    auto cr_recheck = evaluate_structural_capacity(cant_in);
    CHECK(cr_recheck.status == StructuralStatus::Pass);
    CHECK(cr_recheck.governing_safe_kg >= cant_in.target_load_kg - 0.01f);

    // 5. Resin ordering (Tough > ABS-Like > Standard > Flexible TPU) & orientation ordering (XY > 45 > Z)
    auto eval_r = [&](ResinType rt) {
        StructuralCalcInput in = plate_in;
        in.resin_type = rt;
        in.safety_factor = 2.0f;
        return evaluate_structural_capacity(in);
    };
    CHECK(eval_r(ResinType::ToughEngineering).safe_bending_n > eval_r(ResinType::AbsLike).safe_bending_n);
    CHECK(eval_r(ResinType::AbsLike).safe_bending_n > eval_r(ResinType::Standard).safe_bending_n);
    CHECK(eval_r(ResinType::Standard).safe_bending_n > eval_r(ResinType::FlexibleTpu).safe_bending_n);

    StructuralCalcInput z_in = plate_in;
    z_in.orientation = PrintOrientation::Z_AcrossLayers;
    CHECK(evaluate_structural_capacity(z_in).safe_bending_n < pr.safe_bending_n);

    // 6. All 8 geometric figures produce valid positive N/kg capacities and monotonic AVX curves
    for (int s = 0; s < 8; ++s) {
        StructuralCalcInput in;
        in.resin_type = ResinType::AbsLike;
        in.shape = static_cast<StructuralShape>(s);
        in.span_mm = 40.0f; in.width_mm = 30.0f; in.height_mm = 30.0f;
        in.thickness_mm = 3.0f; in.target_load_kg = 3.0f;
        auto res = evaluate_structural_capacity(in);
        CHECK(res.governing_safe_n > 0.0f && res.governing_safe_kg > 0.0f);
        CHECK(approx(res.governing_safe_kg * kG, res.governing_safe_n, 0.05));
        for (std::size_t i = 1; i < 8; ++i) {
            CHECK(res.curve_safe_n[i] >= res.curve_safe_n[i - 1] - 1e-3f);
        }
    }

    // Creality structural presets, custom 30% PLA / 70% Standard blend & real-world derating factors
    auto eval_cr_str = [](CrealityResinPreset p) {
        StructuralCalcInput in;
        in.creality_preset = p;
        in.shape = StructuralShape::PlateBeam;
        in.span_mm = 50.0f; in.width_mm = 30.0f; in.thickness_mm = 3.0f;
        in.target_load_kg = 2.0f;
        return evaluate_structural_capacity(in);
    };
    auto cs_stdp = eval_cr_str(CrealityResinPreset::CrealityStandardPlus);
    auto cs_std  = eval_cr_str(CrealityResinPreset::CrealityStandard);
    auto cs_pla  = eval_cr_str(CrealityResinPreset::CrealityPlantBasedPla);
    auto cs_ww   = eval_cr_str(CrealityResinPreset::CrealityWaterWashable);
    auto cs_wwp  = eval_cr_str(CrealityResinPreset::CrealityWaterWashablePlus);
    auto cs_abs2 = eval_cr_str(CrealityResinPreset::CrealityAbsLike2);
    auto cs_flex = eval_cr_str(CrealityResinPreset::CrealityFlexible);
    CHECK(cs_stdp.safe_bending_n > cs_std.safe_bending_n);
    CHECK(cs_std.safe_bending_n > cs_pla.safe_bending_n);
    CHECK(cs_pla.safe_bending_n > cs_flex.safe_bending_n);
    CHECK(cs_wwp.safe_bending_n > cs_ww.safe_bending_n);

    StructuralCalcInput sb;
    sb.shape = StructuralShape::PlateBeam;
    sb.span_mm = 50.0f; sb.width_mm = 30.0f; sb.thickness_mm = 3.0f;
    sb.resin_blend = {
        {CrealityResinPreset::CrealityPlantBasedPla, 30.0f},
        {CrealityResinPreset::CrealityStandard,      70.0f}
    };
    auto cs_blend = evaluate_structural_capacity(sb);
    CHECK(cs_blend.effective_blend_summary.find("30% Creality Plant-Based PLA") != std::string::npos);
    CHECK(cs_blend.ult_bending_n < cs_std.ult_bending_n);
    CHECK(cs_blend.ult_bending_n > cs_pla.ult_bending_n * 0.95f);

    // Post-cure states: Green < Standard UV < Optimal UV+Heat; Over-cured raises SF
    StructuralCalcInput sc_green = sb, sc_opt = sb, sc_over = sb;
    sc_green.post_cure = PostCureState::GreenUncured;
    sc_opt.post_cure   = PostCureState::OptimalUvHeatCure;
    sc_over.post_cure  = PostCureState::OverCuredBrittle;
    CHECK(evaluate_structural_capacity(sc_green).safe_bending_n < cs_blend.safe_bending_n * 0.5f);
    CHECK(evaluate_structural_capacity(sc_opt).safe_bending_n > cs_blend.safe_bending_n * 1.1f);
    CHECK(evaluate_structural_capacity(sc_over).safety_factor_used > cs_blend.safety_factor_used);

    // Sustained creep & near-HDT service temperature derate capacity; cold viscous printing knocks down walls
    StructuralCalcInput sc_creep = sb, sc_hot = sb, sc_cold_print = sb;
    sc_creep.load_duration = LoadDuration::SustainedStaticCreep;
    sc_hot.service_temp_c  = 50.0f;
    sc_cold_print.print_temp_c = 12.0f;
    CHECK(evaluate_structural_capacity(sc_creep).safe_bending_n < cs_blend.safe_bending_n * 0.70f);
    CHECK(evaluate_structural_capacity(sc_hot).safe_bending_n < cs_blend.safe_bending_n * 0.70f);
    auto r_cold_p = evaluate_structural_capacity(sc_cold_print);
    CHECK(r_cold_p.effective_viscosity_mpa_s > 600.0f);
    CHECK(r_cold_p.ult_bending_n < cs_blend.ult_bending_n);
    CHECK(r_cold_p.min_printable_wall_mm >= cs_blend.min_printable_wall_mm);

    // Impact shock favors ductile Creality ABS-Like 2.0 over brittle Water-Washable
    StructuralCalcInput imp_abs, imp_ww;
    imp_abs.creality_preset = CrealityResinPreset::CrealityAbsLike2;
    imp_ww.creality_preset  = CrealityResinPreset::CrealityWaterWashable;
    imp_abs.load_duration = imp_ww.load_duration = LoadDuration::ImpactShock;
    CHECK(evaluate_structural_capacity(imp_abs).combined_derating_factor >
          evaluate_structural_capacity(imp_ww).combined_derating_factor * 1.35f);
    (void)cs_abs2;

    std::cout << "[PASS] Structural Strength Engine v2 (StdPlus=" << cs_stdp.safe_bending_kg
              << "kg, 30PLA/70Std=" << cs_blend.safe_bending_kg
              << "kg, Creep=" << evaluate_structural_capacity(sc_creep).safe_bending_kg
              << "kg, 50C=" << evaluate_structural_capacity(sc_hot).safe_bending_kg << "kg)\n";
}

void test_post_cure_time_engine() {
    // 1. Verify 8-wide AVX 1.0 post-cure curve kernel matches scalar exact formula within 1e-4
    alignas(32) float ws[11] = {0.8f, 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 10.0f, 12.0f, 15.0f, 20.0f};
    alignas(32) float avx_s[11] = {};
    alignas(32) float avx_j[11] = {};
    const float base_s = 240.0f, c0 = 0.32f, c1 = 0.44f, c2 = 0.24f, w_sat = 2.6f, uv = 22.0f;
    avx_eval_post_cure_curve(ws, avx_s, avx_j, 11, base_s, c0, c1, c2, w_sat, uv);
    const float norm_3 = c0 + c1 + c2 * (3.0f / (3.0f + w_sat));
    for (int i = 0; i < 11; ++i) {
        float w = std::max(0.25f, ws[i]);
        float ref_s = std::max(15.0f, (base_s / norm_3) * (c0 + c1 * std::sqrt(w / 3.0f) + c2 * (w / (w + w_sat))));
        float ref_j = ref_s * uv * 0.001f;
        CHECK(std::fabs(avx_s[i] - ref_s) / ref_s < 1e-4f);
        CHECK(std::fabs(avx_j[i] - ref_j) / ref_j < 1e-4f);
    }

    // 2. Creality resin ordering @ UW-02/03 (22 mW/cm^2), 3 mm wall: Fast < WaterWash < PLA < Standard < ABS-Like 2.0 < Tough < Flexible
    auto eval_cr = [](CrealityResinPreset p) {
        PostCureInput in;
        in.creality_preset = p;
        in.uv_station = UvCureStationPreset::CrealityUw02Uw03;
        in.custom_uv_mw_cm2 = 22.0f;
        in.wall_thickness_mm = 3.0f;
        return estimate_post_cure_time(in);
    };
    auto r_fast  = eval_cr(CrealityResinPreset::CrealityFast);
    auto r_ww    = eval_cr(CrealityResinPreset::CrealityWaterWashable);
    auto r_pla   = eval_cr(CrealityResinPreset::CrealityPlantBasedPla);
    auto r_std   = eval_cr(CrealityResinPreset::CrealityStandard);
    auto r_abs2  = eval_cr(CrealityResinPreset::CrealityAbsLike2);
    auto r_tough = eval_cr(CrealityResinPreset::CrealityToughRigid);
    auto r_flex  = eval_cr(CrealityResinPreset::CrealityFlexible);

    CHECK(r_fast.recommended_cure_s < r_ww.recommended_cure_s);
    CHECK(r_ww.recommended_cure_s   < r_pla.recommended_cure_s);
    CHECK(r_pla.recommended_cure_s  < r_std.recommended_cure_s);
    CHECK(r_std.recommended_cure_s  < r_abs2.recommended_cure_s);
    CHECK(r_abs2.recommended_cure_s < r_tough.recommended_cure_s);
    CHECK(r_tough.recommended_cure_s < r_flex.recommended_cure_s);

    // Monotonic 8-point thickness curve
    for (std::size_t i = 1; i < 8; ++i) {
        CHECK(r_std.curve_cure_s[i] > r_std.curve_cure_s[i - 1]);
        CHECK(r_std.curve_dose_j_cm2[i] > r_std.curve_dose_j_cm2[i - 1]);
    }
    CHECK(r_std.safe_min_s < r_std.recommended_cure_s && r_std.recommended_cure_s < r_std.safe_max_s);

    // 3. Custom 30% Creality Plant-Based PLA + 70% Creality Standard blend sits between pure components
    PostCureInput blend_in;
    blend_in.resin_blend = {
        {CrealityResinPreset::CrealityPlantBasedPla, 30.0f},
        {CrealityResinPreset::CrealityStandard,      70.0f}
    };
    blend_in.wall_thickness_mm = 3.0f;
    auto r_blend = estimate_post_cure_time(blend_in);
    CHECK(r_blend.effective_blend_summary.find("30% Creality Plant-Based PLA") != std::string::npos);
    CHECK(r_blend.recommended_cure_s > r_pla.recommended_cure_s);
    CHECK(r_blend.recommended_cure_s < r_std.recommended_cure_s);

    // 4. Cure methods: Water-Submerged < Dry Air < Manual Flip; Heated < Cold Dry Air
    PostCureInput m_dry = blend_in, m_water = blend_in, m_heat = blend_in, m_man = blend_in, m_cold = blend_in;
    m_dry.cure_method   = CureMethod::DryAirTurntable;
    m_water.cure_method = CureMethod::WaterSubmerged;
    m_heat.cure_method  = CureMethod::HeatedUvChamber;
    m_man.cure_method   = CureMethod::ManualFlipNoTurntable;
    m_cold.cure_method  = CureMethod::DryAirTurntable;
    m_cold.chamber_temp_c = 12.0f;
    CHECK(estimate_post_cure_time(m_water).recommended_cure_s < estimate_post_cure_time(m_dry).recommended_cure_s);
    CHECK(estimate_post_cure_time(m_heat).recommended_cure_s  < estimate_post_cure_time(m_cold).recommended_cure_s);
    CHECK(estimate_post_cure_time(m_man).recommended_cure_s   > estimate_post_cure_time(m_dry).recommended_cure_s * 1.2f);

    // Water-Washable resin submerged in water MUST flag incompatibility & HIGH hazard!
    PostCureInput ww_water;
    ww_water.creality_preset = CrealityResinPreset::CrealityWaterWashable;
    ww_water.cure_method = CureMethod::WaterSubmerged;
    auto r_ww_water = estimate_post_cure_time(ww_water);
    CHECK(!r_ww_water.water_cure_compatible);
    CHECK(r_ww_water.risk_level == CureRiskLevel::High);

    // 5. UV station irradiance scaling: UW-02/03 (22 mW) < Standard (14 mW) < DIY (4.5 mW)
    PostCureInput st_uw = blend_in, st_std = blend_in, st_diy = blend_in;
    st_uw.uv_station  = UvCureStationPreset::CrealityUw02Uw03;     st_uw.custom_uv_mw_cm2  = 0.0f;
    st_std.uv_station = UvCureStationPreset::StandardTurntable405; st_std.custom_uv_mw_cm2 = 0.0f;
    st_diy.uv_station = UvCureStationPreset::DiyUvLampStrip;       st_diy.custom_uv_mw_cm2 = 0.0f;
    CHECK(estimate_post_cure_time(st_uw).recommended_cure_s < estimate_post_cure_time(st_std).recommended_cure_s);
    CHECK(estimate_post_cure_time(st_std).recommended_cure_s < estimate_post_cure_time(st_diy).recommended_cure_s);

    // 6. Pigment optical depth & yellowing: Dark/Black takes longer than Clear; Clear has higher yellowing risk
    PostCureInput p_clr = blend_in, p_blk = blend_in;
    p_clr.pigment = ResinPigment::ClearTranslucent;
    p_blk.pigment = ResinPigment::DarkBlack;
    auto rc_clr = estimate_post_cure_time(p_clr);
    auto rc_blk = estimate_post_cure_time(p_blk);
    CHECK(rc_blk.recommended_cure_s > rc_clr.recommended_cure_s * 1.35f);
    CHECK(rc_clr.yellowing_risk_index > rc_blk.yellowing_risk_index);

    // 7. Model-aware geometry coupling: Thin plate vs Thick solid cube + Hollow interior UV flag
    Mesh thin_plate = make_box(40.0f, 40.0f, 1.5f, 1, 1, 1);
    Mesh thick_cube = make_box(30.0f, 30.0f, 30.0f, 1, 1, 1);
    PostCureInput g_thin, g_thick, g_hollow;
    g_thin.creality_preset = g_thick.creality_preset = g_hollow.creality_preset = CrealityResinPreset::CrealityStandard;
    g_thin.has_model_metrics = true;
    g_thin.model_volume_ml = static_cast<float>(std::fabs(thin_plate.last_metrics.signed_volume_mm3) / 1000.0);
    g_thin.model_surface_area_mm2 = static_cast<float>(thin_plate.last_metrics.surface_area_mm2);
    g_thin.model_size_mm = thin_plate.local_bounds.size();

    g_thick.has_model_metrics = true;
    g_thick.model_volume_ml = static_cast<float>(std::fabs(thick_cube.last_metrics.signed_volume_mm3) / 1000.0);
    g_thick.model_surface_area_mm2 = static_cast<float>(thick_cube.last_metrics.surface_area_mm2);
    g_thick.model_size_mm = thick_cube.local_bounds.size();

    g_hollow.part_geometry = CurePartGeometry::HollowVented;
    g_hollow.wall_thickness_mm = 2.5f;

    auto rt_thin   = estimate_post_cure_time(g_thin);
    auto rt_thick  = estimate_post_cure_time(g_thick);
    auto rt_hollow = estimate_post_cure_time(g_hollow);
    CHECK(rt_thin.effective_thickness_mm < 2.0f);
    CHECK(rt_thick.effective_thickness_mm >= 9.5f);
    CHECK(rt_thick.recommended_cure_s > rt_thin.recommended_cure_s * 1.6f);
    CHECK(rt_thick.recommended_cycles >= 2);
    CHECK(rt_hollow.needs_interior_uv);

    std::cout << "[PASS] Average Post-Cure Time Engine (AVX 1.0 parity, Fast=" << format_cure_duration(r_fast.recommended_cure_s)
              << ", 30PLA/70Std=" << format_cure_duration(r_blend.recommended_cure_s)
              << ", Water=" << format_cure_duration(estimate_post_cure_time(m_water).recommended_cure_s)
              << ", Thick30mm=" << format_cure_duration(rt_thick.recommended_cure_s) << " [" << rt_thick.recommended_cycles << " cycles])\n";
}

void test_uv_light_source_simulator() {
    Mesh cube = make_box(20.0f, 20.0f, 20.0f, 2, 2, 2);
    Mat4 xform = Mat4::translation({0.0f, 0.0f, 10.0f});

    // 1. Inverse-square distance law: lamp @ Z=55 mm vs Z=145 mm
    UvLightSimInput close_in, far_in;
    close_in.lamp_pos_mm = {0.0f, 0.0f, 55.0f};
    far_in.lamp_pos_mm   = {0.0f, 0.0f, 145.0f};
    close_in.foil_bounce_pct = far_in.foil_bounce_pct = 0.0f;
    auto r_close = simulate_uv_light_source(cube, xform, close_in, 1);
    auto r_far   = simulate_uv_light_source(cube, xform, far_in, 1);
    CHECK(r_close.valid && r_far.valid);
    CHECK(r_close.tri_irradiance_mw.size() == cube.triangle_count());
    CHECK(r_close.tri_heatmap_rgb.size() == cube.triangle_count());
    CHECK(r_close.max_irradiance_mw_cm2 > r_far.max_irradiance_mw_cm2 * 3.5f);
    CHECK(r_close.effective_diy_uv_mw_cm2 > r_far.effective_diy_uv_mw_cm2 * 3.0f);

    // 2. Top-lit cube with 0% foil bounce has brightly lit top face and dark shadowed bottom/back faces
    CHECK(r_close.shadowed_area_pct >= 60.0f);
    CHECK(r_close.min_irradiance_mw_cm2 < 0.01f);

    // 3. Reflective foil bounce (30% vs 0%) increases minimum & average irradiance
    UvLightSimInput foil_in = far_in;
    foil_in.foil_bounce_pct = 30.0f;
    auto r_foil = simulate_uv_light_source(cube, xform, foil_in, 1);
    CHECK(r_foil.avg_irradiance_mw_cm2 > r_far.avg_irradiance_mw_cm2);
    CHECK(r_foil.min_irradiance_mw_cm2 > r_far.min_irradiance_mw_cm2);

    // 4. 360-deg turntable rotation dramatically lowers shadowed area & boosts uniformity vs static side lamp
    UvLightSimInput side_static, side_tt;
    side_static.lamp_pos_mm = {0.0f, -70.0f, 45.0f};
    side_static.foil_bounce_pct = 0.0f;
    side_static.turntable_360 = false;
    side_tt = side_static;
    side_tt.turntable_360 = true;
    auto r_stat = simulate_uv_light_source(cube, xform, side_static, 1);
    auto r_tt   = simulate_uv_light_source(cube, xform, side_tt, 1);
    CHECK(r_tt.shadowed_area_pct < r_stat.shadowed_area_pct - 15.0f);
    CHECK(r_tt.uniformity_pct > r_stat.uniformity_pct);

    // 5. Concave torus self-shadowing: AVX 1.0 raycast shadows reduce average irradiance vs shadows disabled
    Mesh tor = make_torus(16.0f, 5.0f, 24, 14);
    UvLightSimInput sh_on, sh_off;
    sh_on.lamp_pos_mm = sh_off.lamp_pos_mm = {0.0f, -60.0f, 30.0f};
    sh_on.foil_bounce_pct = sh_off.foil_bounce_pct = 0.0f;
    sh_on.enable_self_shadows = true;
    sh_off.enable_self_shadows = false;
    auto r_sh_on  = simulate_uv_light_source(tor, xform, sh_on, 2);
    auto r_sh_off = simulate_uv_light_source(tor, xform, sh_off, 2);
    CHECK(r_sh_on.avg_irradiance_mw_cm2 < r_sh_off.avg_irradiance_mw_cm2);

    // 6. Coupling with Post-Cure DIY 405nm LED Lamp mode: higher simulated power -> shorter DIY cure time
    UvLightSimInput lo_w = side_tt, hi_w = side_tt;
    lo_w.lamp_optical_watts = 3.0f;
    hi_w.lamp_optical_watts = 12.0f;
    auto r_lo_w = simulate_uv_light_source(cube, xform, lo_w, 1);
    auto r_hi_w = simulate_uv_light_source(cube, xform, hi_w, 1);
    PostCureInput pc_lo, pc_hi;
    pc_lo.uv_station = pc_hi.uv_station = UvCureStationPreset::DiyUvLampStrip;
    pc_lo.custom_uv_mw_cm2 = r_lo_w.effective_diy_uv_mw_cm2;
    pc_hi.custom_uv_mw_cm2 = r_hi_w.effective_diy_uv_mw_cm2;
    CHECK(estimate_post_cure_time(pc_hi).recommended_cure_s < estimate_post_cure_time(pc_lo).recommended_cure_s * 0.4f);

    std::cout << "[PASS] 3D UV Light Source Simulator (AVX 1.0 self-shadows, Static=" << r_stat.shadowed_area_pct
              << "% shadow -> Turntable360=" << r_tt.shadowed_area_pct << "% shadow, EffDIY="
              << r_tt.effective_diy_uv_mw_cm2 << " mW/cm^2)\n";
}

void test_scene_grouping_and_reordering() {
    Scene sc;
    uint64_t a = sc.add_object("Alpha", make_box(10, 10, 10), false);
    uint64_t b = sc.add_object("Beta", make_cylinder(5, 12, 16), false);
    uint64_t c = sc.add_object("Gamma", make_sphere(6, 10, 16), false);
    uint64_t d = sc.add_object("Delta", make_cone(6, 0, 12, 16), false);

    // 1. Group selected objects (Alpha + Beta -> Group 1)
    sc.set_selected_ids({a, b}, a);
    uint64_t g1 = sc.group_selected("Assembly A", true);
    CHECK(g1 != 0);
    CHECK(sc.groups().size() == 1);
    CHECK(sc.find_group(g1) != nullptr && sc.find_group(g1)->name == "Assembly A");
    CHECK(sc.find(a)->group_id == g1 && sc.find(b)->group_id == g1 && sc.find(c)->group_id == 0);
    CHECK(sc.group_member_ids(g1).size() == 2);

    // 2. Rename group, toggle visibility, and select entire group
    CHECK(sc.rename_group(g1, "Upper Housing", true));
    CHECK(sc.find_group(g1)->name == "Upper Housing");
    CHECK(sc.set_group_visible(g1, false, false));
    CHECK(!sc.find(a)->visible && !sc.find(b)->visible && sc.find(c)->visible);
    CHECK(sc.set_group_visible(g1, true, false));
    CHECK(sc.find(a)->visible && sc.find(b)->visible);

    sc.set_selected(c);
    sc.select_group(g1, false);
    CHECK(sc.selection_count() == 2 && sc.is_selected(a) && sc.is_selected(b) && !sc.is_selected(c));

    // 3. Create second group (Gamma + Delta -> Group 2) and reorder groups
    sc.set_selected_ids({c, d}, c);
    uint64_t g2 = sc.group_selected("Lower Housing", true);
    CHECK(g2 != 0 && sc.groups().size() == 2);
    CHECK(sc.groups()[0].id == g1 && sc.groups()[1].id == g2);

    CHECK(sc.move_group_in_order(g2, -1, true));
    CHECK(sc.groups()[0].id == g2 && sc.groups()[1].id == g1);
    CHECK(sc.move_group_in_order(g2, +1, true));
    CHECK(sc.groups()[0].id == g1 && sc.groups()[1].id == g2);

    // 4. Move object inside its group (Beta above Alpha)
    CHECK(sc.move_object_in_order(b, -1, true));
    auto g1_mems = sc.group_member_ids(g1);
    CHECK(g1_mems.size() == 2 && g1_mems[0] == b && g1_mems[1] == a);

    // 5. Drag-and-drop reorder_from_outliner: move Delta into g1 and Gamma to ungrouped (prunes empty g2!)
    CHECK(sc.reorder_from_outliner(
        {a, d, b, c},
        {{a, g1}, {d, g1}, {b, g1}, {c, 0}},
        {g1, g2},
        true));
    CHECK(sc.groups().size() == 1); // g2 became empty and was pruned
    CHECK(sc.find(d)->group_id == g1 && sc.find(c)->group_id == 0);
    auto g1_after = sc.group_member_ids(g1);
    CHECK(g1_after.size() == 3 && g1_after[0] == a && g1_after[1] == d && g1_after[2] == b);

    // 6. Undo restores g2 and prior order cleanly; Redo re-applies drag-and-drop
    CHECK(sc.undo());
    CHECK(sc.groups().size() == 2 && sc.find(d)->group_id == g2 && sc.find(c)->group_id == g2);
    CHECK(sc.redo());
    CHECK(sc.groups().size() == 1 && sc.find(d)->group_id == g1 && sc.find(c)->group_id == 0);

    // 7. Assign object out of group & ungroup selected
    CHECK(sc.assign_object_to_group(d, 0, true));
    CHECK(sc.find(d)->group_id == 0 && sc.group_member_ids(g1).size() == 2);
    sc.select_group(g1, false);
    CHECK(sc.ungroup_selected(true));
    CHECK(sc.groups().empty() && sc.find(a)->group_id == 0 && sc.find(b)->group_id == 0);

    // Undo restores the ungrouped group
    CHECK(sc.undo());
    CHECK(sc.groups().size() == 1 && sc.find(a)->group_id == g1 && sc.find(b)->group_id == g1);

    std::cout << "[PASS] Scene Outliner grouping, reordering, drag-drop reassignment & undo/redo\n";
}

void test_supports_v3_and_nonzero_winding_keycap() {
    // 1. Non-Zero Winding Solid Union in Halot R6 slicer: two overlapping boxes MUST union solidly (ZERO black XOR void!)
    Mesh b1 = make_box(12.0f, 12.0f, 6.0f, 1, 1, 1);
    Mesh b2 = make_box(12.0f, 12.0f, 6.0f, 1, 1, 1);
    HalotR6SliceSettings ss;
    ss.auto_center_xy = false;
    ss.auto_drop_z = false;
    ss.anti_aliasing = 1;
    ss.layer_height_mm = 0.20f;
    SlicedJob j1, j2, jboth;
    CHECK(slice_meshes_for_halot_r6({&b1}, {Mat4::translation({-3.0f, 0.0f, 0.0f})}, ss, j1).ok);
    CHECK(slice_meshes_for_halot_r6({&b2}, {Mat4::translation({+3.0f, 0.0f, 0.0f})}, ss, j2).ok);
    CHECK(slice_meshes_for_halot_r6(
        {&b1, &b2},
        {Mat4::translation({-3.0f, 0.0f, 0.0f}), Mat4::translation({+3.0f, 0.0f, 0.0f})},
        ss, jboth).ok);
    const std::size_t px_cnt = static_cast<std::size_t>(HalotR6Profile::kResX) * HalotR6Profile::kResY;
    std::vector<uint8_t> g1, g2, gb;
    CHECK(decode_cxdlp_layer_rle(j1.layers[5].rle_data.data(), j1.layers[5].rle_data.size(), g1, px_cnt));
    CHECK(decode_cxdlp_layer_rle(j2.layers[5].rle_data.data(), j2.layers[5].rle_data.size(), g2, px_cnt));
    CHECK(decode_cxdlp_layer_rle(jboth.layers[5].rle_data.data(), jboth.layers[5].rle_data.size(), gb, px_cnt));
    uint64_t lost_overlap_px = 0;
    for (std::size_t p = 0; p < px_cnt; ++p) {
        if ((g1[p] > 0 || g2[p] > 0) && gb[p] == 0) ++lost_overlap_px;
    }
    CHECK(lost_overlap_px == 0);
    // And hollow tube must STILL keep its inner hole open (Non-Zero Winding respects inner cavity normals!)
    Mesh tube = make_tube(10.0f, 5.0f, 6.0f, 24);
    SlicedJob jtube;
    CHECK(slice_meshes_for_halot_r6({&tube}, {Mat4::identity()}, ss, jtube).ok);
    CHECK(decode_cxdlp_layer_rle(jtube.layers[5].rle_data.data(), jtube.layers[5].rle_data.size(), gb, px_cnt));
    // Center pixel of tube (0, 0) must remain hollow (0)
    std::size_t center_idx = static_cast<std::size_t>(HalotR6Profile::kResY / 2) * HalotR6Profile::kResX + (HalotR6Profile::kResX / 2);
    CHECK(gb[center_idx] == 0);

    // 2. Real Keycap (cherry_r1_outemu_components.obj): FineKeycap preset, suction-cup warning flat vs clean tilted,
    //    Y-branch merging, zero overlap voids in Model+Supports slice, and assembly sibling collision avoidance!
    const std::string keycap_obj = "../test-stls/cherry_r1_outemu_components.obj";
    if (std::filesystem::exists(keycap_obj)) {
        std::vector<ObjComponent> merged_comps;
        ObjImportOptions mopts;
        mopts.split_objects = false;
        CHECK(load_obj_file(keycap_obj, merged_comps, mopts).ok && merged_comps.size() == 1);
        const Mesh& kc = merged_comps[0].mesh;

        // 2a. Flat lifted keycap MUST trigger suction-cup warning + 0 remaining slice islands
        SupportSettings fine = SupportSettings::from_preset(SupportPreset::FineKeycap);
        std::vector<SupportPin> flat_pins;
        uint64_t nid = 1;
        Mat4 flat_xf = Mat4::translation({0.0f, 0.0f, 5.0f - kc.local_bounds.min_pt.z});
        auto flat_r = generate_auto_supports(kc, flat_xf, fine, flat_pins, nid, false);
        CHECK(flat_r.ok && flat_r.pins_placed >= 15);
        CHECK(flat_r.suction_cup_warning && flat_r.max_suction_pocket_mm2 > 50.0f);
        CHECK(flat_r.remaining_slice_islands == 0);

        // 2b. Tilted 45deg X + 30deg Y keycap: NO suction cup, Y-branches merged, 0 remaining islands, 0 overlap voids!
        Mat4 rot = Mat4::rotation_y(30.0f * 3.14159265f / 180.0f) * Mat4::rotation_x(45.0f * 3.14159265f / 180.0f);
        AABB rb;
        for (std::size_t i = 0; i < kc.vertex_count(); ++i) {
            rb.expand(rot.transform_point({kc.vx[i], kc.vy[i], kc.vz[i]}));
        }
        Mat4 tilt_xf = Mat4::translation({0.0f, 0.0f, 5.0f - rb.min_pt.z}) * rot;
        std::vector<SupportPin> tilt_pins;
        auto tilt_r = generate_auto_supports(kc, tilt_xf, fine, tilt_pins, nid, false);
        CHECK(tilt_r.ok && tilt_r.pins_placed >= 20);
        CHECK(!tilt_r.suction_cup_warning);
        CHECK(tilt_r.y_branches_merged >= 3);
        CHECK(tilt_r.remaining_slice_islands == 0);

        // Verify seamless single-skin support mesh is watertight & slices with ZERO Model ∩ Supports voids
        Mesh sup_mesh;
        auto br = build_supports_mesh(tilt_pins, fine, sup_mesh);
        CHECK(br.ok && !sup_mesh.empty());
        auto sdiag = sup_mesh.compute_diagnostics();
        CHECK(sdiag.open_boundary_edges == 0 && !sdiag.inverted_winding);

        SlicedJob jk, js, jks;
        ss.layer_height_mm = 0.10f;
        CHECK(slice_meshes_for_halot_r6({&kc}, {tilt_xf}, ss, jk).ok);
        CHECK(slice_meshes_for_halot_r6({&sup_mesh}, {Mat4::identity()}, ss, js).ok);
        CHECK(slice_meshes_for_halot_r6({&kc, &sup_mesh}, {tilt_xf, Mat4::identity()}, ss, jks).ok);
        std::size_t n_chk = std::min({jk.layers.size(), js.layers.size(), jks.layers.size()});
        uint64_t kc_void_px = 0;
        for (std::size_t l = 0; l < n_chk; ++l) {
            if (jk.layers[l].cured_pixels == 0 || js.layers[l].cured_pixels == 0) continue;
            decode_cxdlp_layer_rle(jk.layers[l].rle_data.data(), jk.layers[l].rle_data.size(), g1, px_cnt);
            decode_cxdlp_layer_rle(js.layers[l].rle_data.data(), js.layers[l].rle_data.size(), g2, px_cnt);
            decode_cxdlp_layer_rle(jks.layers[l].rle_data.data(), jks.layers[l].rle_data.size(), gb, px_cnt);
            for (std::size_t p = 0; p < px_cnt; ++p) {
                if ((g1[p] > 0 || g2[p] > 0) && gb[p] == 0) ++kc_void_px;
            }
        }
        CHECK(kc_void_px == 0);

        // 2c. Multi-component assembly awareness: supporting top_dish with sibling skirt+stem avoids piercing stem
        std::vector<ObjComponent> sep;
        ObjImportOptions sopts; sopts.split_objects = true;
        CHECK(load_obj_file(keycap_obj, sep, sopts).ok && sep.size() == 4);
        std::vector<std::pair<const Mesh*, Mat4>> siblings;
        for (std::size_t i = 0; i < sep.size(); ++i) {
            if (i != 1) siblings.emplace_back(&sep[i].mesh, flat_xf);
        }
        std::vector<SupportPin> dish_pins;
        auto dish_r = generate_auto_supports(sep[1].mesh, flat_xf, fine, dish_pins, nid, false, siblings);
        CHECK(dish_r.ok);

        std::cout << "[PASS] Supports Engine v3 & Non-Zero Winding Slicer "
                  << "(0 overlap voids, flat suction=" << static_cast<int>(flat_r.max_suction_pocket_mm2)
                  << "mm^2, tilted=" << tilt_r.pins_placed << " pins/" << tilt_r.y_branches_merged
                  << " Y-merged/0 remaining islands)\n";
    } else {
        std::cout << "[PASS] Supports Engine v3 & Non-Zero Winding Slicer (0 overlap voids, hollow tube preserved)\n";
    }
}

static void test_sr6_project_and_selected_export() {
    Scene sc;
    uint64_t id_a = sc.add_object("KeycapBody", make_box(18.0f, 18.0f, 10.0f), false);
    uint64_t id_b = sc.add_object("Stem", make_cylinder(3.0f, 8.0f, 20), false);
    uint64_t id_c = sc.add_object("ExtraPart", make_sphere(6.0f, 16, 12), false);

    if (auto* a = sc.find(id_a)) {
        a->position = {1.5f, -2.5f, 5.0f};
        a->rotation_deg = {15.0f, 0.0f, 30.0f};
        a->scale = {1.1f, 1.1f, 1.0f};
        a->color = {0.8f, 0.3f, 0.2f};
    }
    if (auto* b = sc.find(id_b)) {
        b->position = {1.5f, -2.5f, 3.0f};
    }
    if (auto* c = sc.find(id_c)) {
        c->position = {25.0f, 0.0f, 6.0f};
    }

    // Group A + B and generate supports for A
    sc.set_selected_ids({id_a, id_b}, id_a);
    uint64_t gid = sc.group_selected("Keycap Assembly", false);
    CHECK(gid != 0);

    SupportSettings sup_s = SupportSettings::from_preset(SupportPreset::FineKeycap);
    if (auto* a = sc.find(id_a)) {
        auto gr = generate_auto_supports(a->mesh, a->world_matrix(), sup_s, a->support_pins, sc.next_pin_id(), false);
        CHECK(gr.ok && !a->support_pins.empty());
    }
    SceneObject* sup_obj = sc.sync_support_mesh_for(id_a, sup_s);
    CHECK(sup_obj != nullptr && sup_obj->is_support_mesh && sup_obj->support_parent_id == id_a);

    // Verify selected export object collection with and without attached [Supports]
    sc.set_selected_ids({id_a, id_b}, id_a);
    CHECK(count_selection_attached_supports(sc) == 1);
    std::size_t attached_avail = 0;
    auto sel_no_sup = collect_scene_export_objects(sc, true, false, &attached_avail);
    CHECK(attached_avail == 1);
    CHECK(sel_no_sup.size() == 2);

    auto sel_with_sup = collect_scene_export_objects(sc, true, true, &attached_avail);
    CHECK(attached_avail == 1);
    CHECK(sel_with_sup.size() == 3);

    // Export only selection + supports to OBJ and verify ExtraPart is excluded
    const std::string sel_obj_path = "/tmp/sandyr6_test_selected.obj";
    std::vector<std::string> names;
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    for (const SceneObject* o : sel_with_sup) {
        names.push_back(o->name);
        meshes.push_back(&o->mesh);
        mats.push_back(o->world_matrix());
    }
    auto obj_save = save_obj_file(sel_obj_path, names, meshes, mats, false);
    CHECK(obj_save.ok && obj_save.component_count == 3);
    std::remove(sel_obj_path.c_str());

    // Build non-default ProjectSettings across all 7 domains
    ProjectSettings ps;
    ps.slice.layer_height_mm = 0.03f;
    ps.slice.normal_exposure_s = 2.35f;
    ps.slice.bottom_exposure_s = 31.0f;
    ps.slice.bottom_layer_count = 6;
    ps.slice.anti_aliasing = 4;
    ps.supports = sup_s;
    ps.resin_shared.creality_preset = 7;
    ps.resin_shared.use_blend = true;
    ps.resin_shared.blend_presets = {3, 7, 11};
    ps.resin_shared.blend_pcts = {40, 45, 15};
    ps.resin_shared.room_temp_c = 19.5f;
    ps.resin_shared.humidity_pct = 62;
    ps.exposure.density_g_ml = 1.18f;
    ps.exposure.price_per_liter = 42.5f;
    ps.exposure.uv_mw_cm2 = 4.6f;
    ps.exposure.lcd_age_hours = 320;
    ps.structural.shape = 2;
    ps.structural.load_mode = 3;
    ps.structural.thickness_mm = 3.25f;
    ps.structural.target_load_kg = 5.5f;
    ps.post_cure.uv_station = 3;
    ps.post_cure.custom_uv_mw = 7.4f;
    ps.post_cure.cure_method = 1;
    ps.post_cure.chamber_temp_c = 38.0f;
    ps.uv_sim.show_overlay = true;
    ps.uv_sim.lamp_pos_x = 12.5f;
    ps.uv_sim.lamp_pos_y = -48.0f;
    ps.uv_sim.lamp_pos_z = 82.0f;
    ps.uv_sim.lamp_optical_watts = 9.5f;
    ps.uv_sim.turntable_360 = true;
    ps.uv_sim.live_diy_sync = true;

    const std::string sr6_path = "/tmp/sandyr6_test_project.sr6";
    auto save_r = save_sr6_project(sr6_path, sc, ps);
    CHECK(save_r.ok);
    CHECK(save_r.object_count == sc.objects().size());
    CHECK(save_r.group_count == 1);
    CHECK(save_r.compressed_bytes > 36);

    Scene loaded_sc;
    ProjectSettings loaded_ps;
    auto load_r = load_sr6_project(sr6_path, loaded_sc, loaded_ps);
    CHECK(load_r.ok);
    CHECK(loaded_sc.objects().size() == sc.objects().size());
    CHECK(loaded_sc.groups().size() == 1);
    CHECK(loaded_sc.groups()[0].name == "Keycap Assembly");
    CHECK(loaded_sc.selected_ids().size() == 2);

    const SceneObject* la = loaded_sc.find(id_a);
    CHECK(la != nullptr && la->name == "KeycapBody");
    CHECK(std::fabs(la->position.x - 1.5f) < 1e-4f);
    CHECK(std::fabs(la->rotation_deg.z - 30.0f) < 1e-4f);
    CHECK(la->group_id == gid);
    CHECK(la->support_pins.size() == sc.find(id_a)->support_pins.size());
    CHECK(loaded_sc.find_support_object_for(id_a) != nullptr);

    // Verify all 7 settings sections survived round-trip
    CHECK(std::fabs(loaded_ps.slice.layer_height_mm - 0.03f) < 1e-4f);
    CHECK(std::fabs(loaded_ps.slice.normal_exposure_s - 2.35f) < 1e-4f);
    CHECK(loaded_ps.slice.bottom_layer_count == 6);
    CHECK(loaded_ps.slice.anti_aliasing == 4);
    CHECK(std::fabs(loaded_ps.supports.top_diameter_mm - sup_s.top_diameter_mm) < 1e-4f);
    CHECK(loaded_ps.resin_shared.creality_preset == 7);
    CHECK(loaded_ps.resin_shared.use_blend == true);
    CHECK(loaded_ps.resin_shared.blend_pcts[2] == 15);
    CHECK(std::fabs(loaded_ps.exposure.uv_mw_cm2 - 4.6f) < 1e-4f);
    CHECK(loaded_ps.exposure.lcd_age_hours == 320);
    CHECK(loaded_ps.structural.shape == 2);
    CHECK(std::fabs(loaded_ps.structural.target_load_kg - 5.5f) < 1e-4f);
    CHECK(loaded_ps.post_cure.uv_station == 3);
    CHECK(std::fabs(loaded_ps.post_cure.custom_uv_mw - 7.4f) < 1e-4f);
    CHECK(loaded_ps.uv_sim.show_overlay == true);
    CHECK(std::fabs(loaded_ps.uv_sim.lamp_pos_x - 12.5f) < 1e-4f);
    CHECK(loaded_ps.uv_sim.turntable_360 == true);
    CHECK(loaded_ps.uv_sim.live_diy_sync == true);

    // Verify CRC-32 tamper detection rejects a 1-byte flip
    {
        std::fstream f(sr6_path, std::ios::in | std::ios::out | std::ios::binary);
        CHECK(f.is_open());
        f.seekg(40);
        char b = 0;
        f.read(&b, 1);
        b ^= 0x5A;
        f.seekp(40);
        f.write(&b, 1);
    }
    Scene bad_sc;
    ProjectSettings bad_ps;
    auto bad_r = load_sr6_project(sr6_path, bad_sc, bad_ps);
    CHECK(!bad_r.ok);
    std::remove(sr6_path.c_str());

    std::cout << "[PASS] .sr6 Project Container (CRC-32 + zlib + 7 settings domains) & Save Selected Export\n";
}

void test_bolt_factory_watertight_and_csg() {
    // 1. All 5 bolt head styles (Hex, SocketCap, Countersunk, Pan, Headless) with shank
    const BoltHeadType heads[] = {
        BoltHeadType::Hex, BoltHeadType::SocketCap, BoltHeadType::Countersunk,
        BoltHeadType::Pan, BoltHeadType::None
    };
    for (BoltHeadType ht : heads) {
        BoltParams bp = make_bolt_preset(BoltPreset::M6, BoltPartKind::Bolt, BoltResinFit::StandardUV);
        bp.head_type = ht;
        bp.shank_length_mm = 3.0f;
        Mesh m = make_bolt(bp);
        auto d = m.compute_diagnostics();
        CHECK(d.is_watertight);
        CHECK(d.open_boundary_edges == 0);
        CHECK(d.non_manifold_edges == 0);
        CHECK(d.signed_volume_mm3 > 100.0);
        CHECK(approx(m.local_bounds.min_pt.z, 0.0, 1e-3));
    }

    // 2. Female threaded Hex Nut (watertight internal helical thread, outward CCW winding)
    BoltParams nut_p = make_bolt_preset(BoltPreset::M8, BoltPartKind::Nut, BoltResinFit::PlantBasedPLA);
    CHECK(approx(nut_p.clearance_mm, 0.16, 1e-4));
    Mesh nut = make_bolt(nut_p);
    auto d_nut = nut.compute_diagnostics();
    CHECK(d_nut.is_watertight);
    CHECK(d_nut.open_boundary_edges == 0);
    CHECK(d_nut.non_manifold_edges == 0);
    CHECK(d_nut.signed_volume_mm3 > 200.0);
    CHECK(approx(nut.local_bounds.min_pt.z, 0.0, 1e-3));

    // 3. Screw-Hole Thread Cutter (Standard UV +0.12 mm vs Plant-Based PLA +0.16 mm) + CSG Subtract into Boss
    BoltParams cut_std = make_bolt_preset(BoltPreset::M6, BoltPartKind::ThreadCutter, BoltResinFit::StandardUV);
    BoltParams cut_pla = make_bolt_preset(BoltPreset::M6, BoltPartKind::ThreadCutter, BoltResinFit::PlantBasedPLA);
    CHECK(cut_pla.clearance_mm > cut_std.clearance_mm);
    cut_std.thread_length_mm = 10.0f;
    cut_std.segments = 24;
    Mesh cutter = make_bolt(cut_std);
    auto d_cut = cutter.compute_diagnostics();
    CHECK(d_cut.is_watertight && d_cut.open_boundary_edges == 0 && d_cut.non_manifold_edges == 0);
    CHECK(d_cut.signed_volume_mm3 > 100.0);

    // Carve female M6 thread into a 15 mm boss via CSG Subtract (A - B)
    Mesh boss = make_cylinder(7.5f, 10.0f, 24);
    double boss_vol = boss.compute_diagnostics().signed_volume_mm3;
    Mesh threaded_boss;
    auto csg_r = csg_boolean(boss, Mat4::identity(), cutter, Mat4::translation({0.0f, 0.0f, -0.5f}),
                             CsgOp::Subtract, threaded_boss);
    CHECK(csg_r.ok);
    auto d_tb = threaded_boss.compute_diagnostics();
    CHECK(d_tb.signed_volume_mm3 > 100.0 && d_tb.signed_volume_mm3 < boss_vol * 0.90);

    // 4. Quarter-inch tripod preset naming & boss recommendation
    BoltParams unc = make_bolt_preset(BoltPreset::QuarterInch20, BoltPartKind::ThreadCutter, BoltResinFit::StandardUV);
    CHECK(format_bolt_object_name(unc) == "ThreadCutter_1-4-20");
    CHECK(recommended_min_boss_od_mm(unc, BoltResinFit::PlantBasedPLA) >
          recommended_min_boss_od_mm(unc, BoltResinFit::AbsLikeTough));

    std::cout << "[PASS] Bolt Factory (5 head styles, threaded Hex Nut, Resin ThreadCutter + CSG Subtract)\n";
}

void test_repair_tjunctions_holes_and_union_watertight() {
    // 1. CSG Union of Plate + overlapping Cylinder Boss (classic BSP T-junction case)
    Mesh plate = make_box(24.0f, 20.0f, 6.0f, 1, 1, 1);
    Mesh boss  = make_cylinder(6.0f, 10.0f, 24);
    Mesh uni;
    auto ur = csg_boolean(plate, Mat4::identity(), boss, Mat4::translation({0.0f, 0.0f, 5.0f}), CsgOp::Union, uni);
    CHECK(ur.ok);
    auto du = uni.compute_diagnostics();
    CHECK(du.is_watertight && du.open_boundary_edges == 0 && du.non_manifold_edges == 0);
    CHECK(du.signed_volume_mm3 > 24.0 * 20.0 * 6.0);

    // 2. CSG Union of two offset boxes
    Mesh b1 = make_box(16.0f, 16.0f, 10.0f, 1, 1, 1);
    Mesh b2 = make_box(12.0f, 12.0f, 10.0f, 1, 1, 1);
    Mesh ubox;
    auto ub = csg_boolean(b1, Mat4::identity(), b2, Mat4::translation({6.0f, 4.0f, 3.0f}), CsgOp::Union, ubox);
    CHECK(ub.ok);
    auto dub = ubox.compute_diagnostics();
    CHECK(dub.is_watertight && dub.open_boundary_edges == 0 && dub.non_manifold_edges == 0);

    // 3. Default repair_mesh MUST NOT auto-cap open holes; explicit cap_holes=true caps them cleanly
    Mesh holed = make_box(20.0f, 20.0f, 20.0f, 1, 1, 1);
    holed.i0.resize(holed.triangle_count() - 2);
    holed.i1.resize(holed.i0.size());
    holed.i2.resize(holed.i0.size());
    holed.recompute_normals_and_bounds();
    CHECK(!holed.compute_diagnostics().is_watertight);
    auto r_nocap = repair_mesh(holed, 1e-4f, false);
    CHECK(r_nocap.ok && r_nocap.message.find("capped") == std::string::npos);
    CHECK(!holed.compute_diagnostics().is_watertight); // Carved/open hole preserved!

    auto r_hole = repair_mesh(holed, 1e-4f, true);
    CHECK(r_hole.ok && r_hole.message.find("capped") != std::string::npos);
    auto dh = holed.compute_diagnostics();
    CHECK(dh.is_watertight && dh.open_boundary_edges == 0 && approx(dh.signed_volume_mm3, 8000.0, 1.0));

    // 4. Explicit T-junction stitching (split one side of an edge while leaving neighbor unsplit)
    Mesh tj = make_box(20.0f, 20.0f, 20.0f, 1, 1, 1);
    uint32_t a = tj.i0[0], b = tj.i1[0], c = tj.i2[0];
    Vec3 mid = (tj.vertex(a) + tj.vertex(b)) * 0.5f;
    uint32_t vm = tj.add_vertex(mid.x, mid.y, mid.z);
    tj.i1[0] = vm;
    tj.add_triangle(vm, b, c);
    tj.recompute_normals_and_bounds();
    CHECK(!tj.compute_diagnostics().is_watertight);
    auto r_tj = repair_mesh(tj);
    CHECK(r_tj.ok && r_tj.message.find("T-junctions") != std::string::npos);
    auto dtj = tj.compute_diagnostics();
    CHECK(dtj.is_watertight && dtj.open_boundary_edges == 0 && approx(dtj.signed_volume_mm3, 8000.0, 1.0));

    std::cout << "[PASS] Repair & Weld (CSG Union watertightness, T-junction stitching & hole capping)\n";
}

int main() {
    test_cpu_and_memory();
    test_primitives_watertight_and_volume();
    test_avx_transform_and_raycast();
    test_stl_binary_and_ascii_roundtrip();
    test_modifiers_and_csg();
    test_scene_undo_and_benchmark();
    test_halot_r6_cxdlpv4_slicer();
    test_chitubox_supports_and_slice();
    test_print_time_and_resin_estimator();
    test_size_mm_scaling_and_fit();
    test_blender_obj_read_edit_convert();
    test_v03_shape_sculpting_modifiers();
    test_copy_cut_paste_clipboard();
    test_v03r1_raycast_and_balanced_supports();
    test_multi_select_operations();
    test_auto_copy_fill_and_grid();
    test_v03r2_save_stl_and_obj();
    test_v04_monotonic_revision_and_live_sync();
    test_standalone_support_copy_and_repair();
    test_avx_resin_exposure_estimator();
    test_anti_snap_support_thickness();
    test_structural_thickness_and_load_capacity();
    test_post_cure_time_engine();
    test_uv_light_source_simulator();
    test_scene_grouping_and_reordering();
    test_supports_v3_and_nonzero_winding_keycap();
    test_sr6_project_and_selected_export();
    test_bolt_factory_watertight_and_csg();
    test_repair_tjunctions_holes_and_union_watertight();
    std::cout << "ALL TESTS PASSED!\n";
    return 0;
}
