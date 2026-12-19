#include "core/uv_sim.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

#ifdef SANDYR6_HAS_OPENMP
#include <omp.h>
#endif

namespace sandyr6 {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

Vec3 lerp3(const Vec3& a, const Vec3& b, float t) {
    float c = std::clamp(t, 0.0f, 1.0f);
    return a * (1.0f - c) + b * c;
}
} // namespace

Vec3 uv_irradiance_to_rgb(float mw_cm2, float scale_max_mw) {
    if (mw_cm2 <= 0.15f) {
        return {0.09f, 0.07f, 0.16f}; // Deep shadow indigo
    }
    const float denom = std::max(3.0f, scale_max_mw);
    // Mild sqrt compression makes low-to-mid UV gradients easy to inspect visually
    const float u = std::clamp(std::sqrt(mw_cm2 / denom), 0.0f, 1.0f);

    const Vec3 c0{0.10f, 0.08f, 0.20f}; // Shadow / <0.5 mW
    const Vec3 c1{0.42f, 0.12f, 0.78f}; // 405nm Deep Violet
    const Vec3 c2{0.10f, 0.56f, 0.96f}; // Electric Blue-Cyan
    const Vec3 c3{0.16f, 0.92f, 0.62f}; // Strong Cure Cyan-Emerald
    const Vec3 c4{1.00f, 0.94f, 0.28f}; // Peak Hotspot Yellow

    if (u < 0.25f) return lerp3(c0, c1, u / 0.25f);
    if (u < 0.50f) return lerp3(c1, c2, (u - 0.25f) / 0.25f);
    if (u < 0.78f) return lerp3(c2, c3, (u - 0.50f) / 0.28f);
    return lerp3(c3, c4, (u - 0.78f) / 0.22f);
}

