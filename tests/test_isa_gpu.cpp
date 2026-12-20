#include "core/avx_math.hpp"
#include "core/gpu/gpu_compute.hpp"
#include "core/isa/isa_types.hpp"
#include "core/memory_budget.hpp"
#include "core/primitives.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <vector>

using namespace sandyr6;

#define CHECK(c) do { if (!(c)) { std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " #c "\n"; std::exit(1); } } while (0)

namespace {

bool near(double a, double b, double tol = 1e-3) { return std::fabs(a - b) <= tol; }

void test_isa_parity_all_kernels() {
    const IsaLevel orig = active_isa_level();
    const bool prev_gpu = GpuComputeEngine::instance().is_enabled();
    GpuComputeEngine::instance().set_enabled(false);

    Mesh m = make_sphere(18.0f, 20, 32);
    const std::size_t nv = m.vertex_count();
    const std::size_t nt = m.triangle_count();
    const Mat4 mat = Mat4::from_trs({4.5f, -2.0f, 7.25f}, {15.0f, -22.0f, 35.0f}, {1.2f, 0.9f, 1.1f});

    std::vector<float> ref_x(nv), ref_y(nv), ref_z(nv);
    std::vector<float> ref_nx(nt), ref_ny(nt), ref_nz(nt);
    std::vector<float> depths(103), temps(103), thk(103);
    for (std::size_t i = 0; i < 103; ++i) {
        depths[i] = 0.02f + 0.005f * static_cast<float>(i);
        temps[i]  = 10.0f + 0.25f  * static_cast<float>(i);
        thk[i]    = 0.5f  + 0.12f  * static_cast<float>(i);
    }

    CHECK(set_active_isa_level(IsaLevel::Scalar));
    avx_transform_points_copy(m.vx.data(), m.vy.data(), m.vz.data(), ref_x.data(), ref_y.data(), ref_z.data(), nv, mat);
    AABB ref_box = avx_compute_aabb(ref_x.data(), ref_y.data(), ref_z.data(), nv);
    AvxMeshMetrics ref_met = avx_compute_face_normals_and_metrics(
        ref_x.data(), ref_y.data(), ref_z.data(), m.i0.data(), m.i1.data(), m.i2.data(),
        nt, ref_nx.data(), ref_ny.data(), ref_nz.data());
    Ray ray{{4.5f, -2.0f, 80.0f}, {0.0f, 0.0f, -1.0f}};
    RaycastHit ref_hit = avx_raycast_mesh(
        ref_x.data(), ref_y.data(), ref_z.data(), m.i0.data(), m.i1.data(), m.i2.data(), nt, ray);
    CHECK(ref_hit.hit);

    std::vector<float> r_jac(103), r_tip(103), r_peel(103), r_sn(103), r_kg(103), r_cs(103), r_dj(103);
    avx_eval_jacobs_exposure_curve(depths.data(), r_jac.data(), 103, 12.0f, 0.14f, 4.5f);
    avx_eval_support_thickness_curve(temps.data(), r_tip.data(), r_peel.data(), 103, 25.0f, 0.06f, 0.45f, 1.15f);
    avx_eval_structural_load_curve(thk.data(), r_sn.data(), r_kg.data(), 103, 1, 24.0f, 0.5f, 4.0f, 0.0f, 0.5f);
    avx_eval_post_cure_curve(thk.data(), r_cs.data(), r_dj.data(), 103, 180.0f, 0.35f, 0.45f, 0.20f, 4.0f, 12.0f);

    for (IsaLevel lvl : {IsaLevel::Avx1, IsaLevel::Avx2}) {
        if (!is_isa_supported(lvl)) continue;
        CHECK(set_active_isa_level(lvl));
        CHECK(active_isa_level() == lvl);

        std::vector<float> tx(nv), ty(nv), tz(nv), tnx(nt), tny(nt), tnz(nt);
        avx_transform_points_copy(m.vx.data(), m.vy.data(), m.vz.data(), tx.data(), ty.data(), tz.data(), nv, mat);
        for (std::size_t i = 0; i < nv; ++i) {
            CHECK(near(tx[i], ref_x[i], 1e-3) && near(ty[i], ref_y[i], 1e-3) && near(tz[i], ref_z[i], 1e-3));
        }
        AABB box = avx_compute_aabb(tx.data(), ty.data(), tz.data(), nv);
        CHECK(near(box.min_pt.x, ref_box.min_pt.x, 1e-3) && near(box.max_pt.z, ref_box.max_pt.z, 1e-3));

        AvxMeshMetrics met = avx_compute_face_normals_and_metrics(
            tx.data(), ty.data(), tz.data(), m.i0.data(), m.i1.data(), m.i2.data(),
            nt, tnx.data(), tny.data(), tnz.data());
        CHECK(near(met.surface_area_mm2, ref_met.surface_area_mm2, 1e-1));
        CHECK(near(met.signed_volume_mm3, ref_met.signed_volume_mm3, 1e-1));
        CHECK(met.degenerate_triangles == ref_met.degenerate_triangles);

        RaycastHit hit = avx_raycast_mesh(
            tx.data(), ty.data(), tz.data(), m.i0.data(), m.i1.data(), m.i2.data(), nt, ray);
        CHECK(hit.hit && near(hit.t, ref_hit.t, 1e-3));

        std::vector<float> jac(103), tip(103), peel(103), sn(103), kg(103), cs(103), dj(103);
        avx_eval_jacobs_exposure_curve(depths.data(), jac.data(), 103, 12.0f, 0.14f, 4.5f);
        avx_eval_support_thickness_curve(temps.data(), tip.data(), peel.data(), 103, 25.0f, 0.06f, 0.45f, 1.15f);
        avx_eval_structural_load_curve(thk.data(), sn.data(), kg.data(), 103, 1, 24.0f, 0.5f, 4.0f, 0.0f, 0.5f);
        avx_eval_post_cure_curve(thk.data(), cs.data(), dj.data(), 103, 180.0f, 0.35f, 0.45f, 0.20f, 4.0f, 12.0f);
        for (std::size_t i = 0; i < 103; ++i) {
            CHECK(near(jac[i], r_jac[i], 1e-2) && near(tip[i], r_tip[i], 1e-3));
            CHECK(near(sn[i], r_sn[i], 1e-2) && near(cs[i], r_cs[i], 1e-2));
        }
        std::cout << "[PASS] ISA parity verified: " << isa_level_name(lvl) << " vs Scalar\n";
    }

    GpuComputeEngine::instance().set_enabled(prev_gpu);
    set_active_isa_level(orig);
}

void test_dynamic_memory_and_gpu_offload() {
    auto& mb = MemoryBudget::instance();
    SystemMemSnapshot sys = MemoryBudget::query_system_memory();
    CHECK(sys.total_ram_bytes > 0);
    CHECK(mb.app_ceiling_bytes() >= MemoryBudget::kMinAppCeilingBytes);
    CHECK(mb.app_ceiling_bytes() <= sys.total_ram_bytes);
    std::cout << "[PASS] Dynamic RAM budget: ceiling=" << MemoryBudget::format_bytes(mb.app_ceiling_bytes())
              << " / host=" << MemoryBudget::format_bytes(sys.total_ram_bytes) << "\n";

    auto& gpu = GpuComputeEngine::instance();
    bool ok = gpu.init();
    GpuDeviceInfo info = gpu.device_info();
    std::cout << "[GPU] available=" << ok << " discrete=" << info.is_discrete
              << " name=" << info.name << " vram=" << MemoryBudget::format_bytes(info.vram_bytes) << "\n";
    if (!ok) return;

    const std::size_t n = 65536;
    AlignedVector<float> sx(n), sy(n), sz(n), nx(n), ny(n), nz(n);
    AlignedVector<float> gx(n), gy(n), gz(n), cx(n), cy(n), cz(n);
    for (std::size_t i = 0; i < n; ++i) {
        sx[i] = static_cast<float>(i % 257) * 0.1f;
        sy[i] = static_cast<float>((i * 3) % 199) * 0.1f;
        sz[i] = static_cast<float>((i * 7) % 131) * 0.1f;
        nx[i] = 0.0f; ny[i] = 1.0f; nz[i] = 0.0f;
    }
    Mat4 mat = Mat4::from_trs({12.0f, -4.0f, 3.0f}, {10.0f, 20.0f, 30.0f}, {1.5f, 1.5f, 1.5f});

    gpu.set_enabled(true);
    CHECK(gpu.transform_points_copy(sx.data(), sy.data(), sz.data(), gx.data(), gy.data(), gz.data(), n, mat));
    get_scalar_kernels().transform_points_copy(sx.data(), sy.data(), sz.data(), cx.data(), cy.data(), cz.data(), n, mat);
    for (std::size_t i = 0; i < n; i += 17) {
        CHECK(near(gx[i], cx[i], 1e-2) && near(gy[i], cy[i], 1e-2) && near(gz[i], cz[i], 1e-2));
    }

    CHECK(gpu.offset_along_normals(gx.data(), gy.data(), gz.data(), nx.data(), ny.data(), nz.data(), n, 2.5f));
    for (std::size_t i = 0; i < n; i += 17) CHECK(near(gy[i], cy[i] + 2.5f, 1e-2));

    // Verify below-threshold falls back cleanly to CPU
    CHECK(!gpu.transform_points_copy(sx.data(), sy.data(), sz.data(), gx.data(), gy.data(), gz.data(), 64, mat));
    gpu.shutdown();
    CHECK(!gpu.is_available());
    std::cout << "[PASS] Vulkan Compute offload parity + PCIe threshold + clean shutdown verified on " << info.name << "\n";
}

} // namespace

int main() {
    CpuInfo cpu = detect_cpu_info();
    std::cout << "[ISA] CPU=" << cpu.brand << " | max=" << isa_level_name(detected_max_isa_level())
              << " | active=" << isa_level_name(active_isa_level()) << "\n";
    test_isa_parity_all_kernels();
    test_dynamic_memory_and_gpu_offload();
    return 0;
}
