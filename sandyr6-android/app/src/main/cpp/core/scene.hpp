#pragma once

#include "core/avx_math.hpp"
#include "core/mesh.hpp"
#include "core/mesh_ops.hpp"
#include "core/supports.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace sandyr6 {

struct SceneObject {
    uint64_t id = 0;
    std::string name;
    Mesh mesh;

    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 rotation_deg{0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};

    std::array<float, 3> color{0.34f, 0.65f, 0.90f};
    bool visible = true;
    bool locked = false;
    uint64_t group_id = 0; // 0 = top-level ungrouped; >0 = member of SceneGroup::id

    // Resin support linkage (Chitubox-style per-model support pins + generated support mesh)
    bool is_support_mesh = false;
    uint64_t support_parent_id = 0;
    std::vector<SupportPin> support_pins;

    Mat4 world_matrix() const {
        return Mat4::from_trs(position, rotation_deg, scale);
    }

    AABB world_aabb() const;

    // Resizes this object so its world bounding-box extent along `axis` (0=X,1=Y,2=Z)
    // equals `target_mm`. If `uniform` is true, scales X/Y/Z proportionally.
    bool scale_to_size_mm(int axis, float target_mm, bool uniform);

    // Proportionally scales down (if needed) to fit within `max_dims_mm - 2*margin_mm`
    bool fit_within_mm(const Vec3& max_dims_mm, float margin_mm = 2.0f);

    uint64_t memory_bytes() const {
        return mesh.memory_bytes() + sizeof(SceneObject) + support_pins.capacity() * sizeof(SupportPin);
    }
};

struct SceneGroup {
    uint64_t id = 0;
    std::string name;
    bool visible = true;
    bool collapsed = false;
};

struct ScenePickResult {
    bool hit = false;
    uint64_t object_id = 0;
    RaycastHit hit_info;
};

enum class AutoCopyMode {
    FillBuildPlate, // Pack maximum copies onto the active build plate
    FixedCount,     // Create exact `copy_count` additional copies in a balanced grid
    Grid            // Create explicit `grid_cols x grid_rows` array
};

struct AutoCopyOptions {
    AutoCopyMode mode = AutoCopyMode::FillBuildPlate;
    int copy_count = 3;              // Additional copies (FixedCount mode)
    int grid_cols = 2;               // Columns along X including original (Grid mode)
    int grid_rows = 2;               // Rows along Y including original (Grid mode)
    float spacing_mm = 3.0f;         // Gap between adjacent bounding boxes (mm)
    float plate_width_mm = 82.62f;   // Build plate X extent (Halot R6 default)
    float plate_depth_mm = 130.56f;  // Build plate Y extent (Halot R6 default)
    float plate_margin_mm = 2.0f;    // Edge safety margin (mm)
    bool center_on_plate = true;     // Center full tiled array on XY=(0,0)
    bool allow_rotate_90 = true;     // Try 90° Z rotation in FillBuildPlate mode if more fit
    bool include_supports = true;    // Clone & shift support pins and rebuild support meshes
    SupportSettings support_settings = SupportSettings::from_preset(SupportPreset::Medium);
};

struct AutoCopyResult {
    bool ok = false;
    std::string message;
    int cols = 0;
    int rows = 0;
    int total_instances = 0;
    int copies_created = 0;
    bool rotated_90 = false;
    std::vector<uint64_t> all_ids;
};

// Manages scene objects, selection, AVX picking, and RAM-budgeted Undo/Redo history
class Scene {
public:
    Scene();

    uint64_t add_object(const std::string& name, Mesh&& mesh, bool push_undo = true);
    bool remove_object(uint64_t id, bool push_undo = true);
    bool remove_selected(bool push_undo = true);
    uint64_t duplicate_object(uint64_t id);
    std::vector<uint64_t> duplicate_selected();
    AutoCopyResult preview_auto_copy_layout(const AutoCopyOptions& opts) const;
    AutoCopyResult auto_copy_selected(const AutoCopyOptions& opts);
    bool copy_selected();
    bool cut_selected();
    uint64_t paste(bool in_place = false);
    std::vector<uint64_t> paste_multi(bool in_place = false);
    bool has_clipboard() const { return !clipboard_objs_.empty(); }
    std::size_t clipboard_count() const { return clipboard_objs_.size(); }
    std::string clipboard_name() const {
        if (clipboard_objs_.empty()) return "";
        if (clipboard_objs_.size() == 1) return clipboard_objs_[0].name;
        return std::to_string(clipboard_objs_.size()) + " objects";
    }
    void clear_all(bool push_undo = true);

    SceneObject* find(uint64_t id);
    const SceneObject* find(uint64_t id) const;

    const std::vector<SceneObject>& objects() const { return objects_; }
    std::vector<SceneObject>& objects() { return objects_; }

    // Scene Grouping & Inspector Ordering API (non-destructive groups + reorder/drag-drop)
    const std::vector<SceneGroup>& groups() const { return groups_; }
    std::vector<SceneGroup>& groups() { return groups_; }
    SceneGroup* find_group(uint64_t gid);
    const SceneGroup* find_group(uint64_t gid) const;
    std::vector<uint64_t> group_member_ids(uint64_t gid) const;
    uint64_t group_selected(const std::string& name = "", bool push_undo = true);
    bool ungroup(uint64_t gid, bool push_undo = true);
    bool ungroup_selected(bool push_undo = true);
    bool assign_object_to_group(uint64_t obj_id, uint64_t target_group_id, bool push_undo = true);
    bool rename_group(uint64_t gid, const std::string& new_name, bool push_undo = true);
    bool set_group_visible(uint64_t gid, bool visible, bool push_undo = false);
    void select_group(uint64_t gid, bool additive = false);
    bool move_object_in_order(uint64_t obj_id, int delta, bool push_undo = true);
    bool move_group_in_order(uint64_t gid, int delta, bool push_undo = true);
    bool reorder_from_outliner(const std::vector<uint64_t>& ordered_object_ids,
                               const std::vector<std::pair<uint64_t, uint64_t>>& object_group_assignments,
                               const std::vector<uint64_t>& ordered_group_ids,
                               bool push_undo = true);
    void prune_empty_groups();

