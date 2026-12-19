#pragma once

#include "core/csg.hpp"
#include "core/cure_calc.hpp"
#include "core/obj_io.hpp"
#include "core/project_io.hpp"
#include "core/scene.hpp"
#include "core/slicer_cxdlpv4.hpp"
#include "core/structural_calc.hpp"
#include "core/supports.hpp"
#include "core/uv_sim.hpp"
#include "ui/viewport.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMainWindow>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QTreeWidget>

namespace sandyr6 {

class OutlinerTreeWidget : public QTreeWidget {
    Q_OBJECT
public:
    explicit OutlinerTreeWidget(QWidget* parent = nullptr);

signals:
    void items_reordered();

protected:
    void dropEvent(QDropEvent* event) override;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override = default;

    void open_stl_path(const QString& path);
    void open_obj_path(const QString& path, const ObjImportOptions& opts = {}, bool clear_scene = false);
    void open_project_path(const QString& path);
    void open_model_path(const QString& path, bool clear_scene = false);

private slots:
    // File operations
    void on_new_scene();
    void on_open_project();
    void on_save_project();
    void on_save_project_as();
    void on_save();
    void on_save_as();
    void on_save_selected_as();
    void on_import_stl();
    void on_import_obj_options();
    void on_convert_obj_to_stl();
    void on_export_selected_stl();
    void on_export_all_stl();
    void on_export_blender_obj();
    void on_slice_and_preview_halot_r6();
    void on_slice_and_export_halot_r6();
    void on_inspect_cxdlpv4();

    // Chitubox-style Support actions
    void on_support_preset(SupportPreset preset);
    void on_support_lift_model();
    void on_support_auto_generate();
    void on_support_rebuild();
    void on_support_clear();
    void on_support_copy_standalone();
    void on_merge_and_repair();
    void update_support_thickness_estimate();
    void on_sup_resin_type_changed(int idx);
    void on_sup_room_temp_changed(double temp_c);
    void on_apply_support_thickness();
    void on_apply_support_safe_lift();
    void on_viewport_add_support(quint64 object_id, const Vec3& hit_pos, const Vec3& hit_normal);
    void on_viewport_delete_support(quint64 model_id, quint64 pin_id);

    // Edit operations
    void on_undo();
    void on_redo();
    void on_select_all();
    void on_deselect_all();
    void on_invert_selection();
    void on_copy();
    void on_cut();
    void on_paste();
    void on_paste_in_place();
    void on_duplicate();
    void on_auto_copy();
    void on_delete();
    void on_rename_selected();
    void on_group_selected();
    void on_ungroup_selected();
    void on_move_outliner_up();
    void on_move_outliner_down();
    void on_change_color();
    void on_drop_to_plate();
    void on_apply_transform();
    void on_fit_to_halot_r6();

    // Primitives
    void on_add_box();
    void on_add_cylinder();
    void on_add_cone();
    void on_add_sphere();
    void on_add_torus();
    void on_add_tube();
    void on_add_plate();
    void on_add_parametric_dialog();
    void on_add_bolt_factory();
    void open_bolt_factory_dialog(int default_part_kind);

    // Mesh modifiers & CSG
    void on_mirror(int axis);
    void on_flip_normals();
    void on_repair_mesh();
    void on_cap_open_holes();
    void on_subdivide();
    void on_apply_taper();
    void on_apply_twist();
    void on_apply_bend();
    void on_apply_smooth();
    void on_apply_offset();
    void on_apply_hollow();
    void on_apply_spherize();
    void on_apply_bulge_pinch();
    void on_apply_shear();
    void on_apply_displace();
    void on_apply_radial_array();
    void on_apply_planar_cut();
    void on_merge_selected();
    void on_merge_all_visible();
    void on_csg_op(CsgOp op);
    void on_swap_csg_ab();