UvLightSimResult simulate_uv_light_source(
    const Mesh& mesh,
    const Mat4& world_matrix,
    const UvLightSimInput& input,
    uint64_t object_id)
{
    UvLightSimResult out;
    const std::size_t nt = mesh.triangle_count();
    if (nt == 0 || mesh.empty()) return out;

    // 1. Compute world AABB & aim target
    AABB world_box;
    for (std::size_t v = 0; v < mesh.vertex_count(); ++v) {
        world_box.expand(world_matrix.transform_point({mesh.vx[v], mesh.vy[v], mesh.vz[v]}));
    }
    const Vec3 model_center = world_box.valid() ? world_box.center() : Vec3{0.0f, 0.0f, 15.0f};
    const Vec3 aim_target   = input.auto_aim_model ? model_center : input.aim_target_mm;

    out.valid = true;
    out.object_id = object_id;
    out.mesh_revision = mesh.revision;
    out.lamp_pos_mm = input.lamp_pos_mm;
    out.aim_target_mm = aim_target;
    out.beam_half_angle_deg = std::clamp(input.beam_half_angle_deg, 15.0f, 120.0f);
    out.turntable_360 = input.turntable_360;
    out.distance_to_center_mm = (input.lamp_pos_mm - model_center).length();

    // 2. Radiometric spotlight intensity conservation:
    //    I(theta) = I0 * cos^m(theta), integral over hemisphere = 2*pi*I0 / (m + 1) = P_mW
    const float power_mw   = std::clamp(input.lamp_optical_watts, 0.2f, 100.0f) * 1000.0f;
    const float half_rad   = std::clamp(out.beam_half_angle_deg, 12.0f, 84.0f) * kDegToRad;
    const float cos_half   = std::clamp(std::cos(half_rad), 0.05f, 0.99f);
    const float beam_exp_m = std::clamp(std::log(0.5f) / std::log(cos_half), 0.5f, 40.0f);
    const float i0_mw_sr   = ((beam_exp_m + 1.0f) * power_mw) / (2.0f * kPi);
    const float bounce_frac = std::clamp(input.foil_bounce_pct, 0.0f, 65.0f) * 0.01f;

    // Reference irradiance at model center for ambient chamber bounce scaling
    const float center_d_cm = std::max(1.0f, out.distance_to_center_mm * 0.1f);
    const float ref_center_mw = i0_mw_sr / (center_d_cm * center_d_cm);

    // 3. Build list of virtual lamp poses (1 static pose, or N azimuthal turntable poses around model_center Z-axis)
    const int n_steps = input.turntable_360 ? std::clamp(input.turntable_steps, 4, 16) : 1;
    struct LampPose {
        Vec3 world_pos;
        Vec3 world_aim_dir;
        Vec3 local_pos;
    };
    bool inv_ok = false;
    const Mat4 inv_world = world_matrix.inverted(&inv_ok);
    const bool do_shadows = input.enable_self_shadows && inv_ok && (nt <= 65000);
    // Keep interactive latency snappy on very dense meshes by capping shadow ray stride softly
    const bool high_poly_shadow = (nt > 12000);

    std::vector<LampPose> poses;
    poses.reserve(static_cast<std::size_t>(n_steps));
    const Vec3 rel_base = input.lamp_pos_mm - model_center;
    for (int s = 0; s < n_steps; ++s) {
        float ang = (n_steps > 1) ? (2.0f * kPi * static_cast<float>(s) / static_cast<float>(n_steps)) : 0.0f;
        float ca = std::cos(ang), sa = std::sin(ang);
        Vec3 rp{
            rel_base.x * ca - rel_base.y * sa,
            rel_base.x * sa + rel_base.y * ca,
            rel_base.z
        };
        Vec3 wp = model_center + rp;
        Vec3 target_s = input.auto_aim_model ? model_center : aim_target;
        Vec3 dir = (target_s - wp);
        if (dir.length_sq() < 1e-6f) dir = {0.0f, 0.0f, -1.0f};
        else dir = dir.normalized();
        Vec3 lp = inv_ok ? inv_world.transform_point(wp) : wp;
        poses.push_back({wp, dir, lp});
    }

    // 4. Per-triangle world centroid, world unit normal, world area, and AVX/NEON raycasted irradiance
    out.tri_irradiance_mw.assign(nt, 0.0f);
    out.tri_heatmap_rgb.resize(nt);

    double total_area_mm2 = 0.0;
    double weighted_irr   = 0.0;
    double lit_area_mm2   = 0.0;
    double lit_irr_sum    = 0.0;
    double shadow_area_mm2 = 0.0;
    float max_irr = 0.0f;
    float min_irr = 1e9f;

    const float inv_steps = 1.0f / static_cast<float>(n_steps);

    // Precompute per-triangle world metrics & irradiance (parallelized via OpenMP when large)
    std::vector<float> tri_areas(nt, 0.0f);

    #ifdef SANDYR6_HAS_OPENMP
    #pragma omp parallel for schedule(dynamic, 64) if(nt >= 1024)
    #endif
    for (std::size_t t = 0; t < nt; ++t) {
        const uint32_t a = mesh.i0[t], b = mesh.i1[t], c = mesh.i2[t];
        const Vec3 la{mesh.vx[a], mesh.vy[a], mesh.vz[a]};
        const Vec3 lb{mesh.vx[b], mesh.vy[b], mesh.vz[b]};
        const Vec3 lc{mesh.vx[c], mesh.vy[c], mesh.vz[c]};

        const Vec3 wa = world_matrix.transform_point(la);
        const Vec3 wb = world_matrix.transform_point(lb);
        const Vec3 wc = world_matrix.transform_point(lc);

        const Vec3 wn_raw = (wb - wa).cross(wc - wa);
        const float area_mm2 = 0.5f * wn_raw.length();
        tri_areas[t] = area_mm2;
        if (area_mm2 < 1e-8f) {
            out.tri_irradiance_mw[t] = 0.0f;
            continue;
        }
        const Vec3 wn = wn_raw / (2.0f * area_mm2);
        const Vec3 wc_pt = (wa + wb + wc) * (1.0f / 3.0f);

        // Local centroid & normal for shadow raycasting directly against local SoA mesh
        const Vec3 lc_pt = (la + lb + lc) * (1.0f / 3.0f);
        const Vec3 ln_raw = (lb - la).cross(lc - la);
        const Vec3 ln = (ln_raw.length_sq() > 1e-16f) ? ln_raw.normalized() : Vec3{0.0f, 0.0f, 1.0f};

        float irr_sum = 0.0f;
        for (int s = 0; s < n_steps; ++s) {
            const auto& pose = poses[static_cast<std::size_t>(s)];
            const Vec3 to_lamp = pose.world_pos - wc_pt;
            const float dist_mm = to_lamp.length();
            if (dist_mm < 1e-3f) continue;

            const Vec3 l_dir = to_lamp / dist_mm;
            const float ndotl = wn.dot(l_dir);
            if (ndotl <= 0.005f) continue;

            // Angle from lamp optical axis (lamp -> point)
            const float cos_alpha = (-l_dir).dot(pose.world_aim_dir);
            if (cos_alpha <= 0.01f) continue;

            // Optional AVX 1.0 / NEON self-shadow occlusion ray toward local_pos
            bool occluded = false;
            if (do_shadows && (!high_poly_shadow || (s % 2 == 0))) {
                const Vec3 l_vec = pose.local_pos - lc_pt;
                const float l_dist = l_vec.length();
                if (l_dist > 0.25f) {
                    Ray shadow_ray;
                    shadow_ray.origin = lc_pt + ln * 0.06f;
                    shadow_ray.dir = l_vec / l_dist;
                    RaycastHit hit = avx_raycast_mesh(
                        mesh.vx.data(), mesh.vy.data(), mesh.vz.data(),
                        mesh.i0.data(), mesh.i1.data(), mesh.i2.data(),
                        nt, shadow_ray, l_dist - 0.12f);
                    if (hit.hit && hit.triangle_index != static_cast<uint32_t>(t)) {
                        occluded = true;
                    }
                }
            }

            if (!occluded) {
                const float d_cm = std::max(0.8f, dist_mm * 0.1f);
                const float angular = std::pow(cos_alpha, beam_exp_m);
                const float direct_mw = (i0_mw_sr * angular / (d_cm * d_cm)) * ndotl;
                irr_sum += direct_mw;
            }
        }

        // Diffuse reflective foil bounce inside chamber (gently favors upper/side surfaces, attenuated on bed contact)
        const float bed_shield = (wc_pt.z < 0.35f && wn.z < -0.5f) ? 0.15f : 1.0f;
        const float bounce_mw = ref_center_mw * bounce_frac * (0.35f + 0.45f * (0.5f + 0.5f * wn.z)) * bed_shield;

        out.tri_irradiance_mw[t] = irr_sum * inv_steps + bounce_mw;
    }

    // 5. Aggregate area-weighted radiometric statistics
    for (std::size_t t = 0; t < nt; ++t) {
        const float area = tri_areas[t];
        if (area < 1e-8f) continue;
        const float irr = out.tri_irradiance_mw[t];
        total_area_mm2 += static_cast<double>(area);
        weighted_irr   += static_cast<double>(area) * static_cast<double>(irr);
        if (irr >= 0.5f) {
            lit_area_mm2 += static_cast<double>(area);
            lit_irr_sum  += static_cast<double>(area) * static_cast<double>(irr);
        }
        if (irr < 1.0f) {
            shadow_area_mm2 += static_cast<double>(area);
        }
        max_irr = std::max(max_irr, irr);
        min_irr = std::min(min_irr, irr);
    }

    if (total_area_mm2 <= 1e-6) {
        min_irr = 0.0f;
    } else {
        out.total_surface_area_cm2 = static_cast<float>(total_area_mm2 * 0.01);
        out.avg_irradiance_mw_cm2  = static_cast<float>(weighted_irr / total_area_mm2);
        out.lit_avg_irradiance_mw_cm2 = (lit_area_mm2 > 1e-6)
            ? static_cast<float>(lit_irr_sum / lit_area_mm2) : 0.0f;
        out.shadowed_area_pct = static_cast<float>(100.0 * shadow_area_mm2 / total_area_mm2);
    }
    out.max_irradiance_mw_cm2 = max_irr;
    out.min_irradiance_mw_cm2 = (min_irr > 1e8f) ? 0.0f : min_irr;
    out.uniformity_pct = (max_irr > 1e-4f)
        ? std::clamp(100.0f * out.avg_irradiance_mw_cm2 / max_irr, 0.0f, 100.0f)
        : 0.0f;

    // Effective DIY curing irradiance sent to Post-Cure "DIY 405nm LED Lamp":
    // Blends lit-face average with full-surface average (when static, assumes user flips part once;
    // when turntable 360 is active, uses full area-weighted average directly).
    const float eff_mw = input.turntable_360
        ? (0.75f * out.avg_irradiance_mw_cm2 + 0.25f * out.lit_avg_irradiance_mw_cm2)
        : (0.40f * out.avg_irradiance_mw_cm2 + 0.60f * out.lit_avg_irradiance_mw_cm2);
    out.effective_diy_uv_mw_cm2 = std::clamp(eff_mw, 0.5f, 150.0f);

    // Heatmap color scale anchored cleanly to peak intensity (min 6 mW/cm^2 so weak lamps stay deep violet)
    out.heatmap_scale_max_mw = std::max(6.0f, out.max_irradiance_mw_cm2);
    for (std::size_t t = 0; t < nt; ++t) {
        out.tri_heatmap_rgb[t] = uv_irradiance_to_rgb(out.tri_irradiance_mw[t], out.heatmap_scale_max_mw);
    }

    // 6. Generate actionable UV placement advice
    std::ostringstream adv;
    adv << std::fixed << std::setprecision(1);
    if (out.max_irradiance_mw_cm2 > 38.0f) {
        adv << "HOTSPOT WARNING: Peak " << out.max_irradiance_mw_cm2
            << " mW/cm² at " << out.distance_to_center_mm
            << " mm risks rapid yellowing & thermal warping — move lamp back to ~90–140 mm. ";
    }
    if (!input.turntable_360 && out.shadowed_area_pct >= 35.0f) {
        adv << out.shadowed_area_pct << "% of surface is in shadow (<1 mW/cm²). "
            << "Enable Turntable 360° or flip the model halfway through curing! ";
    } else if (input.turntable_360 && out.shadowed_area_pct >= 20.0f) {
        adv << "Even with a turntable, " << out.shadowed_area_pct
            << "% (underside/overhangs) stays shadowed — flip model upside-down for the 2nd half. ";
    }
    if (out.effective_diy_uv_mw_cm2 < 2.0f) {
        adv << "WEAK UV (<2 mW/cm²): Move lamp closer or line the box with aluminum foil (+20–35% bounce). ";
    }
    if (adv.str().empty()) {
        adv << "Good UV coverage (" << out.uniformity_pct << "% uniformity, "
            << out.effective_diy_uv_mw_cm2 << " mW/cm² effective). "
            << "Synced directly with Post-Cure DIY 405nm LED Lamp mode.";
    }
    out.advice = adv.str();
    return out;
}

} // namespace sandyr6