    // Single & Multi-Selection API
    uint64_t selected_id() const { return selected_id_; }
    uint64_t secondary_id() const { return secondary_id_; }
    const std::vector<uint64_t>& selected_ids() const { return selected_ids_; }
    std::size_t selection_count() const { return selected_ids_.size(); }
    bool is_selected(uint64_t id) const;

    void set_selected(uint64_t id);
    void set_secondary(uint64_t id);
    void set_selected_ids(const std::vector<uint64_t>& ids, uint64_t primary_id = 0);
    void add_to_selection(uint64_t id, bool make_primary = true);
    void toggle_selected(uint64_t id);
    void select_all(bool visible_only = true, bool include_support_meshes = false);
    void invert_selection(bool visible_only = true);
    void clear_selection();

    SceneObject* selected() { return find(selected_id_); }
    const SceneObject* selected() const { return find(selected_id_); }
    SceneObject* secondary() { return find(secondary_id_); }
    const SceneObject* secondary() const { return find(secondary_id_); }
    std::vector<SceneObject*> selected_objects();
    std::vector<const SceneObject*> selected_objects() const;
    AABB selection_bounds() const;

    // AVX-accelerated raycast picking across all visible objects
    ScenePickResult pick(const Ray& world_ray, bool ignore_support_meshes = false) const;

    // Support helpers
    SceneObject* find_support_object_for(uint64_t model_id);
    const SceneObject* find_support_object_for(uint64_t model_id) const;
    SceneObject* resolve_support_target(uint64_t selected_or_support_id);
    const SceneObject* resolve_support_target(uint64_t selected_or_support_id) const;
    SceneObject* sync_support_mesh_for(uint64_t model_id, const SupportSettings& settings,
                                       SupportGenResult* out_res = nullptr);
    void translate_supports_xy(uint64_t model_id, float dx, float dy);
    // Clones a model's support mesh into an independent, unlocked, editable SceneObject
    uint64_t copy_supports_as_standalone(uint64_t model_or_support_id, bool push_undo = true);
    // Merges selected objects (or a selected model + its supports) and runs Repair & Weld into one solid
    OpResult merge_and_repair_selected(uint64_t& out_merged_id, bool hide_originals = true, bool push_undo = true);
    uint64_t& next_pin_id() { return next_pin_id_; }
    uint64_t next_id() const { return next_id_; }
    uint64_t next_group_id() const { return next_group_id_; }
    uint64_t next_pin_id_val() const { return next_pin_id_; }

    // Replaces entire scene from deserialized .sr6 project state
    void load_serialized_state(std::vector<SceneObject>&& objs,
                               std::vector<SceneGroup>&& grps,
                               uint64_t next_id,
                               uint64_t next_group_id,
                               uint64_t next_pin_id,
                               uint64_t selected_id,
                               uint64_t secondary_id,
                               const std::vector<uint64_t>& selected_ids,
                               bool clear_undo = true);

    AABB scene_bounds() const;
    std::size_t total_triangles() const;
    std::size_t total_vertices() const;

    // Memory-budgeted Undo/Redo
    void push_undo_state(const std::string& label);
    bool can_undo() const { return !undo_stack_.empty(); }
    bool can_redo() const { return !redo_stack_.empty(); }
    std::string undo_label() const { return undo_stack_.empty() ? "" : undo_stack_.back().label; }
    std::string redo_label() const { return redo_stack_.empty() ? "" : redo_stack_.back().label; }
    bool undo();
    bool redo();

    // Recomputes mesh & undo memory footprint and updates global MemoryBudget
    void update_memory_accounting() const;

private:
    struct Snapshot {
        std::string label;
        std::vector<SceneObject> objects;
        std::vector<SceneGroup> groups;
        uint64_t selected_id = 0;
        uint64_t secondary_id = 0;
        std::vector<uint64_t> selected_ids;
        uint64_t bytes = 0;
    };

    Snapshot capture_snapshot(const std::string& label) const;
    void restore_snapshot(const Snapshot& snap);
    void trim_undo_to_budget();
    void sanitize_selection();

    std::vector<SceneObject> objects_;
    std::vector<SceneGroup> groups_;
    uint64_t next_id_ = 1;
    uint64_t next_group_id_ = 1;
    uint64_t next_pin_id_ = 1;
    uint64_t selected_id_ = 0;
    uint64_t secondary_id_ = 0;
    std::vector<uint64_t> selected_ids_;
    int color_cycle_ = 0;

    std::deque<Snapshot> undo_stack_;
    std::deque<Snapshot> redo_stack_;
    static constexpr std::size_t kMaxUndoSteps = 32;

    // Scene object clipboard (RAM-budget checked on paste; supports single & multi-select)
    std::vector<SceneObject> clipboard_objs_;
    int paste_count_ = 0;
};

} // namespace sandyr6