    // UI sync
    void refresh_all_ui();
    void sync_inspector_from_selected();
    void update_print_estimate();
    void update_exposure_estimate();
    void on_resin_type_changed(int idx);
    void on_apply_estimated_exposure();
    void update_structural_estimate();
    void on_str_resin_type_changed(int idx);
    void on_str_load_kg_changed(double kg);
    void on_str_load_n_changed(double n);
    void on_str_read_from_selected();
    void on_str_set_recommended_thickness();
    void on_str_apply_wall_to_hollow();
    void update_post_cure_estimate();
    void on_cure_station_changed(int idx);
    void on_cure_resin_type_changed(int idx);
    void on_cure_read_from_selected();
    void update_uv_light_simulation();
    void on_uv_sync_to_post_cure_diy();
    void on_uv_push_to_exposure();
    void on_transform_spin_edited();
    void on_size_mm_spin_edited();
    void on_outliner_selection_changed();
    void on_outliner_item_changed(QTreeWidgetItem* item, int column);
    void on_outliner_reordered();
    void on_outliner_context_menu(const QPoint& pos);
    void on_outliner_item_expanded(QTreeWidgetItem* item);
    void on_outliner_item_collapsed(QTreeWidgetItem* item);
    void update_hardware_monitor();

private:
    void setup_dark_theme();
    void setup_menus_and_toolbar();
    void setup_docks();
    void setup_status_bar();
    void populate_starter_scene();
    void export_mesh_dialog(const Mesh& mesh, const Mat4* transform, const QString& suggested_name);
    bool save_scene_to_path(const QString& path, StlFormat stl_fmt, bool obj_y_up, bool selected_only,
                            bool include_attached_supports = false);
    bool prompt_save_dialog(bool selected_only, int include_supports_override = -1);
    ProjectSettings capture_project_settings() const;
    void apply_project_settings_to_ui(const ProjectSettings& s);
    bool save_project_to_path(const QString& path);
    void update_window_title();
    HalotR6SliceSettings read_slicer_settings() const;
    SupportSettings read_support_settings() const;
    void apply_support_settings_to_ui(const SupportSettings& s);
    std::vector<ResinBlendComponent> active_resin_blend() const;
    void sync_creality_preset_across_tabs(int preset_idx);
    void sync_blend_enabled_across_tabs(bool enabled);
    bool run_halot_r6_slicer(SlicedJob& out_job);
    void show_slice_preview_dialog(const SlicedJob& job);
    void save_sliced_job_dialog(const SlicedJob& job);

    Scene scene_;
    ViewportWidget* viewport_ = nullptr;

    // Outliner & new primitive size widgets
    OutlinerTreeWidget* outliner_tree_ = nullptr;
    QDoubleSpinBox* new_x_mm_ = nullptr;
    QDoubleSpinBox* new_y_mm_ = nullptr;
    QDoubleSpinBox* new_z_mm_ = nullptr;

    // Transform inspector widgets
    QLabel* sel_name_label_ = nullptr;
    QDoubleSpinBox* pos_x_ = nullptr;
    QDoubleSpinBox* pos_y_ = nullptr;
    QDoubleSpinBox* pos_z_ = nullptr;
    QDoubleSpinBox* rot_x_ = nullptr;
    QDoubleSpinBox* rot_y_ = nullptr;
    QDoubleSpinBox* rot_z_ = nullptr;
    QDoubleSpinBox* scl_x_ = nullptr;
    QDoubleSpinBox* scl_y_ = nullptr;
    QDoubleSpinBox* scl_z_ = nullptr;
    QDoubleSpinBox* size_x_ = nullptr;
    QDoubleSpinBox* size_y_ = nullptr;
    QDoubleSpinBox* size_z_ = nullptr;
    QCheckBox* uniform_scale_cb_ = nullptr;
    QCheckBox* lock_cb_ = nullptr;
    QPushButton* color_btn_ = nullptr;

