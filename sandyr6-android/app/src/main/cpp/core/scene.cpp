#include "core/scene.hpp"
#include "core/memory_budget.hpp"

#include <algorithm>
#include <cmath>

namespace sandyr6 {

namespace {
constexpr std::array<std::array<float, 3>, 8> kPalette = {{
    {0.34f, 0.65f, 0.90f}, // CAD Steel Blue
    {0.92f, 0.56f, 0.28f}, // Warm Orange
    {0.36f, 0.78f, 0.58f}, // Mint Emerald
    {0.76f, 0.50f, 0.88f}, // Soft Violet
    {0.88f, 0.78f, 0.34f}, // Brass Yellow
    {0.32f, 0.76f, 0.82f}, // Cyan Teal
    {0.86f, 0.42f, 0.48f}, // Coral Red
    {0.68f, 0.74f, 0.80f}, // Aluminum Silver
}};
} // namespace

AABB SceneObject::world_aabb() const {
    if (!mesh.local_bounds.valid()) return AABB{};
    Mat4 m = world_matrix();
    const Vec3& mn = mesh.local_bounds.min_pt;
    const Vec3& mx = mesh.local_bounds.max_pt;
    AABB out;
    for (int i = 0; i < 8; ++i) {
        Vec3 corner{
            (i & 1) ? mx.x : mn.x,
            (i & 2) ? mx.y : mn.y,
            (i & 4) ? mx.z : mn.z
        };
        out.expand(m.transform_point(corner));
    }
    return out;
}

bool SceneObject::scale_to_size_mm(int axis, float target_mm, bool uniform) {
    if (axis < 0 || axis > 2 || target_mm < 0.05f || mesh.empty()) return false;
    AABB wb = world_aabb();
    if (!wb.valid()) return false;
    Vec3 cur = wb.size();
    float cur_axis = (axis == 0) ? cur.x : (axis == 1 ? cur.y : cur.z);
    if (cur_axis < 1e-5f) return false;

    float ratio = target_mm / cur_axis;
    if (uniform) {
        scale.x = std::clamp(scale.x * ratio, 0.0001f, 10000.0f);
        scale.y = std::clamp(scale.y * ratio, 0.0001f, 10000.0f);
        scale.z = std::clamp(scale.z * ratio, 0.0001f, 10000.0f);
    } else {
        if (axis == 0) scale.x = std::clamp(scale.x * ratio, 0.0001f, 10000.0f);
        else if (axis == 1) scale.y = std::clamp(scale.y * ratio, 0.0001f, 10000.0f);
        else scale.z = std::clamp(scale.z * ratio, 0.0001f, 10000.0f);
    }
    return true;
}

bool SceneObject::fit_within_mm(const Vec3& max_dims_mm, float margin_mm) {
    if (mesh.empty()) return false;
    AABB wb = world_aabb();
    if (!wb.valid()) return false;
    Vec3 sz = wb.size();
    float allow_x = std::max(1.0f, max_dims_mm.x - 2.0f * margin_mm);
    float allow_y = std::max(1.0f, max_dims_mm.y - 2.0f * margin_mm);
    float allow_z = std::max(1.0f, max_dims_mm.z - margin_mm);

    float rx = (sz.x > 1e-5f) ? (allow_x / sz.x) : 1.0f;
    float ry = (sz.y > 1e-5f) ? (allow_y / sz.y) : 1.0f;
    float rz = (sz.z > 1e-5f) ? (allow_z / sz.z) : 1.0f;
    float factor = std::min({rx, ry, rz});
    if (factor < 1.0f) {
        scale.x *= factor;
        scale.y *= factor;
        scale.z *= factor;
    }
    // Re-center XY on build plate and drop bottom to Z=0
    AABB nb = world_aabb();
    if (nb.valid()) {
        Vec3 c = nb.center();
        position.x -= c.x;
        position.y -= c.y;
        position.z -= nb.min_pt.z;
    }
    return true;
}

Scene::Scene() = default;

uint64_t Scene::add_object(const std::string& name, Mesh&& mesh, bool push_undo) {
    if (push_undo) push_undo_state("Add " + name);
    SceneObject obj;
    obj.id = next_id_++;
    obj.name = name;
    obj.mesh = std::move(mesh);
    obj.color = kPalette[color_cycle_++ % kPalette.size()];
    objects_.push_back(std::move(obj));
    uint64_t new_id = objects_.back().id;
    if (selected_id_ != 0 && selected_id_ != new_id) {
        secondary_id_ = selected_id_;
    }
    selected_id_ = new_id;
    selected_ids_ = {new_id};
    update_memory_accounting();
    return selected_id_;
}

bool Scene::remove_object(uint64_t id, bool push_undo) {
    auto it = std::find_if(objects_.begin(), objects_.end(),
                           [id](const SceneObject& o) { return o.id == id; });
    if (it == objects_.end()) return false;
    if (push_undo) push_undo_state("Delete " + it->name);

    bool was_support = it->is_support_mesh;
    uint64_t parent_id = it->support_parent_id;
    objects_.erase(it);

    if (was_support && parent_id != 0) {
        if (auto* parent = find(parent_id)) {
            parent->support_pins.clear();
        }
    } else {
        // Also remove any child support mesh attached to this model
        objects_.erase(
            std::remove_if(objects_.begin(), objects_.end(),
                           [id](const SceneObject& o) { return o.is_support_mesh && o.support_parent_id == id; }),
            objects_.end());
    }

    selected_ids_.erase(std::remove(selected_ids_.begin(), selected_ids_.end(), id), selected_ids_.end());
    prune_empty_groups();
    sanitize_selection();
    if (selected_ids_.empty() && !objects_.empty()) {
        selected_id_ = objects_.back().id;
        selected_ids_ = {selected_id_};
    }
    if (secondary_id_ == id || secondary_id_ == selected_id_ || find(secondary_id_) == nullptr) {
        secondary_id_ = 0;
    }
    update_memory_accounting();
    return true;
}

bool Scene::remove_selected(bool push_undo) {
    std::vector<uint64_t> ids = selected_ids_;
    if (ids.empty() && selected_id_ != 0) ids.push_back(selected_id_);
    if (ids.empty()) return false;

    if (ids.size() == 1) {
        return remove_object(ids[0], push_undo);
    }

    if (push_undo) {
        push_undo_state("Delete " + std::to_string(ids.size()) + " objects");
    }

    bool any_removed = false;
    for (uint64_t id : ids) {
        auto it = std::find_if(objects_.begin(), objects_.end(),
                               [id](const SceneObject& o) { return o.id == id; });
        if (it == objects_.end()) continue;
        bool was_support = it->is_support_mesh;
        uint64_t parent_id = it->support_parent_id;
        objects_.erase(it);
        any_removed = true;

        if (was_support && parent_id != 0) {
            if (auto* parent = find(parent_id)) {
                parent->support_pins.clear();
            }
        } else {
            objects_.erase(
                std::remove_if(objects_.begin(), objects_.end(),
                               [id](const SceneObject& o) { return o.is_support_mesh && o.support_parent_id == id; }),
                objects_.end());
        }
    }

    selected_ids_.clear();
    prune_empty_groups();
    selected_id_ = objects_.empty() ? 0 : objects_.back().id;
    if (selected_id_ != 0) selected_ids_.push_back(selected_id_);
    secondary_id_ = 0;
    update_memory_accounting();
    return any_removed;
}

uint64_t Scene::duplicate_object(uint64_t id) {
    const SceneObject* src = find(id);
    if (!src) return 0;

    if (!MemoryBudget::instance().can_allocate(src->memory_bytes() * 2ULL)) {
        return 0;
    }

    push_undo_state("Duplicate " + src->name);
    SceneObject copy = *src;
    copy.id = next_id_++;
    copy.name = src->name + " Copy";
    copy.position.x += 15.0f;
    copy.color = kPalette[color_cycle_++ % kPalette.size()];
    copy.mesh.mark_dirty();
    objects_.push_back(std::move(copy));
    secondary_id_ = id;
    selected_id_ = objects_.back().id;
    selected_ids_ = {selected_id_};
    update_memory_accounting();
    return selected_id_;
}

std::vector<uint64_t> Scene::duplicate_selected() {
    std::vector<uint64_t> src_ids;
    for (uint64_t id : selected_ids_) {
        const SceneObject* o = find(id);
        if (!o) continue;
        uint64_t target_id = (o->is_support_mesh && o->support_parent_id != 0) ? o->support_parent_id : o->id;
        if (std::find(src_ids.begin(), src_ids.end(), target_id) == src_ids.end() && find(target_id) != nullptr) {
            src_ids.push_back(target_id);
        }
    }
    if (src_ids.empty() && selected_id_ != 0 && find(selected_id_) != nullptr) {
        src_ids.push_back(selected_id_);
    }
    if (src_ids.empty()) return {};
    if (src_ids.size() == 1) {
        uint64_t nid = duplicate_object(src_ids[0]);
        return nid ? std::vector<uint64_t>{nid} : std::vector<uint64_t>{};
    }

    uint64_t need_bytes = 0;
    for (uint64_t id : src_ids) {
        if (const auto* o = find(id)) need_bytes += o->memory_bytes();
    }
    if (!MemoryBudget::instance().can_allocate(need_bytes * 2ULL)) {
        return {};
    }

    push_undo_state("Duplicate " + std::to_string(src_ids.size()) + " objects");
    std::vector<uint64_t> new_ids;
    new_ids.reserve(src_ids.size());
    std::vector<uint64_t> pin_sync_ids;

    for (uint64_t id : src_ids) {
        const SceneObject* src = find(id);
        if (!src) continue;
        SceneObject copy = *src;
        copy.id = next_id_++;
        copy.name = src->name + " Copy";
        copy.position.x += 15.0f;
        for (auto& pin : copy.support_pins) {
            pin.id = next_pin_id_++;
            pin.tip_pos.x  += 15.0f;
            pin.neck_pos.x += 15.0f;
            pin.knee_pos.x += 15.0f;
            pin.base_pos.x += 15.0f;
        }
        copy.color = kPalette[color_cycle_++ % kPalette.size()];
        copy.mesh.mark_dirty();
        uint64_t nid = copy.id;
        bool has_pins = !copy.support_pins.empty();
        objects_.push_back(std::move(copy));
        new_ids.push_back(nid);
        if (has_pins) pin_sync_ids.push_back(nid);
    }

    for (uint64_t nid : pin_sync_ids) {
        sync_support_mesh_for(nid, SupportSettings::from_preset(SupportPreset::Medium));
    }
    if (!new_ids.empty()) {
        set_selected_ids(new_ids, new_ids.back());
    }
    update_memory_accounting();
    return new_ids;
}

AutoCopyResult Scene::preview_auto_copy_layout(const AutoCopyOptions& opts) const {
    AutoCopyResult res;
    std::vector<uint64_t> src_ids;
    for (uint64_t id : selected_ids_) {
        const SceneObject* o = find(id);
        if (!o) continue;
        uint64_t tid = (o->is_support_mesh && o->support_parent_id != 0) ? o->support_parent_id : o->id;
        if (find(tid) != nullptr && std::find(src_ids.begin(), src_ids.end(), tid) == src_ids.end()) {
            src_ids.push_back(tid);
        }
    }
    if (src_ids.empty() && selected_id_ != 0 && find(selected_id_) != nullptr) {
        const SceneObject* o = find(selected_id_);
        uint64_t tid = (o->is_support_mesh && o->support_parent_id != 0) ? o->support_parent_id : o->id;
        if (find(tid) != nullptr) src_ids.push_back(tid);
    }
    if (src_ids.empty()) {
        res.message = "Select one or more objects to Auto Copy.";
        return res;
    }

    AABB unit_wb;
    for (uint64_t id : src_ids) {
        if (const SceneObject* o = find(id)) {
            unit_wb.expand(o->world_aabb());
            if (opts.include_supports) {
                if (const SceneObject* sup = find_support_object_for(id)) {
                    unit_wb.expand(sup->world_aabb());
                }
            }
        }
    }
    if (!unit_wb.valid()) {
        res.message = "Selected object has empty geometry.";
        return res;
    }

    const float unit_w = std::max(0.5f, unit_wb.size().x);
    const float unit_d = std::max(0.5f, unit_wb.size().y);
    const float gap = std::max(0.0f, opts.spacing_mm);
    const float usable_w = std::max(1.0f, opts.plate_width_mm - 2.0f * std::max(0.0f, opts.plate_margin_mm));
    const float usable_d = std::max(1.0f, opts.plate_depth_mm - 2.0f * std::max(0.0f, opts.plate_margin_mm));

    if (opts.mode == AutoCopyMode::FillBuildPlate) {
        int c0 = std::max(0, static_cast<int>(std::floor((usable_w + gap) / (unit_w + gap))));
        int r0 = std::max(0, static_cast<int>(std::floor((usable_d + gap) / (unit_d + gap))));
        int fit0 = c0 * r0;

        int c_best = c0, r_best = r0, fit_best = fit0;
        bool rot90 = false;
        if (opts.allow_rotate_90) {
            int c90 = std::max(0, static_cast<int>(std::floor((usable_w + gap) / (unit_d + gap))));
            int r90 = std::max(0, static_cast<int>(std::floor((usable_d + gap) / (unit_w + gap))));
            int fit90 = c90 * r90;
            if (fit90 > fit_best) {
                c_best = c90;
                r_best = r90;
                fit_best = fit90;
                rot90 = true;
            }
        }
        if (fit_best <= 1) {
            res.cols = std::max(1, c_best);
            res.rows = std::max(1, r_best);
            res.total_instances = std::max(1, fit_best);
            res.message = "Part is too large to fit more than 1 copy on the build plate with current spacing.";
            return res;
        }
        res.ok = true;
        res.cols = c_best;
        res.rows = r_best;
        res.total_instances = fit_best;
        res.copies_created = fit_best - 1;
        res.rotated_90 = rot90;
        res.message = "Auto-Fill layout: " + std::to_string(res.cols) + " x " + std::to_string(res.rows) +
                      " = " + std::to_string(res.total_instances) + " total (" +
                      std::to_string(res.copies_created) + " new copies)" +
                      (rot90 ? " [auto-rotated 90 deg]" : "");
        return res;
    }

    if (opts.mode == AutoCopyMode::FixedCount) {
        int extra = std::clamp(opts.copy_count, 1, 200);
        int total = 1 + extra;
        int max_c = std::max(1, static_cast<int>(std::floor((usable_w + gap) / (unit_w + gap))));
        int cols = std::min(total, max_c);
        if (total <= max_c) {
            // Pick balanced aspect ratio when everything fits easily in one dimension
            float ideal_c = std::sqrt(static_cast<float>(total) * (unit_d / unit_w));
            cols = std::clamp(static_cast<int>(std::ceil(ideal_c)), 1, std::min(total, max_c));
        }
        int rows = (total + cols - 1) / cols;
        res.ok = true;
        res.cols = cols;
        res.rows = rows;
        res.total_instances = total;
        res.copies_created = extra;
        res.message = "Fixed Auto Copy: " + std::to_string(total) + " total (" +
                      std::to_string(extra) + " new copies in " +
                      std::to_string(cols) + " x " + std::to_string(rows) + " grid)";
        return res;
    }

    // AutoCopyMode::Grid
    int cols = std::clamp(opts.grid_cols, 1, 32);
    int rows = std::clamp(opts.grid_rows, 1, 32);
    int total = cols * rows;
    if (total <= 1) {
        res.message = "Grid must have at least 2 slots (Cols x Rows >= 2).";
        return res;
    }
    res.ok = true;
    res.cols = cols;
    res.rows = rows;
    res.total_instances = total;
    res.copies_created = total - 1;
    res.message = "Grid Auto Copy: " + std::to_string(cols) + " x " + std::to_string(rows) +
                  " = " + std::to_string(total) + " total (" + std::to_string(total - 1) + " new copies)";
    return res;
}

AutoCopyResult Scene::auto_copy_selected(const AutoCopyOptions& opts) {
    AutoCopyResult plan = preview_auto_copy_layout(opts);
    if (!plan.ok || plan.copies_created <= 0) return plan;

    std::vector<uint64_t> src_ids;
    for (uint64_t id : selected_ids_) {
        const SceneObject* o = find(id);
        if (!o) continue;
        uint64_t tid = (o->is_support_mesh && o->support_parent_id != 0) ? o->support_parent_id : o->id;
        if (find(tid) != nullptr && std::find(src_ids.begin(), src_ids.end(), tid) == src_ids.end()) {
            src_ids.push_back(tid);
        }
    }
    if (src_ids.empty() && selected_id_ != 0 && find(selected_id_) != nullptr) {
        const SceneObject* o = find(selected_id_);
        uint64_t tid = (o->is_support_mesh && o->support_parent_id != 0) ? o->support_parent_id : o->id;
        if (find(tid) != nullptr) src_ids.push_back(tid);
    }
    if (src_ids.empty()) {
        plan.ok = false;
        plan.message = "No valid source objects selected.";
        return plan;
    }

    // Check 10 GB DDR3 RAM budget before allocating copies
    uint64_t unit_bytes = 0;
    for (uint64_t id : src_ids) {
        if (const SceneObject* o = find(id)) {
            unit_bytes += o->memory_bytes();
            if (opts.include_supports) {
                if (const SceneObject* sup = find_support_object_for(id)) {
                    unit_bytes += sup->memory_bytes();
                }
            }
        }
    }
    if (!MemoryBudget::instance().can_allocate(unit_bytes * static_cast<uint64_t>(plan.copies_created + 1))) {
        plan.ok = false;
        plan.message = "Auto Copy aborted: requested " + std::to_string(plan.copies_created) +
                       " copies would exceed the 10 GB DDR3 RAM budget.";
        return plan;
    }

    push_undo_state("Auto Copy (" + std::to_string(plan.total_instances) + "x)");

    auto compute_unit_wb = [&]() {
        AABB b;
        for (uint64_t id : src_ids) {
            if (const SceneObject* o = find(id)) {
                b.expand(o->world_aabb());
                if (opts.include_supports) {
                    if (const SceneObject* sup = find_support_object_for(id)) {
                        b.expand(sup->world_aabb());
                    }
                }
            }
        }
        return b;
    };

    // Optional 90-degree Z rotation when FillBuildPlate fits more copies rotated
    if (plan.rotated_90) {
        AABB before_wb = compute_unit_wb();
        Vec3 piv = before_wb.center();
        auto rot90_xy = [&](Vec3& p) {
            float dx = p.x - piv.x;
            float dy = p.y - piv.y;
            p.x = piv.x - dy;
            p.y = piv.y + dx;
        };
        for (uint64_t id : src_ids) {
            if (SceneObject* o = find(id)) {
                o->rotation_deg.z += 90.0f;
                rot90_xy(o->position);
                if (opts.include_supports && !o->support_pins.empty()) {
                    for (auto& pin : o->support_pins) {
                        rot90_xy(pin.tip_pos);
                        rot90_xy(pin.neck_pos);
                        rot90_xy(pin.knee_pos);
                        rot90_xy(pin.base_pos);
                        float nx = pin.tip_normal.x;
                        pin.tip_normal.x = -pin.tip_normal.y;
                        pin.tip_normal.y = nx;
                    }
                }
            }
        }
        for (uint64_t id : src_ids) {
            if (opts.include_supports) {
                if (const SceneObject* o = find(id); o && !o->support_pins.empty()) {
                    sync_support_mesh_for(id, opts.support_settings);
                }
            }
        }
    }

    // Snapshot original templates (after any 90° rotation)
    AABB unit_wb = compute_unit_wb();
    const float unit_w = std::max(0.5f, unit_wb.size().x);
    const float unit_d = std::max(0.5f, unit_wb.size().y);
    const float gap = std::max(0.0f, opts.spacing_mm);
    const float step_x = unit_w + gap;
    const float step_y = unit_d + gap;
    const float grid_w = static_cast<float>(plan.cols) * unit_w + static_cast<float>(plan.cols - 1) * gap;
    const float grid_d = static_cast<float>(plan.rows) * unit_d + static_cast<float>(plan.rows - 1) * gap;
    const Vec3 orig_center = unit_wb.center();

    auto slot_center_xy = [&](int idx) -> Vec3 {
        int c = idx % plan.cols;
        int r = idx / plan.cols;
        if (opts.center_on_plate) {
            return {
                -0.5f * grid_w + 0.5f * unit_w + static_cast<float>(c) * step_x,
                -0.5f * grid_d + 0.5f * unit_d + static_cast<float>(r) * step_y,
                orig_center.z
            };
        }
        return {
            orig_center.x + static_cast<float>(c) * step_x,
            orig_center.y + static_cast<float>(r) * step_y,
            orig_center.z
        };
    };

    // Snapshot templates before shifting slot 0
    std::vector<SceneObject> templates;
    templates.reserve(src_ids.size());
    for (uint64_t id : src_ids) {
        if (const SceneObject* o = find(id)) {
            templates.push_back(*o);
        }
    }

    std::vector<uint64_t> pin_sync_ids;
    plan.all_ids.clear();
    plan.all_ids.reserve(src_ids.size() * static_cast<std::size_t>(plan.total_instances));

    // Slot 0: reposition original assembly cleanly to slot 0 center
    {
        Vec3 s0 = slot_center_xy(0);
        float dx0 = s0.x - orig_center.x;
        float dy0 = s0.y - orig_center.y;
        bool moved0 = (std::fabs(dx0) > 1e-4f || std::fabs(dy0) > 1e-4f);
        for (uint64_t id : src_ids) {
            if (SceneObject* o = find(id)) {
                if (moved0) {
                    o->position.x += dx0;
                    o->position.y += dy0;
                    if (opts.include_supports && !o->support_pins.empty()) {
                        for (auto& pin : o->support_pins) {
                            pin.tip_pos.x  += dx0; pin.tip_pos.y  += dy0;
                            pin.neck_pos.x += dx0; pin.neck_pos.y += dy0;
                            pin.knee_pos.x += dx0; pin.knee_pos.y += dy0;
                            pin.base_pos.x += dx0; pin.base_pos.y += dy0;
                        }
                        pin_sync_ids.push_back(id);
                    }
                }
                plan.all_ids.push_back(id);
            }
        }
    }

    // Slots 1 .. total_instances - 1: clone assembly & shift cleanly
    for (int idx = 1; idx < plan.total_instances; ++idx) {
        Vec3 sc = slot_center_xy(idx);
        float dx = sc.x - orig_center.x;
        float dy = sc.y - orig_center.y;

        for (const auto& tmpl : templates) {
            SceneObject copy = tmpl;
            copy.id = next_id_++;
            copy.name = tmpl.name + " #" + std::to_string(idx + 1);
            copy.position.x += dx;
            copy.position.y += dy;
            copy.is_support_mesh = false;
            copy.support_parent_id = 0;
            if (opts.include_supports) {
                for (auto& pin : copy.support_pins) {
                    pin.id = next_pin_id_++;
                    pin.tip_pos.x  += dx; pin.tip_pos.y  += dy;
                    pin.neck_pos.x += dx; pin.neck_pos.y += dy;
                    pin.knee_pos.x += dx; pin.knee_pos.y += dy;
                    pin.base_pos.x += dx; pin.base_pos.y += dy;
                }
            } else {
                copy.support_pins.clear();
            }
            copy.color = tmpl.color;
            copy.mesh.mark_dirty();

            uint64_t nid = copy.id;
            bool has_pins = !copy.support_pins.empty();
            objects_.push_back(std::move(copy));
            plan.all_ids.push_back(nid);
            if (has_pins) pin_sync_ids.push_back(nid);
        }
    }

    for (uint64_t nid : pin_sync_ids) {
        sync_support_mesh_for(nid, opts.support_settings);
    }

    if (!plan.all_ids.empty()) {
        set_selected_ids(plan.all_ids, plan.all_ids.front());
    }
    update_memory_accounting();
    plan.ok = true;
    plan.message = "Auto Copy created " + std::to_string(plan.copies_created) + " copies (" +
                   std::to_string(plan.cols) + " x " + std::to_string(plan.rows) + " = " +
                   std::to_string(plan.total_instances) + " total" +
                   (plan.rotated_90 ? ", auto-rotated 90 deg" : "") + ").";
    return plan;
}

bool Scene::copy_selected() {
    std::vector<uint64_t> ids = selected_ids_;
    if (ids.empty() && selected_id_ != 0) ids.push_back(selected_id_);
    if (ids.empty()) return false;

    std::vector<uint64_t> unique_models;
    for (uint64_t id : ids) {
        const SceneObject* src = find(id);
        if (!src) continue;
        if (src->is_support_mesh && src->support_parent_id != 0) {
            src = find(src->support_parent_id);
            if (!src) continue;
        }
        if (std::find(unique_models.begin(), unique_models.end(), src->id) == unique_models.end()) {
            unique_models.push_back(src->id);
        }
    }
    if (unique_models.empty()) return false;

    clipboard_objs_.clear();
    clipboard_objs_.reserve(unique_models.size());
    for (uint64_t id : unique_models) {
        if (const SceneObject* src = find(id)) {
            SceneObject snap = *src;
            snap.is_support_mesh = false;
            snap.support_parent_id = 0;
            clipboard_objs_.push_back(std::move(snap));
        }
    }
    paste_count_ = 0;
    return !clipboard_objs_.empty();
}

bool Scene::cut_selected() {
    if (!copy_selected()) return false;
    return remove_selected(true);
}

std::vector<uint64_t> Scene::paste_multi(bool in_place) {
    if (clipboard_objs_.empty()) return {};

    uint64_t need_bytes = 0;
    for (const auto& c : clipboard_objs_) need_bytes += c.memory_bytes();
    if (!MemoryBudget::instance().can_allocate(need_bytes * 2ULL)) {
        return {};
    }

    push_undo_state("Paste " + clipboard_name());
    ++paste_count_;

    uint64_t prev_sel = selected_id_;
    std::vector<uint64_t> new_ids;
    std::vector<uint64_t> pin_sync_ids;
    new_ids.reserve(clipboard_objs_.size());

    for (const auto& tmpl : clipboard_objs_) {
        SceneObject copy = tmpl;
        copy.id = next_id_++;
        copy.name = tmpl.name + " (Paste " + std::to_string(paste_count_) + ")";
        if (!in_place) {
            float offset_x = 15.0f * static_cast<float>(paste_count_);
            copy.position.x += offset_x;
            for (auto& pin : copy.support_pins) {
                pin.id = next_pin_id_++;
                pin.tip_pos.x  += offset_x;
                pin.neck_pos.x += offset_x;
                pin.knee_pos.x += offset_x;
                pin.base_pos.x += offset_x;
            }
        } else {
            for (auto& pin : copy.support_pins) {
                pin.id = next_pin_id_++;
            }
        }
        copy.color = kPalette[color_cycle_++ % kPalette.size()];
        copy.mesh.mark_dirty();

        uint64_t nid = copy.id;
        bool had_pins = !copy.support_pins.empty();
        objects_.push_back(std::move(copy));
        new_ids.push_back(nid);
        if (had_pins) pin_sync_ids.push_back(nid);
    }

    for (uint64_t nid : pin_sync_ids) {
        sync_support_mesh_for(nid, SupportSettings::from_preset(SupportPreset::Medium));
    }

    if (new_ids.size() == 1) {
        secondary_id_ = (prev_sel != new_ids[0] && find(prev_sel) != nullptr) ? prev_sel : 0;
        selected_id_ = new_ids[0];
        selected_ids_ = {new_ids[0]};
    } else if (!new_ids.empty()) {
        set_selected_ids(new_ids, new_ids.back());
    }
    update_memory_accounting();
    return new_ids;
}

uint64_t Scene::paste(bool in_place) {
    auto ids = paste_multi(in_place);
    return ids.empty() ? 0 : ids.back();
}

void Scene::clear_all(bool push_undo) {
    if (objects_.empty() && groups_.empty()) return;
    if (push_undo) push_undo_state("New Scene");
    objects_.clear();
    groups_.clear();
    selected_ids_.clear();
    selected_id_ = 0;
    secondary_id_ = 0;
    update_memory_accounting();
}

// --- Scene Grouping & Inspector Item Ordering ---

SceneGroup* Scene::find_group(uint64_t gid) {
    if (gid == 0) return nullptr;
    for (auto& g : groups_) {
        if (g.id == gid) return &g;
    }
    return nullptr;
}

const SceneGroup* Scene::find_group(uint64_t gid) const {
    if (gid == 0) return nullptr;
    for (const auto& g : groups_) {
        if (g.id == gid) return &g;
    }
    return nullptr;
}

std::vector<uint64_t> Scene::group_member_ids(uint64_t gid) const {
    std::vector<uint64_t> out;
    if (gid == 0) return out;
    for (const auto& o : objects_) {
        if (o.group_id == gid) out.push_back(o.id);
    }
    return out;
}

void Scene::prune_empty_groups() {
    groups_.erase(
        std::remove_if(groups_.begin(), groups_.end(), [&](const SceneGroup& g) {
            for (const auto& o : objects_) {
                if (o.group_id == g.id) return false;
            }
            return true;
        }),
        groups_.end());
    for (auto& o : objects_) {
        if (o.group_id != 0 && find_group(o.group_id) == nullptr) {
            o.group_id = 0;
        }
    }
}

uint64_t Scene::group_selected(const std::string& name, bool push_undo) {
    std::vector<uint64_t> ids;
    for (uint64_t id : selected_ids_) {
        if (find(id) && std::find(ids.begin(), ids.end(), id) == ids.end()) {
            ids.push_back(id);
            if (const auto* sup = find_support_object_for(id)) {
                if (std::find(ids.begin(), ids.end(), sup->id) == ids.end()) {
                    ids.push_back(sup->id);
                }
            }
        }
    }
    if (ids.empty() && selected_id_ != 0 && find(selected_id_)) {
        ids.push_back(selected_id_);
        if (const auto* sup = find_support_object_for(selected_id_)) {
            ids.push_back(sup->id);
        }
    }
    if (ids.empty()) return 0;

    std::string grp_name = name;
    if (grp_name.empty()) {
        grp_name = "Group " + std::to_string(next_group_id_);
    }

    if (push_undo) push_undo_state("Group (" + grp_name + ")");

    SceneGroup g;
    g.id = next_group_id_++;
    g.name = grp_name;
    g.visible = true;
    g.collapsed = false;
    groups_.push_back(g);

    for (uint64_t id : ids) {
        if (auto* o = find(id)) {
            o->group_id = g.id;
        }
    }
    prune_empty_groups();
    return g.id;
}

bool Scene::ungroup(uint64_t gid, bool push_undo) {
    auto* grp = find_group(gid);
    if (!grp) return false;
    if (push_undo) push_undo_state("Ungroup " + grp->name);
    for (auto& o : objects_) {
        if (o.group_id == gid) o.group_id = 0;
    }
    groups_.erase(std::remove_if(groups_.begin(), groups_.end(),
                                 [gid](const SceneGroup& g) { return g.id == gid; }),
                  groups_.end());
    return true;
}

bool Scene::ungroup_selected(bool push_undo) {
    std::vector<uint64_t> gids;
    for (const auto* o : selected_objects()) {
        if (o && o->group_id != 0 &&
            std::find(gids.begin(), gids.end(), o->group_id) == gids.end()) {
            gids.push_back(o->group_id);
        }
    }
    if (gids.empty()) return false;
    if (push_undo) push_undo_state("Ungroup (" + std::to_string(gids.size()) + ")");
    for (uint64_t gid : gids) {
        for (auto& o : objects_) {
            if (o.group_id == gid) o.group_id = 0;
        }
        groups_.erase(std::remove_if(groups_.begin(), groups_.end(),
                                     [gid](const SceneGroup& g) { return g.id == gid; }),
                      groups_.end());
    }
    return true;
}

bool Scene::assign_object_to_group(uint64_t obj_id, uint64_t target_group_id, bool push_undo) {
    auto* obj = find(obj_id);
    if (!obj) return false;
    if (target_group_id != 0 && find_group(target_group_id) == nullptr) return false;
    if (obj->group_id == target_group_id) return false;

    if (push_undo) {
        const auto* tgt = find_group(target_group_id);
        push_undo_state(tgt ? ("Move " + obj->name + " to " + tgt->name)
                            : ("Remove " + obj->name + " from Group"));
    }
    obj->group_id = target_group_id;
    if (auto* sup = find_support_object_for(obj_id)) {
        sup->group_id = target_group_id;
    }
    prune_empty_groups();
    return true;
}

bool Scene::rename_group(uint64_t gid, const std::string& new_name, bool push_undo) {
    auto* grp = find_group(gid);
    if (!grp || new_name.empty() || grp->name == new_name) return false;
    if (push_undo) push_undo_state("Rename Group " + grp->name);
    grp->name = new_name;
    return true;
}

bool Scene::set_group_visible(uint64_t gid, bool visible, bool push_undo) {
    auto* grp = find_group(gid);
    if (!grp) return false;
    if (push_undo) push_undo_state(visible ? ("Show " + grp->name) : ("Hide " + grp->name));
    grp->visible = visible;
    for (auto& o : objects_) {
        if (o.group_id == gid) o.visible = visible;
    }
    return true;
}

void Scene::select_group(uint64_t gid, bool additive) {
    std::vector<uint64_t> members = group_member_ids(gid);
    if (members.empty()) return;
    uint64_t primary = members.front();
    for (uint64_t id : members) {
        if (const auto* o = find(id); o && !o->is_support_mesh) {
            primary = id;
            break;
        }
    }
    if (additive) {
        std::vector<uint64_t> merged = selected_ids_;
        for (uint64_t id : members) {
            if (std::find(merged.begin(), merged.end(), id) == merged.end()) {
                merged.push_back(id);
            }
        }
        set_selected_ids(merged, primary);
    } else {
        set_selected_ids(members, primary);
    }
}

bool Scene::move_object_in_order(uint64_t obj_id, int delta, bool push_undo) {
    if (delta == 0) return false;
    std::size_t idx = objects_.size();
    for (std::size_t i = 0; i < objects_.size(); ++i) {
        if (objects_[i].id == obj_id) { idx = i; break; }
    }
    if (idx >= objects_.size()) return false;

    const uint64_t gid = objects_[idx].group_id;
    // Find nearest sibling in the same group (or top-level if gid == 0) in direction of delta
    std::size_t swap_idx = objects_.size();
    if (delta < 0) {
        for (std::size_t i = idx; i > 0; --i) {
            if (objects_[i - 1].group_id == gid) { swap_idx = i - 1; break; }
        }
    } else {
        for (std::size_t i = idx + 1; i < objects_.size(); ++i) {
            if (objects_[i].group_id == gid) { swap_idx = i; break; }
        }
    }
    if (swap_idx >= objects_.size()) return false;

    if (push_undo) push_undo_state(delta < 0 ? ("Move " + objects_[idx].name + " Up")
                                             : ("Move " + objects_[idx].name + " Down"));
    std::swap(objects_[idx], objects_[swap_idx]);
    return true;
}

bool Scene::move_group_in_order(uint64_t gid, int delta, bool push_undo) {
    if (delta == 0 || groups_.size() < 2) return false;
    std::size_t idx = groups_.size();
    for (std::size_t i = 0; i < groups_.size(); ++i) {
        if (groups_[i].id == gid) { idx = i; break; }
    }
    if (idx >= groups_.size()) return false;
    int target = static_cast<int>(idx) + (delta < 0 ? -1 : 1);
    if (target < 0 || target >= static_cast<int>(groups_.size())) return false;

    if (push_undo) push_undo_state(delta < 0 ? ("Move " + groups_[idx].name + " Up")
                                             : ("Move " + groups_[idx].name + " Down"));
    std::swap(groups_[idx], groups_[static_cast<std::size_t>(target)]);
    return true;
}

bool Scene::reorder_from_outliner(
    const std::vector<uint64_t>& ordered_object_ids,
    const std::vector<std::pair<uint64_t, uint64_t>>& object_group_assignments,
    const std::vector<uint64_t>& ordered_group_ids,
    bool push_undo)
{
    if (ordered_object_ids.empty() && ordered_group_ids.empty()) return false;

    // Verify something actually changed before pushing an undo snapshot
    bool changed = false;
    if (ordered_group_ids.size() == groups_.size()) {
        for (std::size_t i = 0; i < groups_.size(); ++i) {
            if (groups_[i].id != ordered_group_ids[i]) { changed = true; break; }
        }
    }
    if (!changed && ordered_object_ids.size() == objects_.size()) {
        for (std::size_t i = 0; i < objects_.size(); ++i) {
            if (objects_[i].id != ordered_object_ids[i]) { changed = true; break; }
        }
    }
    if (!changed) {
        for (const auto& [oid, gid] : object_group_assignments) {
            if (const auto* o = find(oid); o && o->group_id != gid) { changed = true; break; }
        }
    }
    if (!changed) return false;

    if (push_undo) push_undo_state("Reorder Scene Inspector");

    // 1. Reorder groups_ preserving any unmentioned groups at the end
    std::vector<SceneGroup> new_groups;
    new_groups.reserve(groups_.size());
    for (uint64_t gid : ordered_group_ids) {
        if (const auto* g = find_group(gid)) {
            if (std::find_if(new_groups.begin(), new_groups.end(),
                             [gid](const SceneGroup& x) { return x.id == gid; }) == new_groups.end()) {
                new_groups.push_back(*g);
            }
        }
    }
    for (const auto& g : groups_) {
        if (std::find_if(new_groups.begin(), new_groups.end(),
                         [&](const SceneGroup& x) { return x.id == g.id; }) == new_groups.end()) {
            new_groups.push_back(g);
        }
    }
    groups_ = std::move(new_groups);

    // 2. Reorder objects_ by moving existing SceneObjects into new_objects
    std::vector<SceneObject> new_objects;
    new_objects.reserve(objects_.size());
    std::vector<bool> taken(objects_.size(), false);
    for (uint64_t oid : ordered_object_ids) {
        for (std::size_t i = 0; i < objects_.size(); ++i) {
            if (!taken[i] && objects_[i].id == oid) {
                taken[i] = true;
                new_objects.push_back(std::move(objects_[i]));
                break;
            }
        }
    }
    for (std::size_t i = 0; i < objects_.size(); ++i) {
        if (!taken[i]) new_objects.push_back(std::move(objects_[i]));
    }
    objects_ = std::move(new_objects);

    // 3. Apply group memberships
    for (const auto& [oid, gid] : object_group_assignments) {
        if (auto* o = find(oid)) {
            o->group_id = (gid == 0 || find_group(gid) != nullptr) ? gid : 0;
        }
    }
    prune_empty_groups();
    return true;
}

SceneObject* Scene::find(uint64_t id) {
    if (id == 0) return nullptr;
    for (auto& o : objects_) {
        if (o.id == id) return &o;
    }
    return nullptr;
}

const SceneObject* Scene::find(uint64_t id) const {
    if (id == 0) return nullptr;
    for (const auto& o : objects_) {
        if (o.id == id) return &o;
    }
    return nullptr;
}

bool Scene::is_selected(uint64_t id) const {
    if (id == 0) return false;
    return std::find(selected_ids_.begin(), selected_ids_.end(), id) != selected_ids_.end();
}

void Scene::sanitize_selection() {
    std::vector<uint64_t> clean;
    clean.reserve(selected_ids_.size());
    for (uint64_t id : selected_ids_) {
        if (id != 0 && find(id) != nullptr &&
            std::find(clean.begin(), clean.end(), id) == clean.end()) {
            clean.push_back(id);
        }
    }
    selected_ids_ = std::move(clean);

    if (selected_id_ != 0 && find(selected_id_) == nullptr) {
        selected_id_ = selected_ids_.empty() ? 0 : selected_ids_.back();
    }
    if (selected_id_ != 0 && !is_selected(selected_id_)) {
        selected_ids_.push_back(selected_id_);
    } else if (selected_id_ == 0 && !selected_ids_.empty()) {
        selected_id_ = selected_ids_.back();
    }

    if (secondary_id_ != 0 && (find(secondary_id_) == nullptr || secondary_id_ == selected_id_)) {
        secondary_id_ = 0;
        for (auto it = selected_ids_.rbegin(); it != selected_ids_.rend(); ++it) {
            if (*it != selected_id_) {
                secondary_id_ = *it;
                break;
            }
        }
    }
}

void Scene::set_selected(uint64_t id) {
    if (id == 0) {
        clear_selection();
        return;
    }
    if (find(id) == nullptr) return;
    if (id != selected_id_ && selected_id_ != 0 && find(selected_id_) != nullptr) {
        secondary_id_ = selected_id_;
    }
    selected_id_ = id;
    selected_ids_ = {id};
    if (secondary_id_ == selected_id_) {
        secondary_id_ = 0;
    }
}

void Scene::set_secondary(uint64_t id) {
    if (id == 0 || id == selected_id_ || find(id) == nullptr) {
        secondary_id_ = 0;
        return;
    }
    secondary_id_ = id;
}

void Scene::set_selected_ids(const std::vector<uint64_t>& ids, uint64_t primary_id) {
    selected_ids_.clear();
    selected_ids_.reserve(ids.size());
    for (uint64_t id : ids) {
        if (id != 0 && find(id) != nullptr && !is_selected(id)) {
            selected_ids_.push_back(id);
        }
    }
    if (selected_ids_.empty()) {
        selected_id_ = 0;
        secondary_id_ = 0;
        return;
    }

    if (primary_id != 0 && is_selected(primary_id)) {
        selected_id_ = primary_id;
    } else if (selected_id_ == 0 || !is_selected(selected_id_)) {
        selected_id_ = selected_ids_.back();
    }

    if (selected_ids_.size() >= 2) {
        if (secondary_id_ == 0 || secondary_id_ == selected_id_ || !is_selected(secondary_id_)) {
            secondary_id_ = 0;
            for (auto it = selected_ids_.rbegin(); it != selected_ids_.rend(); ++it) {
                if (*it != selected_id_) {
                    secondary_id_ = *it;
                    break;
                }
            }
        }
    } else if (secondary_id_ == selected_id_ || find(secondary_id_) == nullptr) {
        secondary_id_ = 0;
    }
}

void Scene::add_to_selection(uint64_t id, bool make_primary) {
    if (id == 0 || find(id) == nullptr) return;
    if (!is_selected(id)) {
        selected_ids_.push_back(id);
    }
    if (make_primary) {
        if (selected_id_ != 0 && selected_id_ != id && find(selected_id_) != nullptr) {
            secondary_id_ = selected_id_;
        }
        selected_id_ = id;
        if (secondary_id_ == selected_id_) secondary_id_ = 0;
    } else {
        if (selected_id_ == 0) {
            selected_id_ = id;
        } else if (id != selected_id_) {
            secondary_id_ = id;
        }
    }
}

void Scene::toggle_selected(uint64_t id) {
    if (id == 0 || find(id) == nullptr) return;
    if (is_selected(id)) {
        selected_ids_.erase(std::remove(selected_ids_.begin(), selected_ids_.end(), id), selected_ids_.end());
        if (selected_id_ == id) {
            selected_id_ = selected_ids_.empty() ? 0 : selected_ids_.back();
        }
        if (secondary_id_ == id || secondary_id_ == selected_id_) {
            secondary_id_ = 0;
            for (auto it = selected_ids_.rbegin(); it != selected_ids_.rend(); ++it) {
                if (*it != selected_id_) {
                    secondary_id_ = *it;
                    break;
                }
            }
        }
    } else {
        add_to_selection(id, true);
    }
}

void Scene::select_all(bool visible_only, bool include_support_meshes) {
    std::vector<uint64_t> ids;
    ids.reserve(objects_.size());
    for (const auto& o : objects_) {
        if (visible_only && !o.visible) continue;
        if (!include_support_meshes && o.is_support_mesh) continue;
        ids.push_back(o.id);
    }
    if (ids.empty() && !include_support_meshes) {
        for (const auto& o : objects_) {
            if (visible_only && !o.visible) continue;
            ids.push_back(o.id);
        }
    }
    set_selected_ids(ids, ids.empty() ? 0 : ids.back());
}

void Scene::invert_selection(bool visible_only) {
    std::vector<uint64_t> ids;
    ids.reserve(objects_.size());
    for (const auto& o : objects_) {
        if (visible_only && !o.visible) continue;
        if (o.is_support_mesh) continue;
        if (!is_selected(o.id)) ids.push_back(o.id);
    }
    set_selected_ids(ids, ids.empty() ? 0 : ids.back());
}

void Scene::clear_selection() {
    selected_ids_.clear();
    selected_id_ = 0;
    secondary_id_ = 0;
}

std::vector<SceneObject*> Scene::selected_objects() {
    std::vector<SceneObject*> out;
    out.reserve(selected_ids_.size());
    for (uint64_t id : selected_ids_) {
        if (auto* o = find(id)) out.push_back(o);
    }
    if (out.empty() && selected_id_ != 0) {
        if (auto* o = find(selected_id_)) out.push_back(o);
    }
    return out;
}

std::vector<const SceneObject*> Scene::selected_objects() const {
    std::vector<const SceneObject*> out;
    out.reserve(selected_ids_.size());
    for (uint64_t id : selected_ids_) {
        if (const auto* o = find(id)) out.push_back(o);
    }
    if (out.empty() && selected_id_ != 0) {
        if (const auto* o = find(selected_id_)) out.push_back(o);
    }
    return out;
}

AABB Scene::selection_bounds() const {
    AABB b;
    for (const SceneObject* o : selected_objects()) {
        if (o && o->visible) b.expand(o->world_aabb());
    }
    return b;
}

ScenePickResult Scene::pick(const Ray& world_ray, bool ignore_support_meshes) const {
    ScenePickResult best;
    float best_world_t = std::numeric_limits<float>::max();

    Vec3 inv_world_dir{
        (std::fabs(world_ray.dir.x) > 1e-9f) ? (1.0f / world_ray.dir.x) : 1e9f,
        (std::fabs(world_ray.dir.y) > 1e-9f) ? (1.0f / world_ray.dir.y) : 1e9f,
        (std::fabs(world_ray.dir.z) > 1e-9f) ? (1.0f / world_ray.dir.z) : 1e9f
    };

    for (const auto& obj : objects_) {
        if (!obj.visible || obj.mesh.empty()) continue;
        if (ignore_support_meshes && obj.is_support_mesh) continue;

        // Broad-phase world AABB check
        if (!obj.world_aabb().intersect_ray(world_ray.origin, inv_world_dir, best_world_t)) {
            continue;
        }

        // Transform ray to object local space for AVX raycast without transforming mesh vertices
        bool ok = false;
        Mat4 w = obj.world_matrix();
        Mat4 inv_w = w.inverted(&ok);
        if (!ok) continue;

        Vec3 lo = inv_w.transform_point(world_ray.origin);
        Vec3 ld_raw = inv_w.transform_dir(world_ray.dir);
        float ld_len = ld_raw.length();
        if (ld_len < 1e-9f) continue;
        Ray local_ray{lo, ld_raw / ld_len};

        RaycastHit hit = avx_raycast_mesh(
            obj.mesh.vx.data(), obj.mesh.vy.data(), obj.mesh.vz.data(),
            obj.mesh.i0.data(), obj.mesh.i1.data(), obj.mesh.i2.data(),
            obj.mesh.triangle_count(), local_ray);

        if (hit.hit) {
            Vec3 world_pt = w.transform_point(hit.point);
            float world_t = (world_pt - world_ray.origin).dot(world_ray.dir);
            if (world_t > 0.0f && world_t < best_world_t) {
                best_world_t = world_t;
                best.hit = true;
                best.object_id = obj.id;
                best.hit_info = hit;
                best.hit_info.t = world_t;
                best.hit_info.point = world_pt;
                Vec3 wn = inv_w.transposed().transform_dir(hit.normal);
                if (w.determinant_3x3() < 0.0f) wn = -wn;
                best.hit_info.normal = wn.normalized();
            }
        }
    }
    return best;
}

SceneObject* Scene::find_support_object_for(uint64_t model_id) {
    if (model_id == 0) return nullptr;
    for (auto& o : objects_) {
        if (o.is_support_mesh && o.support_parent_id == model_id) return &o;
    }
    return nullptr;
}

const SceneObject* Scene::find_support_object_for(uint64_t model_id) const {
    if (model_id == 0) return nullptr;
    for (const auto& o : objects_) {
        if (o.is_support_mesh && o.support_parent_id == model_id) return &o;
    }
    return nullptr;
}

SceneObject* Scene::resolve_support_target(uint64_t selected_or_support_id) {
    SceneObject* o = find(selected_or_support_id);
    if (!o) return nullptr;
    if (o->is_support_mesh && o->support_parent_id != 0) {
        return find(o->support_parent_id);
    }
    return o;
}

const SceneObject* Scene::resolve_support_target(uint64_t selected_or_support_id) const {
    const SceneObject* o = find(selected_or_support_id);
    if (!o) return nullptr;
    if (o->is_support_mesh && o->support_parent_id != 0) {
        return find(o->support_parent_id);
    }
    return o;
}

SceneObject* Scene::sync_support_mesh_for(uint64_t model_id, const SupportSettings& settings,
                                          SupportGenResult* out_res)
{
    SceneObject* model = find(model_id);
    if (!model) return nullptr;

    if (model->support_pins.empty()) {
        // Remove empty child support object if it exists
        objects_.erase(
            std::remove_if(objects_.begin(), objects_.end(),
                           [model_id](const SceneObject& o) {
                               return o.is_support_mesh && o.support_parent_id == model_id;
                           }),
            objects_.end());
        if (out_res) {
            out_res->ok = true;
            out_res->message = "Cleared supports.";
        }
        update_memory_accounting();
        return nullptr;
    }

    Mesh sup_mesh;
    SupportGenResult r = build_supports_mesh(model->support_pins, settings, sup_mesh);
    if (out_res) *out_res = r;
    if (!r.ok) return nullptr;

    if (SceneObject* existing = find_support_object_for(model_id)) {
        existing->mesh = std::move(sup_mesh);
        existing->position = {0, 0, 0};
        existing->rotation_deg = {0, 0, 0};
        existing->scale = {1, 1, 1};
        existing->visible = true;
        update_memory_accounting();
        return existing;
    }

    SceneObject sup_obj;
    sup_obj.id = next_id_++;
    sup_obj.name = "[Supports] " + model->name;
    sup_obj.mesh = std::move(sup_mesh);
    sup_obj.color = {0.26f, 0.80f, 0.64f}; // Chitubox emerald/teal support tint
    sup_obj.is_support_mesh = true;
    sup_obj.support_parent_id = model_id;
    sup_obj.group_id = model->group_id;
    sup_obj.locked = true; // Prevent accidental gizmo drag on support mesh independently
    objects_.push_back(std::move(sup_obj));
    update_memory_accounting();
    return &objects_.back();
}

void Scene::translate_supports_xy(uint64_t model_id, float dx, float dy) {
    if (std::fabs(dx) < 1e-6f && std::fabs(dy) < 1e-6f) return;
    SceneObject* model = find(model_id);
    if (!model || model->support_pins.empty()) return;

    for (auto& pin : model->support_pins) {
        pin.tip_pos.x  += dx; pin.tip_pos.y  += dy;
        pin.neck_pos.x += dx; pin.neck_pos.y += dy;
        pin.knee_pos.x += dx; pin.knee_pos.y += dy;
        pin.base_pos.x += dx; pin.base_pos.y += dy;
    }
    if (SceneObject* sup = find_support_object_for(model_id)) {
        sup->position = {0.0f, 0.0f, 0.0f};
        avx_transform_points(sup->mesh.vx.data(), sup->mesh.vy.data(), sup->mesh.vz.data(),
                             sup->mesh.vertex_count(), Mat4::translation({dx, dy, 0.0f}));
        sup->mesh.local_bounds = avx_compute_aabb(sup->mesh.vx.data(), sup->mesh.vy.data(),
                                                  sup->mesh.vz.data(), sup->mesh.vertex_count());
        sup->mesh.mark_dirty();
    }
}

uint64_t Scene::copy_supports_as_standalone(uint64_t model_or_support_id, bool push_undo) {
    const SceneObject* src = find(model_or_support_id);
    if (!src) return 0;

    const SceneObject* sup = nullptr;
    const SceneObject* parent = nullptr;
    if (src->is_support_mesh) {
        sup = src;
        if (src->support_parent_id != 0) parent = find(src->support_parent_id);
    } else {
        parent = src;
        sup = find_support_object_for(src->id);
    }
    if (!sup || sup->mesh.empty()) return 0;

    if (!MemoryBudget::instance().can_allocate(sup->memory_bytes() * 2ULL)) {
        return 0;
    }

    std::string base_name = parent ? (parent->name + " Supports (Standalone)")
                                   : (sup->name + " (Standalone)");
    uint64_t parent_id = parent ? parent->id : 0;

    // Copy support mesh & bake its world transform before mutating objects_
    Mesh standalone_mesh = sup->mesh;
    Mat4 sup_world = sup->world_matrix();
    bool need_bake = (std::fabs(sup->position.x) > 1e-5f || std::fabs(sup->position.y) > 1e-5f ||
                      std::fabs(sup->position.z) > 1e-5f ||
                      std::fabs(sup->rotation_deg.x) > 1e-5f || std::fabs(sup->rotation_deg.y) > 1e-5f ||
                      std::fabs(sup->rotation_deg.z) > 1e-5f ||
                      std::fabs(sup->scale.x - 1.0f) > 1e-5f || std::fabs(sup->scale.y - 1.0f) > 1e-5f ||
                      std::fabs(sup->scale.z - 1.0f) > 1e-5f);
    if (need_bake) {
        apply_transform_to_mesh(standalone_mesh, sup_world);
    } else {
        standalone_mesh.mark_dirty();
    }

    if (push_undo) push_undo_state("Copy Supports as Standalone");

    SceneObject obj;
    obj.id = next_id_++;
    obj.name = base_name;
    obj.mesh = std::move(standalone_mesh);
    obj.position = {0.0f, 0.0f, 0.0f};
    obj.rotation_deg = {0.0f, 0.0f, 0.0f};
    obj.scale = {1.0f, 1.0f, 1.0f};
    obj.color = {0.32f, 0.84f, 0.72f};
    obj.visible = true;
    obj.locked = false;
    obj.is_support_mesh = false;
    obj.support_parent_id = 0;

    uint64_t new_id = obj.id;
    objects_.push_back(std::move(obj));
    selected_id_ = new_id;
    selected_ids_ = {new_id};
    secondary_id_ = (parent_id != 0 && find(parent_id) != nullptr) ? parent_id : 0;
    update_memory_accounting();
    return new_id;
}

OpResult Scene::merge_and_repair_selected(uint64_t& out_merged_id, bool hide_originals, bool push_undo) {
    out_merged_id = 0;
    std::vector<uint64_t> source_ids;
    std::string result_name = "Merged & Repaired Solid";

    auto sel = selected_objects();
    if (sel.size() >= 2) {
        // Multi-selected objects (e.g. supported model + standalone copied support object)
        for (const SceneObject* o : sel) {
            if (o && !o->mesh.empty() &&
                std::find(source_ids.begin(), source_ids.end(), o->id) == source_ids.end()) {
                source_ids.push_back(o->id);
            }
        }
        if (const SceneObject* pri = selected()) {
            result_name = pri->name + " + Repaired";
        }
    } else if (sel.size() == 1) {
        // Single selected model or its [Supports] mesh -> auto-pair model + its support mesh
        const SceneObject* target = resolve_support_target(sel[0]->id);
        if (!target || target->mesh.empty()) {
            return {false, "Select a supported model (or multi-select a model and standalone supports) first."};
        }
        const SceneObject* sup = find_support_object_for(target->id);
        if (!sup || sup->mesh.empty()) {
            return {false, "Selected model has no attached supports. Multi-select the model and standalone support object to merge & repair together."};
        }
        source_ids.push_back(target->id);
        source_ids.push_back(sup->id);
        result_name = target->name + " + Supports (Repaired)";
    } else {
        return {false, "Select a supported model or multi-select objects to merge and repair."};
    }

    if (source_ids.size() < 2) {
        return {false, "At least 2 non-empty objects are required to merge and repair."};
    }

    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    meshes.reserve(source_ids.size());
    mats.reserve(source_ids.size());
    for (uint64_t id : source_ids) {
        if (const SceneObject* o = find(id)) {
            meshes.push_back(&o->mesh);
            mats.push_back(o->world_matrix());
        }
    }

    Mesh combined;
    OpResult mr = merge_meshes(meshes, mats, combined);
    if (!mr.ok) return mr;

    OpResult rr = repair_mesh(combined);
    if (!rr.ok) return rr;

    MeshDiagnostics diag = combined.compute_diagnostics();

    if (push_undo) push_undo_state("Merge & Repair (" + std::to_string(source_ids.size()) + " parts)");
    if (hide_originals) {
        for (uint64_t id : source_ids) {
            if (SceneObject* o = find(id)) o->visible = false;
        }
    }

    SceneObject obj;
    obj.id = next_id_++;
    obj.name = result_name;
    obj.mesh = std::move(combined);
    obj.color = kPalette[color_cycle_++ % kPalette.size()];
    obj.visible = true;
    obj.locked = false;
    obj.is_support_mesh = false;
    obj.support_parent_id = 0;

    out_merged_id = obj.id;
    objects_.push_back(std::move(obj));
    selected_id_ = out_merged_id;
    selected_ids_ = {out_merged_id};
    secondary_id_ = 0;
    update_memory_accounting();

    std::string status = rr.message + " | " + std::to_string(diag.triangle_count) + " tris" +
                         (diag.is_watertight ? " (WATERTIGHT)" : " (open edges: " + std::to_string(diag.open_boundary_edges) + ")");
    return {true, status};
}

AABB Scene::scene_bounds() const {
    AABB b;
    for (const auto& o : objects_) {
        if (o.visible) b.expand(o.world_aabb());
    }
    return b;
}

std::size_t Scene::total_triangles() const {
    std::size_t sum = 0;
    for (const auto& o : objects_) sum += o.mesh.triangle_count();
    return sum;
}

std::size_t Scene::total_vertices() const {
    std::size_t sum = 0;
    for (const auto& o : objects_) sum += o.mesh.vertex_count();
    return sum;
}

Scene::Snapshot Scene::capture_snapshot(const std::string& label) const {
    Snapshot s;
    s.label = label;
    s.objects = objects_;
    s.groups = groups_;
    s.selected_id = selected_id_;
    s.secondary_id = secondary_id_;
    s.selected_ids = selected_ids_;
    uint64_t bytes = 0;
    for (const auto& o : s.objects) bytes += o.memory_bytes();
    s.bytes = bytes;
    return s;
}

void Scene::restore_snapshot(const Snapshot& snap) {
    objects_ = snap.objects;
    groups_ = snap.groups;
    for (auto& o : objects_) o.mesh.mark_dirty();
    selected_id_ = snap.selected_id;
    secondary_id_ = snap.secondary_id;
    selected_ids_ = snap.selected_ids;
    sanitize_selection();
    update_memory_accounting();
}

void Scene::push_undo_state(const std::string& label) {
    redo_stack_.clear();
    Snapshot snap = capture_snapshot(label);
    // Avoid exceeding the 10 GB DDR3 undo ceiling
    if (snap.bytes <= MemoryBudget::instance().undo_ceiling_bytes()) {
        undo_stack_.push_back(std::move(snap));
        trim_undo_to_budget();
    }
    update_memory_accounting();
}

bool Scene::undo() {
    if (undo_stack_.empty()) return false;
    Snapshot current = capture_snapshot(undo_stack_.back().label);
    redo_stack_.push_back(std::move(current));
    Snapshot target = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    restore_snapshot(target);
    trim_undo_to_budget();
    update_memory_accounting();
    return true;
}

bool Scene::redo() {
    if (redo_stack_.empty()) return false;
    Snapshot current = capture_snapshot(redo_stack_.back().label);
    undo_stack_.push_back(std::move(current));
    Snapshot target = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    restore_snapshot(target);
    trim_undo_to_budget();
    update_memory_accounting();
    return true;
}

void Scene::trim_undo_to_budget() {
    const uint64_t limit = MemoryBudget::instance().undo_ceiling_bytes();
    auto sum_bytes = [&]() {
        uint64_t b = 0;
        for (const auto& s : undo_stack_) b += s.bytes;
        for (const auto& s : redo_stack_) b += s.bytes;
        return b;
    };
    while (undo_stack_.size() > kMaxUndoSteps) {
        undo_stack_.pop_front();
    }
    while (undo_stack_.size() > 1 && sum_bytes() > limit) {
        undo_stack_.pop_front();
    }
    while (!redo_stack_.empty() && sum_bytes() > limit) {
        redo_stack_.pop_front();
    }
}

void Scene::update_memory_accounting() const {
    uint64_t mesh_b = 0;
    uint64_t gpu_b = 0;
    for (const auto& o : objects_) {
        mesh_b += o.memory_bytes();
        gpu_b += o.mesh.estimated_vbo_bytes();
    }
    uint64_t undo_b = 0;
    for (const auto& s : undo_stack_) undo_b += s.bytes;
    for (const auto& s : redo_stack_) undo_b += s.bytes;

    MemoryBudget::instance().set_mesh_bytes(mesh_b);
    MemoryBudget::instance().set_gpu_bytes(gpu_b);
    MemoryBudget::instance().set_undo_bytes(undo_b);
}

void Scene::load_serialized_state(std::vector<SceneObject>&& objs,
                                  std::vector<SceneGroup>&& grps,
                                  uint64_t next_id,
                                  uint64_t next_group_id,
                                  uint64_t next_pin_id,
                                  uint64_t selected_id,
                                  uint64_t secondary_id,
                                  const std::vector<uint64_t>& selected_ids,
                                  bool clear_undo) {
    if (clear_undo) {
        undo_stack_.clear();
        redo_stack_.clear();
    } else {
        push_undo_state("Load Project");
    }
    objects_ = std::move(objs);
    groups_ = std::move(grps);

    uint64_t max_oid = 0;
    uint64_t max_pid = 0;
    for (const auto& o : objects_) {
        if (o.id > max_oid) max_oid = o.id;
        for (const auto& p : o.support_pins) {
            if (p.id > max_pid) max_pid = p.id;
        }
    }
    uint64_t max_gid = 0;
    for (const auto& g : groups_) {
        if (g.id > max_gid) max_gid = g.id;
    }

    next_id_ = std::max(next_id, max_oid + 1);
    next_group_id_ = std::max(next_group_id, max_gid + 1);
    next_pin_id_ = std::max(next_pin_id, max_pid + 1);
    selected_id_ = selected_id;
    secondary_id_ = secondary_id;
    selected_ids_ = selected_ids;
    color_cycle_ = static_cast<int>(objects_.size());

    sanitize_selection();
    update_memory_accounting();
}

} // namespace sandyr6