    // Modifier controls
    QComboBox* deform_axis_combo_ = nullptr;
    QDoubleSpinBox* taper_factor_spin_ = nullptr;
    QDoubleSpinBox* twist_angle_spin_ = nullptr;
    QDoubleSpinBox* bend_angle_spin_ = nullptr;
    QSpinBox* smooth_iters_spin_ = nullptr;
    QDoubleSpinBox* smooth_lambda_spin_ = nullptr;
    QDoubleSpinBox* offset_mm_spin_ = nullptr;
    QDoubleSpinBox* hollow_wall_spin_ = nullptr;
    QDoubleSpinBox* spherize_factor_spin_ = nullptr;
    QDoubleSpinBox* bulge_strength_spin_ = nullptr;
    QDoubleSpinBox* shear_amount_spin_ = nullptr;
    QDoubleSpinBox* disp_amp_spin_ = nullptr;
    QDoubleSpinBox* disp_freq_spin_ = nullptr;
    QComboBox* disp_mode_combo_ = nullptr;
    QSpinBox* array_count_spin_ = nullptr;
    QDoubleSpinBox* array_radius_spin_ = nullptr;
    QComboBox* cut_axis_combo_ = nullptr;
    QDoubleSpinBox* cut_pos_spin_ = nullptr;
    QCheckBox* cut_keep_above_cb_ = nullptr;
    QCheckBox* cut_cap_cb_ = nullptr;

    // CSG labels
    QLabel* csg_a_label_ = nullptr;
    QLabel* csg_b_label_ = nullptr;

    // Halot R6 Slicer controls
    QDoubleSpinBox* slice_lh_spin_ = nullptr;
    QSpinBox* slice_bot_layers_spin_ = nullptr;
    QDoubleSpinBox* slice_bot_exp_spin_ = nullptr;
    QDoubleSpinBox* slice_exp_spin_ = nullptr;
    QDoubleSpinBox* slice_loff_spin_ = nullptr;
    QDoubleSpinBox* slice_bot_lift_h_spin_ = nullptr;
    QDoubleSpinBox* slice_lift_h_spin_ = nullptr;
    QDoubleSpinBox* slice_bot_lift_spd_spin_ = nullptr;
    QDoubleSpinBox* slice_lift_spd_spin_ = nullptr;
    QDoubleSpinBox* slice_retract_spd_spin_ = nullptr;
    QComboBox* slice_aa_combo_ = nullptr;
    QCheckBox* slice_auto_center_cb_ = nullptr;
    QCheckBox* slice_auto_drop_cb_ = nullptr;
    QLabel* slice_summary_label_ = nullptr;
    SlicedJob last_sliced_job_;

    // Chitubox-style Support controls
    QDoubleSpinBox* sup_zlift_spin_ = nullptr;
    QDoubleSpinBox* sup_angle_spin_ = nullptr;
    QDoubleSpinBox* sup_spacing_spin_ = nullptr;
    QDoubleSpinBox* sup_density_spin_ = nullptr;
    QDoubleSpinBox* sup_top_diam_spin_ = nullptr;
    QDoubleSpinBox* sup_top_len_spin_ = nullptr;
    QDoubleSpinBox* sup_contact_depth_spin_ = nullptr;
    QDoubleSpinBox* sup_mid_diam_spin_ = nullptr;
    QDoubleSpinBox* sup_bot_diam_spin_ = nullptr;
    QDoubleSpinBox* sup_bot_h_spin_ = nullptr;
    QCheckBox* sup_plate_only_cb_ = nullptr;
    QCheckBox* sup_bracing_cb_ = nullptr;
    QCheckBox* sup_raft_cb_ = nullptr;
    QCheckBox* sup_slice_verify_cb_ = nullptr;
    QCheckBox* sup_y_branch_cb_ = nullptr;
    QCheckBox* sup_rails_cb_ = nullptr;
    QCheckBox* sup_internal_fb_cb_ = nullptr;
    QCheckBox* sup_highlight_ovh_cb_ = nullptr;
    QPushButton* sup_manual_add_btn_ = nullptr;
    QPushButton* sup_manual_del_btn_ = nullptr;
    QLabel* sup_summary_label_ = nullptr;
    QLabel* sup_v3_diag_label_ = nullptr;
    QComboBox* sup_creality_preset_combo_ = nullptr;
    QComboBox* sup_resin_type_combo_ = nullptr;
    QCheckBox* sup_blend_enable_cb_ = nullptr;
    QWidget* sup_blend_container_ = nullptr;
    QComboBox* sup_blend1_combo_ = nullptr;
    QSpinBox* sup_blend1_pct_ = nullptr;
    QComboBox* sup_blend2_combo_ = nullptr;
    QSpinBox* sup_blend2_pct_ = nullptr;
    QComboBox* sup_blend3_combo_ = nullptr;
    QSpinBox* sup_blend3_pct_ = nullptr;
    QDoubleSpinBox* sup_room_temp_spin_ = nullptr;
    QSpinBox* sup_humidity_spin_ = nullptr;
    QComboBox* sup_vat_film_combo_ = nullptr;
    QSpinBox* sup_fep_age_spin_ = nullptr;
    QComboBox* sup_pigment_combo_ = nullptr;
    QComboBox* sup_cavity_combo_ = nullptr;
    QSpinBox* sup_tilt_spin_ = nullptr;
    QSpinBox* sup_exp_margin_spin_ = nullptr;
    QLabel* sup_risk_badge_ = nullptr;
    QLabel* sup_calc_result_label_ = nullptr;
    SupportThicknessEstimate last_sup_thick_est_{};

    // Print Time & Resin Estimate tab widgets
    QLabel* est_fit_badge_ = nullptr;
    QLabel* est_headline_time_ = nullptr;
    QLabel* est_headline_resin_ = nullptr;
    QLabel* est_time_breakdown_ = nullptr;
    QLabel* est_resin_breakdown_ = nullptr;
    QLabel* est_exact_slice_label_ = nullptr;
    QProgressBar* est_bottle_bar_ = nullptr;
    QDoubleSpinBox* est_density_spin_ = nullptr;
    QDoubleSpinBox* est_price_spin_ = nullptr;
    QDoubleSpinBox* est_bottle_ml_spin_ = nullptr;
    QDoubleSpinBox* est_wash_loss_spin_ = nullptr;
    QComboBox* est_creality_preset_combo_ = nullptr;
    QCheckBox* est_use_blend_cb_ = nullptr;
    QComboBox* est_resin_type_combo_ = nullptr;
    QComboBox* est_pigment_combo_ = nullptr;
    QDoubleSpinBox* est_temp_spin_ = nullptr;
    QDoubleSpinBox* est_uv_mw_spin_ = nullptr;
    QSpinBox* est_lcd_age_spin_ = nullptr;
    QLabel* est_exposure_result_label_ = nullptr;
    ResinExposureEstimate last_exposure_est_{};

    // Structural Thickness & Load Capacity (N / kg) tab widgets
    QComboBox* str_creality_preset_combo_ = nullptr;
    QCheckBox* str_use_blend_cb_ = nullptr;
    QComboBox* str_resin_combo_ = nullptr;
    QComboBox* str_post_cure_combo_ = nullptr;
    QComboBox* str_load_dur_combo_ = nullptr;
    QSpinBox* str_svc_temp_spin_ = nullptr;
    QComboBox* str_shape_combo_ = nullptr;
    QComboBox* str_load_mode_combo_ = nullptr;
    QComboBox* str_orient_combo_ = nullptr;
    QDoubleSpinBox* str_span_spin_ = nullptr;
    QDoubleSpinBox* str_width_spin_ = nullptr;
    QDoubleSpinBox* str_height_spin_ = nullptr;
    QDoubleSpinBox* str_thick_spin_ = nullptr;
    QDoubleSpinBox* str_target_kg_spin_ = nullptr;
    QDoubleSpinBox* str_target_n_spin_ = nullptr;
    QDoubleSpinBox* str_sf_spin_ = nullptr;
    QLabel* str_status_badge_ = nullptr;
    QLabel* str_headline_label_ = nullptr;
    QLabel* str_detail_label_ = nullptr;
    StructuralCalcResult last_struct_res_{};

    // Post-Cure Time Engine tab widgets (4th tab in Resin & Engineering Lab)
    QComboBox* cure_creality_preset_combo_ = nullptr;
    QCheckBox* cure_use_blend_cb_ = nullptr;
    QComboBox* cure_resin_combo_ = nullptr;
    QComboBox* cure_pigment_combo_ = nullptr;
    QComboBox* cure_station_combo_ = nullptr;
    QDoubleSpinBox* cure_uv_mw_spin_ = nullptr;
    QComboBox* cure_method_combo_ = nullptr;
    QComboBox* cure_goal_combo_ = nullptr;
    QComboBox* cure_geom_combo_ = nullptr;
    QDoubleSpinBox* cure_wall_spin_ = nullptr;
    QDoubleSpinBox* cure_temp_spin_ = nullptr;
    QSpinBox* cure_exp_margin_spin_ = nullptr;
    QLabel* cure_risk_badge_ = nullptr;
    QLabel* cure_headline_label_ = nullptr;
    QLabel* cure_detail_label_ = nullptr;
    PostCureEstimate last_cure_est_{};

    // 3D UV Light Source Simulator tab widgets (5th tab in Resin & Engineering Lab)
    QCheckBox* uv_overlay_cb_ = nullptr;
    QDoubleSpinBox* uv_pos_x_spin_ = nullptr;
    QDoubleSpinBox* uv_pos_y_spin_ = nullptr;
    QDoubleSpinBox* uv_pos_z_spin_ = nullptr;
    QDoubleSpinBox* uv_watts_spin_ = nullptr;
    QDoubleSpinBox* uv_beam_deg_spin_ = nullptr;
    QSpinBox* uv_foil_pct_spin_ = nullptr;
    QCheckBox* uv_turntable_cb_ = nullptr;
    QCheckBox* uv_shadows_cb_ = nullptr;
    QCheckBox* uv_live_diy_sync_cb_ = nullptr;
    QLabel* uv_status_badge_ = nullptr;
    QLabel* uv_headline_label_ = nullptr;
    QLabel* uv_detail_label_ = nullptr;
    UvLightSimResult last_uv_sim_{};

    // Diagnostics & hardware widgets
    QLabel* diag_summary_label_ = nullptr;
    QLabel* diag_badge_label_ = nullptr;
    QLabel* hw_cpu_label_ = nullptr;
    QLabel* hw_gpu_label_ = nullptr;
    QLabel* hw_wayland_label_ = nullptr;
    QLabel* hw_ram_label_ = nullptr;
    QProgressBar* ram_bar_ = nullptr;

    // Toolbar & status bar
    QAction* act_undo_ = nullptr;
    QAction* act_redo_ = nullptr;
    QAction* act_paste_ = nullptr;
    QAction* act_paste_in_place_ = nullptr;
    QAction* act_tool_select_ = nullptr;
    QAction* act_tool_move_ = nullptr;
    QAction* act_tool_rotate_ = nullptr;
    QAction* act_tool_scale_ = nullptr;
    QAction* act_tool_sup_add_ = nullptr;
    QAction* act_tool_sup_del_ = nullptr;
    QComboBox* shading_combo_ = nullptr;
    QDockWidget* eng_lab_dock_ = nullptr;
    QTabWidget* eng_lab_tabs_ = nullptr;
    QAction* act_eng_lab_ = nullptr;
    QLabel* status_tris_label_ = nullptr;
    QLabel* status_ram_label_ = nullptr;
    QLabel* status_avx_label_ = nullptr;

    QTimer* hw_timer_ = nullptr;
    bool updating_ui_ = false;
    qint64 last_transform_undo_ms_ = 0;
    CpuInfo cpu_info_;
    QString last_dir_;
    QString current_file_path_;
    StlFormat current_stl_format_ = StlFormat::Binary;
    bool current_obj_y_up_ = false;
    bool scene_dirty_ = false;
};

} // namespace sandyr6
