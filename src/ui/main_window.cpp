#include "ui/main_window.hpp"

#include "core/bolt_factory.hpp"
#include "core/csg.hpp"
#include "core/gpu/gpu_compute.hpp"
#include "core/isa/isa_types.hpp"
#include "core/memory_budget.hpp"
#include "core/mesh_ops.hpp"
#include "core/primitives.hpp"
#include "core/stl_io.hpp"

#include <QActionGroup>
#include <QApplication>
#include <QColorDialog>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDropEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMetaObject>
#include <QPixmap>
#include <QProgressDialog>
#include <QScrollArea>
#include <QSlider>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolBar>
#include <QVBoxLayout>

#include <atomic>
#include <functional>
#include <thread>

namespace sandyr6 {

namespace {
constexpr int kOutlinerRoleId = Qt::UserRole;
constexpr int kOutlinerRoleIsGroup = Qt::UserRole + 1;

QDoubleSpinBox* make_spin(double min_v, double max_v, double step, int decimals, const QString& suffix = "") {
    auto* sp = new QDoubleSpinBox();
    sp->setRange(min_v, max_v);
    sp->setSingleStep(step);
    sp->setDecimals(decimals);
    if (!suffix.isEmpty()) sp->setSuffix(suffix);
    sp->setKeyboardTracking(false);
    return sp;
}
} // namespace

OutlinerTreeWidget::OutlinerTreeWidget(QWidget* parent) : QTreeWidget(parent) {
    setHeaderHidden(true);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::InternalMove);
    setDefaultDropAction(Qt::MoveAction);
    setIndentation(16);
    setRootIsDecorated(true);
    setContextMenuPolicy(Qt::CustomContextMenu);
}

void OutlinerTreeWidget::dropEvent(QDropEvent* event) {
    QTreeWidget::dropEvent(event);
    QTimer::singleShot(0, this, [this]() { emit items_reordered(); });
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), cpu_info_(detect_cpu_info())
{
    update_window_title();
    resize(1380, 860);
    setup_dark_theme();

    viewport_ = new ViewportWidget(&scene_, this);
    setCentralWidget(viewport_);

    connect(viewport_, &ViewportWidget::selection_changed, this, &MainWindow::refresh_all_ui);
    connect(viewport_, &ViewportWidget::transform_changed, this, [this]() {
        sync_inspector_from_selected();
        update_print_estimate();
    });
    connect(viewport_, &ViewportWidget::scene_mutated, this, &MainWindow::refresh_all_ui);
    connect(viewport_, &ViewportWidget::support_add_requested, this, &MainWindow::on_viewport_add_support);
    connect(viewport_, &ViewportWidget::support_delete_requested, this, &MainWindow::on_viewport_delete_support);
    connect(viewport_, &ViewportWidget::status_message, this, [this](const QString& m) {
        statusBar()->showMessage(m, 5000);
    });

    setup_menus_and_toolbar();
    setup_docks();
    setup_status_bar();
    populate_starter_scene();
    refresh_all_ui();

    hw_timer_ = new QTimer(this);
    connect(hw_timer_, &QTimer::timeout, this, &MainWindow::update_hardware_monitor);
    hw_timer_->start(1500);
    QTimer::singleShot(250, this, &MainWindow::update_hardware_monitor);
}

void MainWindow::setup_dark_theme() {
    setStyleSheet(R"(
        QMainWindow, QWidget {
            background-color: #1c2026;
            color: #dde3ec;
            font-size: 12px;
        }
        QMenuBar {
            background-color: #16191e;
            border-bottom: 1px solid #2b313c;
        }
        QMenuBar::item:selected, QMenu::item:selected {
            background-color: #2f5d8c;
        }
        QMenu {
            background-color: #20252d;
            border: 1px solid #353c48;
        }
        QToolBar {
            background-color: #20252d;
            border-bottom: 1px solid #2f3642;
            spacing: 4px;
            padding: 3px;
        }
        QDockWidget::title {
            background-color: #232933;
            padding: 6px;
            font-weight: bold;
            border-bottom: 1px solid #303744;
        }
        QGroupBox {
            border: 1px solid #313845;
            border-radius: 4px;
            margin-top: 8px;
            padding-top: 6px;
            font-weight: bold;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 8px;
            padding: 0 4px;
            color: #8fb8e6;
        }
        QPushButton {
            background-color: #2b323d;
            border: 1px solid #3d4656;
            border-radius: 4px;
            padding: 5px 8px;
        }
        QPushButton:hover {
            background-color: #364152;
            border-color: #547da8;
        }
        QPushButton:pressed {
            background-color: #25486b;
        }
        QDoubleSpinBox, QSpinBox, QComboBox, QListWidget, QTreeWidget {
            background-color: #15181d;
            border: 1px solid #343c4a;
            border-radius: 3px;
            padding: 3px;
        }
        QListWidget::item:selected, QTreeWidget::item:selected {
            background-color: #2b547e;
        }
        QTabWidget::pane {
            border: 1px solid #313845;
        }
        QTabBar::tab {
            background-color: #222730;
            padding: 6px 10px;
            border: 1px solid #313845;
        }
        QTabBar::tab:selected {
            background-color: #2f5d8c;
            color: #ffffff;
        }
        QProgressBar {
            border: 1px solid #3a4352;
            border-radius: 3px;
            text-align: center;
            background-color: #14171c;
        }
        QProgressBar::chunk {
            background-color: #3b82c4;
        }
        QStatusBar {
            background-color: #16191e;
            border-top: 1px solid #2b313c;
        }
    )");
}

void MainWindow::setup_menus_and_toolbar() {
    // --- File Menu ---
    auto* m_file = menuBar()->addMenu("&File");
    auto* act_new = m_file->addAction("New Scene", QKeySequence::New, this, &MainWindow::on_new_scene);
    m_file->addAction("Open Project (.sr6)...", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O), this, &MainWindow::on_open_project);
    m_file->addAction("Save Project (.sr6)...", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), this, &MainWindow::on_save_project_as);
    m_file->addSeparator();
    auto* act_import = m_file->addAction("Open / Import STL / OBJ / .sr6...", QKeySequence(Qt::CTRL | Qt::Key_I), this, &MainWindow::on_import_stl);
    m_file->addAction("Import Blender OBJ (Options)...", QKeySequence(Qt::CTRL | Qt::Key_O), this, &MainWindow::on_import_obj_options);
    m_file->addSeparator();
    auto* act_save = m_file->addAction("Save", QKeySequence::Save, this, &MainWindow::on_save);
    m_file->addAction("Save As (.stl / .obj)...", QKeySequence::SaveAs, this, &MainWindow::on_save_as);
    m_file->addAction("Save Selected As (.stl / .obj)...", QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S), this, &MainWindow::on_save_selected_as);
    m_file->addSeparator();
    m_file->addAction("Convert OBJ to STL...", this, &MainWindow::on_convert_obj_to_stl);
    auto* act_export_sel = m_file->addAction("Export Selected STL...", QKeySequence(Qt::CTRL | Qt::Key_E), this, &MainWindow::on_export_selected_stl);
    m_file->addAction("Export All Merged STL...", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E), this, &MainWindow::on_export_all_stl);
    m_file->addAction("Export Blender OBJ...", this, &MainWindow::on_export_blender_obj);
    m_file->addSeparator();
    auto* act_slice_r6 = m_file->addAction("Slice for Halot R6 (.cxdlpv4)...", QKeySequence(Qt::CTRL | Qt::Key_L), this, &MainWindow::on_slice_and_preview_halot_r6);
    m_file->addAction("Inspect .cxdlpv4 File...", this, &MainWindow::on_inspect_cxdlpv4);
    m_file->addSeparator();
    m_file->addAction("Quit", QKeySequence::Quit, this, &QWidget::close);

    // --- Edit Menu ---
    auto* m_edit = menuBar()->addMenu("&Edit");
    act_undo_ = m_edit->addAction("Undo", QKeySequence::Undo, this, &MainWindow::on_undo);
    act_redo_ = m_edit->addAction("Redo", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), this, &MainWindow::on_redo);
    m_edit->addSeparator();
    m_edit->addAction("Select All", QKeySequence::SelectAll, this, &MainWindow::on_select_all);
    m_edit->addAction("Deselect All", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A), this, &MainWindow::on_deselect_all);
    m_edit->addAction("Invert Selection", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I), this, &MainWindow::on_invert_selection);
    m_edit->addSeparator();
    m_edit->addAction("Copy", QKeySequence::Copy, this, &MainWindow::on_copy);
    m_edit->addAction("Cut", QKeySequence::Cut, this, &MainWindow::on_cut);
    act_paste_ = m_edit->addAction("Paste", QKeySequence::Paste, this, &MainWindow::on_paste);
    act_paste_in_place_ = m_edit->addAction("Paste In Place", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V), this, &MainWindow::on_paste_in_place);
    m_edit->addSeparator();
    m_edit->addAction("Duplicate Selected", QKeySequence(Qt::SHIFT | Qt::Key_D), this, &MainWindow::on_duplicate);
    m_edit->addAction("Auto Copy / Fill Build Plate...", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D), this, &MainWindow::on_auto_copy);
    m_edit->addAction("Delete Selected", QKeySequence::Delete, this, &MainWindow::on_delete);
    m_edit->addAction("Rename Selected...", QKeySequence(Qt::Key_F2), this, &MainWindow::on_rename_selected);
    m_edit->addSeparator();
    m_edit->addAction("Group Selected", QKeySequence(Qt::CTRL | Qt::Key_G), this, &MainWindow::on_group_selected);
    m_edit->addAction("Ungroup Selected", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G), this, &MainWindow::on_ungroup_selected);
    m_edit->addSeparator();
    m_edit->addAction("Drop Selected to Build Plate (Z=0)", this, &MainWindow::on_drop_to_plate);
    m_edit->addAction("Apply / Bake Transform (AVX)", this, &MainWindow::on_apply_transform);

    // --- Add Primitive Menu ---
    auto* m_add = menuBar()->addMenu("&Add");
    m_add->addAction("Box / Cube", this, &MainWindow::on_add_box);
    m_add->addAction("Cylinder", this, &MainWindow::on_add_cylinder);
    m_add->addAction("Cone / Frustum", this, &MainWindow::on_add_cone);
    m_add->addAction("UV Sphere", this, &MainWindow::on_add_sphere);
    m_add->addAction("Torus", this, &MainWindow::on_add_torus);
    m_add->addAction("Hollow Tube", this, &MainWindow::on_add_tube);
    m_add->addAction("Base Plate", this, &MainWindow::on_add_plate);
    m_add->addSeparator();
    m_add->addAction("Parametric Primitive...", QKeySequence(Qt::SHIFT | Qt::Key_A), this, &MainWindow::on_add_parametric_dialog);
    m_add->addAction("Bolt / Thread Factory...", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B), this, &MainWindow::on_add_bolt_factory);

    // --- Mesh & Boolean Menu ---
    auto* m_mesh = menuBar()->addMenu("&Mesh");
    m_mesh->addAction("Mirror X", [this]() { on_mirror(0); });
    m_mesh->addAction("Mirror Y", [this]() { on_mirror(1); });
    m_mesh->addAction("Mirror Z", [this]() { on_mirror(2); });
    m_mesh->addSeparator();
    m_mesh->addAction("Subdivide (1 -> 4)", this, &MainWindow::on_subdivide);
    m_mesh->addAction("Flip Normals", this, &MainWindow::on_flip_normals);
    m_mesh->addAction("Repair & Weld Mesh (Safe — Keeps Carved Holes)", this, &MainWindow::on_repair_mesh);
    m_mesh->addAction("Cap Open Holes (Fill Missing Faces)", this, &MainWindow::on_cap_open_holes);
    m_mesh->addAction("Copy Supports as Standalone Object", this, &MainWindow::on_support_copy_standalone);
    m_mesh->addAction("Merge & Repair Selected (Model + Supports)", this, &MainWindow::on_merge_and_repair);
    m_mesh->addAction("Merge Selected Objects", this, &MainWindow::on_merge_selected);
    m_mesh->addAction("Merge All Visible Objects", this, &MainWindow::on_merge_all_visible);
    m_mesh->addSeparator();
    m_mesh->addAction("Boolean Union (A + B)", [this]() { on_csg_op(CsgOp::Union); });
    m_mesh->addAction("Boolean Subtract (A - B)", [this]() { on_csg_op(CsgOp::Subtract); });
    m_mesh->addAction("Boolean Intersect (A & B)", [this]() { on_csg_op(CsgOp::Intersect); });

    // --- View Menu ---
    auto* m_view = menuBar()->addMenu("&View");
    m_view->addAction("Frame Selected", QKeySequence(Qt::Key_F), viewport_, &ViewportWidget::frame_selected);
    m_view->addAction("Frame All", QKeySequence(Qt::Key_A), viewport_, &ViewportWidget::frame_all);
    m_view->addSeparator();
    m_view->addAction("Isometric View", QKeySequence(Qt::Key_0), [this]() { viewport_->set_camera_preset(CameraPreset::Isometric); });
    m_view->addAction("Front View", QKeySequence(Qt::Key_1), [this]() { viewport_->set_camera_preset(CameraPreset::Front); });
    m_view->addAction("Right View", QKeySequence(Qt::Key_3), [this]() { viewport_->set_camera_preset(CameraPreset::Right); });
    m_view->addAction("Top View", QKeySequence(Qt::Key_7), [this]() { viewport_->set_camera_preset(CameraPreset::Top); });
    auto* act_ortho = m_view->addAction("Orthographic Projection", QKeySequence(Qt::Key_5));
    act_ortho->setCheckable(true);
    connect(act_ortho, &QAction::toggled, viewport_, &ViewportWidget::set_orthographic);

    auto* act_grid = m_view->addAction("Show Build Plate Grid");
    act_grid->setCheckable(true);
    act_grid->setChecked(true);
    connect(act_grid, &QAction::toggled, viewport_, &ViewportWidget::set_show_grid);

    m_view->addSeparator();
    auto* plate_grp = new QActionGroup(this);
    auto* act_plate_r6 = m_view->addAction("Build Plate: Creality Halot R6 (82.62x130.56 mm)");
    act_plate_r6->setCheckable(true);
    act_plate_r6->setChecked(true);
    auto* act_plate_220 = m_view->addAction("Build Plate: Generic 220x220 mm");
    act_plate_220->setCheckable(true);
    plate_grp->addAction(act_plate_r6);
    plate_grp->addAction(act_plate_220);
    connect(act_plate_r6,  &QAction::triggered, [this]() { viewport_->set_build_plate(BuildPlatePreset::HalotR6); });
    connect(act_plate_220, &QAction::triggered, [this]() { viewport_->set_build_plate(BuildPlatePreset::Generic220); });

    // --- Main Toolbar ---
    auto* tb = addToolBar("Tools");
    tb->setMovable(false);
    tb->addAction(act_new);
    tb->addAction(act_import);
    tb->addAction(act_save);
    tb->addAction(act_export_sel);
    tb->addAction(act_slice_r6);
    tb->addSeparator();
    tb->addAction(act_undo_);
    tb->addAction(act_redo_);
    tb->addSeparator();

    auto* tool_grp = new QActionGroup(this);
    act_tool_select_ = tb->addAction("Select (Q)");
    act_tool_select_->setShortcut(QKeySequence(Qt::Key_Q));
    act_tool_select_->setCheckable(true);
    act_tool_move_ = tb->addAction("Move (G)");
    act_tool_move_->setShortcut(QKeySequence(Qt::Key_G));
    act_tool_move_->setCheckable(true);
    act_tool_move_->setChecked(true);
    act_tool_rotate_ = tb->addAction("Rotate (R)");
    act_tool_rotate_->setShortcut(QKeySequence(Qt::Key_R));
    act_tool_rotate_->setCheckable(true);
    act_tool_scale_ = tb->addAction("Scale (S)");
    act_tool_scale_->setShortcut(QKeySequence(Qt::Key_S));
    act_tool_scale_->setCheckable(true);
    act_tool_sup_add_ = tb->addAction("+Support (P)");
    act_tool_sup_add_->setShortcut(QKeySequence(Qt::Key_P));
    act_tool_sup_add_->setCheckable(true);
    act_tool_sup_del_ = tb->addAction("-Support");
    act_tool_sup_del_->setCheckable(true);

    tool_grp->addAction(act_tool_select_);
    tool_grp->addAction(act_tool_move_);
    tool_grp->addAction(act_tool_rotate_);
    tool_grp->addAction(act_tool_scale_);
    tool_grp->addAction(act_tool_sup_add_);
    tool_grp->addAction(act_tool_sup_del_);
    auto sync_sup_btns = [this](ToolMode m) {
        viewport_->set_tool_mode(m);
        if (sup_manual_add_btn_) sup_manual_add_btn_->setChecked(m == ToolMode::AddSupport);
        if (sup_manual_del_btn_) sup_manual_del_btn_->setChecked(m == ToolMode::DeleteSupport);
    };
    connect(act_tool_select_,  &QAction::triggered, [sync_sup_btns]() { sync_sup_btns(ToolMode::Select); });
    connect(act_tool_move_,    &QAction::triggered, [sync_sup_btns]() { sync_sup_btns(ToolMode::Move); });
    connect(act_tool_rotate_,  &QAction::triggered, [sync_sup_btns]() { sync_sup_btns(ToolMode::Rotate); });
    connect(act_tool_scale_,   &QAction::triggered, [sync_sup_btns]() { sync_sup_btns(ToolMode::Scale); });
    connect(act_tool_sup_add_, &QAction::triggered, [sync_sup_btns]() { sync_sup_btns(ToolMode::AddSupport); });
    connect(act_tool_sup_del_, &QAction::triggered, [sync_sup_btns]() { sync_sup_btns(ToolMode::DeleteSupport); });

    tb->addSeparator();
    auto* act_snap = tb->addAction("Snap 1mm");
    act_snap->setCheckable(true);
    connect(act_snap, &QAction::toggled, [this](bool on) { viewport_->set_snap_to_grid(on, 1.0f); });

    tb->addSeparator();
    tb->addWidget(new QLabel(" Shading: "));
    shading_combo_ = new QComboBox();
    shading_combo_->addItems({"Solid Flat (CAD)", "Solid Smooth", "Wireframe Overlay", "Wireframe", "X-Ray", "Normal Check"});
    connect(shading_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int idx) {
        viewport_->set_shading_mode(static_cast<ShadingMode>(idx));
    });
    tb->addWidget(shading_combo_);

    tb->addSeparator();
    tb->addAction("Frame All", viewport_, &ViewportWidget::frame_all);
    tb->addSeparator();
    act_eng_lab_ = tb->addAction("Engineering Lab (F6)");
    act_eng_lab_->setShortcut(QKeySequence(Qt::Key_F6));
    act_eng_lab_->setCheckable(true);
    act_eng_lab_->setChecked(true);
    act_eng_lab_->setToolTip("Show/hide the separate Resin & Engineering Lab panel (Anti-Snap, Exposure Time, Strength)");
    connect(act_eng_lab_, &QAction::toggled, this, [this](bool on) {
        if (eng_lab_dock_) eng_lab_dock_->setVisible(on);
    });
}

void MainWindow::setup_docks() {
    // --- Left Dock: Primitives & Scene Outliner ---
    auto* left_dock = new QDockWidget("Scene & Primitives", this);
    left_dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    auto* left_w = new QWidget();
    auto* left_lay = new QVBoxLayout(left_w);
    left_lay->setContentsMargins(6, 6, 6, 6);

    auto* prim_box = new QGroupBox("Add Primitives (mm)");
    auto* prim_v = new QVBoxLayout(prim_box);
    prim_v->setSpacing(5);

    // Adjustable New Object Size (mm) for 1-click primitives
    auto* nsz_grid = new QGridLayout();
    nsz_grid->setSpacing(3);
    nsz_grid->addWidget(new QLabel("X"), 0, 0, Qt::AlignCenter);
    nsz_grid->addWidget(new QLabel("Y"), 0, 1, Qt::AlignCenter);
    nsz_grid->addWidget(new QLabel("Z (mm)"), 0, 2, Qt::AlignCenter);
    new_x_mm_ = make_spin(0.5, 2000.0, 1.0, 1); new_x_mm_->setValue(30.0);
    new_y_mm_ = make_spin(0.5, 2000.0, 1.0, 1); new_y_mm_->setValue(30.0);
    new_z_mm_ = make_spin(0.5, 2000.0, 1.0, 1); new_z_mm_->setValue(30.0);
    nsz_grid->addWidget(new_x_mm_, 1, 0);
    nsz_grid->addWidget(new_y_mm_, 1, 1);
    nsz_grid->addWidget(new_z_mm_, 1, 2);
    prim_v->addLayout(nsz_grid);

    auto* prim_grid = new QGridLayout();
    prim_grid->setSpacing(4);
    auto add_pbtn = [&](const QString& text, int r, int c, auto slot) {
        auto* b = new QPushButton(text);
        connect(b, &QPushButton::clicked, this, slot);
        prim_grid->addWidget(b, r, c);
    };
    add_pbtn("Box",      0, 0, &MainWindow::on_add_box);
    add_pbtn("Cylinder", 0, 1, &MainWindow::on_add_cylinder);
    add_pbtn("Cone",     1, 0, &MainWindow::on_add_cone);
    add_pbtn("Sphere",   1, 1, &MainWindow::on_add_sphere);
    add_pbtn("Torus",    2, 0, &MainWindow::on_add_torus);
    add_pbtn("Tube",     2, 1, &MainWindow::on_add_tube);
    add_pbtn("Plate",    3, 0, &MainWindow::on_add_plate);
    add_pbtn("Custom...",3, 1, &MainWindow::on_add_parametric_dialog);
    auto* b_bolt = new QPushButton("Bolt...");
    b_bolt->setToolTip("Open Bolt / Thread Factory (male bolts, hex nuts & resin screw-hole cutters)");
    connect(b_bolt, &QPushButton::clicked, this, [this]() { open_bolt_factory_dialog(0); });
    prim_grid->addWidget(b_bolt, 4, 0);
    auto* b_thread_cut = new QPushButton("Hole Cut...");
    b_thread_cut->setToolTip("Open Bolt Factory in Resin Screw-Hole Thread Cutter mode (for CSG Subtract A-B)");
    connect(b_thread_cut, &QPushButton::clicked, this, [this]() { open_bolt_factory_dialog(1); });
    prim_grid->addWidget(b_thread_cut, 4, 1);
    prim_v->addLayout(prim_grid);
    left_lay->addWidget(prim_box);

    auto* out_box = new QGroupBox("Scene Outliner (Drag: Move / Group)");
    auto* out_lay = new QVBoxLayout(out_box);
    outliner_tree_ = new OutlinerTreeWidget();
    outliner_tree_->setToolTip("Drag items to reorder or drop onto a group.\nClick a group to select all members. Right-click for group actions.");
    connect(outliner_tree_, &QTreeWidget::itemSelectionChanged, this, &MainWindow::on_outliner_selection_changed);
    connect(outliner_tree_, &QTreeWidget::itemChanged, this, &MainWindow::on_outliner_item_changed);
    connect(outliner_tree_, &OutlinerTreeWidget::items_reordered, this, &MainWindow::on_outliner_reordered);
    connect(outliner_tree_, &QWidget::customContextMenuRequested, this, &MainWindow::on_outliner_context_menu);
    connect(outliner_tree_, &QTreeWidget::itemExpanded, this, &MainWindow::on_outliner_item_expanded);
    connect(outliner_tree_, &QTreeWidget::itemCollapsed, this, &MainWindow::on_outliner_item_collapsed);
    out_lay->addWidget(outliner_tree_);

    auto* out_btns = new QHBoxLayout();
    auto* b_cpy = new QPushButton("Copy");
    auto* b_pst = new QPushButton("Paste");
    auto* b_dup = new QPushButton("Dup");
    auto* b_ren = new QPushButton("Ren");
    auto* b_del = new QPushButton("Del");
    connect(b_cpy, &QPushButton::clicked, this, &MainWindow::on_copy);
    connect(b_pst, &QPushButton::clicked, this, &MainWindow::on_paste);
    connect(b_dup, &QPushButton::clicked, this, &MainWindow::on_duplicate);
    connect(b_ren, &QPushButton::clicked, this, &MainWindow::on_rename_selected);
    connect(b_del, &QPushButton::clicked, this, &MainWindow::on_delete);
    out_btns->addWidget(b_cpy);
    out_btns->addWidget(b_pst);
    out_btns->addWidget(b_dup);
    out_btns->addWidget(b_ren);
    out_btns->addWidget(b_del);
    out_lay->addLayout(out_btns);

    auto* out_grp_btns = new QHBoxLayout();
    auto* b_grp = new QPushButton("Group");
    auto* b_ung = new QPushButton("Ungroup");
    auto* b_up  = new QPushButton("↑ Up");
    auto* b_dn  = new QPushButton("↓ Down");
    b_grp->setToolTip("Group selected objects together (Ctrl+G)");
    b_ung->setToolTip("Ungroup selected group or objects (Ctrl+Shift+G)");
    b_up->setToolTip("Move selected item or group up in the Scene Outliner");
    b_dn->setToolTip("Move selected item or group down in the Scene Outliner");
    connect(b_grp, &QPushButton::clicked, this, &MainWindow::on_group_selected);
    connect(b_ung, &QPushButton::clicked, this, &MainWindow::on_ungroup_selected);
    connect(b_up,  &QPushButton::clicked, this, &MainWindow::on_move_outliner_up);
    connect(b_dn,  &QPushButton::clicked, this, &MainWindow::on_move_outliner_down);
    out_grp_btns->addWidget(b_grp);
    out_grp_btns->addWidget(b_ung);
    out_grp_btns->addWidget(b_up);
    out_grp_btns->addWidget(b_dn);
    out_lay->addLayout(out_grp_btns);

    left_lay->addWidget(out_box, 1);
    left_dock->setWidget(left_w);
    left_dock->setMinimumWidth(225);
    addDockWidget(Qt::LeftDockWidgetArea, left_dock);

    // --- Right Dock: Inspector / Modifiers / Diagnostics & Hardware ---
    auto* right_dock = new QDockWidget("Inspector & Modeling", this);
    right_dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    auto* tabs = new QTabWidget();

    // TAB 1: Transform
    auto* tab_tr = new QWidget();
    auto* tr_lay = new QVBoxLayout(tab_tr);

    sel_name_label_ = new QLabel("No selection");
    sel_name_label_->setStyleSheet("font-weight: bold; color: #f0b849; font-size: 13px;");
    tr_lay->addWidget(sel_name_label_);

    auto* tf_box = new QGroupBox("Transform");
    auto* tf_grid = new QGridLayout(tf_box);
    tf_grid->addWidget(new QLabel("Pos (mm)"), 0, 0);
    pos_x_ = make_spin(-5000, 5000, 1.0, 2);
    pos_y_ = make_spin(-5000, 5000, 1.0, 2);
    pos_z_ = make_spin(-5000, 5000, 1.0, 2);
    tf_grid->addWidget(pos_x_, 0, 1); tf_grid->addWidget(pos_y_, 0, 2); tf_grid->addWidget(pos_z_, 0, 3);

    tf_grid->addWidget(new QLabel("Rot (deg)"), 1, 0);
    rot_x_ = make_spin(-3600, 3600, 5.0, 1);
    rot_y_ = make_spin(-3600, 3600, 5.0, 1);
    rot_z_ = make_spin(-3600, 3600, 5.0, 1);
    tf_grid->addWidget(rot_x_, 1, 1); tf_grid->addWidget(rot_y_, 1, 2); tf_grid->addWidget(rot_z_, 1, 3);

    tf_grid->addWidget(new QLabel("Scale"), 2, 0);
    scl_x_ = make_spin(0.001, 500.0, 0.1, 3);
    scl_y_ = make_spin(0.001, 500.0, 0.1, 3);
    scl_z_ = make_spin(0.001, 500.0, 0.1, 3);
    tf_grid->addWidget(scl_x_, 2, 1); tf_grid->addWidget(scl_y_, 2, 2); tf_grid->addWidget(scl_z_, 2, 3);

    tf_grid->addWidget(new QLabel("Size (mm)"), 3, 0);
    size_x_ = make_spin(0.1, 5000.0, 1.0, 2);
    size_y_ = make_spin(0.1, 5000.0, 1.0, 2);
    size_z_ = make_spin(0.1, 5000.0, 1.0, 2);
    tf_grid->addWidget(size_x_, 3, 1); tf_grid->addWidget(size_y_, 3, 2); tf_grid->addWidget(size_z_, 3, 3);

    for (auto* sp : {pos_x_, pos_y_, pos_z_, rot_x_, rot_y_, rot_z_, scl_x_, scl_y_, scl_z_}) {
        sp->setKeyboardTracking(true); // Live immediate 3D viewport feedback while typing
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &MainWindow::on_transform_spin_edited);
    }
    for (auto* sp : {size_x_, size_y_, size_z_}) {
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &MainWindow::on_size_mm_spin_edited);
    }

    uniform_scale_cb_ = new QCheckBox("Uniform Scale / Size");
    uniform_scale_cb_->setChecked(true);
    lock_cb_ = new QCheckBox("Lock Object");
    connect(lock_cb_, &QCheckBox::toggled, this, [this](bool locked) {
        if (updating_ui_) return;
        for (SceneObject* o : scene_.selected_objects()) {
            if (o) o->locked = locked;
        }
    });
    tf_grid->addWidget(uniform_scale_cb_, 4, 0, 1, 2);
    tf_grid->addWidget(lock_cb_, 4, 2, 1, 2);
    tr_lay->addWidget(tf_box);

    auto* quick_box = new QGroupBox("Quick Actions");
    auto* qg = new QGridLayout(quick_box);
    auto* b_drop = new QPushButton("Drop to Plate (Z=0)");
    auto* b_bake = new QPushButton("Apply Transform (AVX)");
    auto* b_fit  = new QPushButton("Fit to Halot R6");
    auto* b_flip = new QPushButton("Flip Normals");
    auto* b_rep  = new QPushButton("Repair & Weld");
    color_btn_   = new QPushButton("Object Color...");
    auto* b_msel  = new QPushButton("Merge Selected");
    auto* b_merge = new QPushButton("Merge All Visible");
    auto* b_acopy = new QPushButton("Auto Copy / Fill Plate...");
    b_acopy->setStyleSheet("background-color: #2c5b7c; font-weight: bold;");

    connect(b_drop, &QPushButton::clicked, this, &MainWindow::on_drop_to_plate);
    connect(b_bake, &QPushButton::clicked, this, &MainWindow::on_apply_transform);
    connect(b_fit,  &QPushButton::clicked, this, &MainWindow::on_fit_to_halot_r6);
    connect(b_flip, &QPushButton::clicked, this, &MainWindow::on_flip_normals);
    connect(b_rep,  &QPushButton::clicked, this, &MainWindow::on_repair_mesh);
    connect(color_btn_, &QPushButton::clicked, this, &MainWindow::on_change_color);
    connect(b_msel, &QPushButton::clicked, this, &MainWindow::on_merge_selected);
    connect(b_merge, &QPushButton::clicked, this, &MainWindow::on_merge_all_visible);
    connect(b_acopy, &QPushButton::clicked, this, &MainWindow::on_auto_copy);

    qg->addWidget(b_drop, 0, 0);    qg->addWidget(b_bake, 0, 1);
    qg->addWidget(b_fit,  1, 0);    qg->addWidget(b_flip, 1, 1);
    qg->addWidget(b_rep,  2, 0);    qg->addWidget(color_btn_, 2, 1);
    qg->addWidget(b_msel, 3, 0);    qg->addWidget(b_merge, 3, 1);
    qg->addWidget(b_acopy, 4, 0, 1, 2);
    tr_lay->addWidget(quick_box);
    tr_lay->addStretch();

    // TAB 2: Modifiers & CSG
    auto* mod_scroll = new QScrollArea();
    mod_scroll->setWidgetResizable(true);
    auto* tab_mod = new QWidget();
    auto* mod_lay = new QVBoxLayout(tab_mod);

    // Mirror
    auto* mir_box = new QGroupBox("Mirror (Flip Axis)");
    auto* mir_lay = new QHBoxLayout(mir_box);
    auto* mx = new QPushButton("Mirror X");
    auto* my = new QPushButton("Mirror Y");
    auto* mz = new QPushButton("Mirror Z");
    connect(mx, &QPushButton::clicked, [this]() { on_mirror(0); });
    connect(my, &QPushButton::clicked, [this]() { on_mirror(1); });
    connect(mz, &QPushButton::clicked, [this]() { on_mirror(2); });
    mir_lay->addWidget(mx); mir_lay->addWidget(my); mir_lay->addWidget(mz);
    mod_lay->addWidget(mir_box);

    // Deformers
    auto* def_box = new QGroupBox("AVX Deformers & Mesh Ops");
    auto* def_grid = new QGridLayout(def_box);
    def_grid->addWidget(new QLabel("Axis:"), 0, 0);
    deform_axis_combo_ = new QComboBox();
    deform_axis_combo_->addItems({"X Axis", "Y Axis", "Z Axis"});
    deform_axis_combo_->setCurrentIndex(2);
    def_grid->addWidget(deform_axis_combo_, 0, 1, 1, 2);

    taper_factor_spin_ = make_spin(-0.9, 3.0, 0.1, 2);
    taper_factor_spin_->setValue(-0.35);
    auto* b_taper = new QPushButton("Taper");
    connect(b_taper, &QPushButton::clicked, this, &MainWindow::on_apply_taper);
    def_grid->addWidget(new QLabel("Taper:"), 1, 0);
    def_grid->addWidget(taper_factor_spin_, 1, 1);
    def_grid->addWidget(b_taper, 1, 2);

    twist_angle_spin_ = make_spin(-720.0, 720.0, 15.0, 1, " deg");
    twist_angle_spin_->setValue(45.0);
    auto* b_twist = new QPushButton("Twist");
    connect(b_twist, &QPushButton::clicked, this, &MainWindow::on_apply_twist);
    def_grid->addWidget(new QLabel("Twist:"), 2, 0);
    def_grid->addWidget(twist_angle_spin_, 2, 1);
    def_grid->addWidget(b_twist, 2, 2);

    bend_angle_spin_ = make_spin(-360.0, 360.0, 15.0, 1, " deg");
    bend_angle_spin_->setValue(45.0);
    auto* b_bend = new QPushButton("Bend");
    connect(b_bend, &QPushButton::clicked, this, &MainWindow::on_apply_bend);
    def_grid->addWidget(new QLabel("Bend:"), 3, 0);
    def_grid->addWidget(bend_angle_spin_, 3, 1);
    def_grid->addWidget(b_bend, 3, 2);

    smooth_iters_spin_ = new QSpinBox();
    smooth_iters_spin_->setRange(1, 25);
    smooth_iters_spin_->setValue(2);
    smooth_lambda_spin_ = make_spin(0.05, 0.90, 0.05, 2);
    smooth_lambda_spin_->setValue(0.35);
    auto* b_smooth = new QPushButton("Smooth");
    connect(b_smooth, &QPushButton::clicked, this, &MainWindow::on_apply_smooth);
    def_grid->addWidget(new QLabel("Smooth:"), 4, 0);
    auto* sm_row = new QHBoxLayout();
    sm_row->addWidget(smooth_iters_spin_);
    sm_row->addWidget(smooth_lambda_spin_);
    def_grid->addLayout(sm_row, 4, 1);
    def_grid->addWidget(b_smooth, 4, 2);

    offset_mm_spin_ = make_spin(-50.0, 50.0, 0.5, 2, " mm");
    offset_mm_spin_->setValue(1.0);
    auto* b_off = new QPushButton("Offset");
    connect(b_off, &QPushButton::clicked, this, &MainWindow::on_apply_offset);
    def_grid->addWidget(new QLabel("Inflate:"), 5, 0);
    def_grid->addWidget(offset_mm_spin_, 5, 1);
    def_grid->addWidget(b_off, 5, 2);

    auto* b_subdiv = new QPushButton("Subdivide Triangles (1 -> 4)");
    connect(b_subdiv, &QPushButton::clicked, this, &MainWindow::on_subdivide);
    def_grid->addWidget(b_subdiv, 6, 0, 1, 3);
    mod_lay->addWidget(def_box);

    // Shape Sculpting & Arrays (v0.3)
    auto* sculpt_box = new QGroupBox("Shape Sculpting & Arrays (v0.3)");
    auto* sc_grid = new QGridLayout(sculpt_box);

    bulge_strength_spin_ = make_spin(-0.80, 2.00, 0.10, 2);
    bulge_strength_spin_->setValue(0.40);
    auto* b_bulge = new QPushButton("Bulge/Pinch");
    connect(b_bulge, &QPushButton::clicked, this, &MainWindow::on_apply_bulge_pinch);
    sc_grid->addWidget(new QLabel("Bulge:"), 0, 0);
    sc_grid->addWidget(bulge_strength_spin_, 0, 1);
    sc_grid->addWidget(b_bulge, 0, 2);

    spherize_factor_spin_ = make_spin(-0.80, 1.00, 0.10, 2);
    spherize_factor_spin_->setValue(0.65);
    auto* b_sph = new QPushButton("Spherize");
    connect(b_sph, &QPushButton::clicked, this, &MainWindow::on_apply_spherize);
    sc_grid->addWidget(new QLabel("Spherize:"), 1, 0);
    sc_grid->addWidget(spherize_factor_spin_, 1, 1);
    sc_grid->addWidget(b_sph, 1, 2);

    shear_amount_spin_ = make_spin(-2.00, 2.00, 0.10, 2);
    shear_amount_spin_->setValue(0.35);
    auto* b_shear = new QPushButton("Shear");
    connect(b_shear, &QPushButton::clicked, this, &MainWindow::on_apply_shear);
    sc_grid->addWidget(new QLabel("Shear:"), 2, 0);
    sc_grid->addWidget(shear_amount_spin_, 2, 1);
    sc_grid->addWidget(b_shear, 2, 2);

    hollow_wall_spin_ = make_spin(0.5, 25.0, 0.25, 2, " mm");
    hollow_wall_spin_->setValue(2.0);
    auto* b_hollow = new QPushButton("Hollow Shell");
    connect(b_hollow, &QPushButton::clicked, this, &MainWindow::on_apply_hollow);
    sc_grid->addWidget(new QLabel("Wall:"), 3, 0);
    sc_grid->addWidget(hollow_wall_spin_, 3, 1);
    sc_grid->addWidget(b_hollow, 3, 2);

    disp_mode_combo_ = new QComboBox();
    disp_mode_combo_->addItems({"Fluted Wave", "Organic Noise"});
    disp_amp_spin_ = make_spin(-15.0, 15.0, 0.25, 2, " mm");
    disp_amp_spin_->setValue(1.2);
    disp_freq_spin_ = make_spin(0.05, 2.00, 0.05, 2);
    disp_freq_spin_->setValue(0.30);
    auto* b_disp = new QPushButton("Displace");
    connect(b_disp, &QPushButton::clicked, this, &MainWindow::on_apply_displace);
    auto* disp_row = new QHBoxLayout();
    disp_row->addWidget(disp_amp_spin_);
    disp_row->addWidget(disp_freq_spin_);
    sc_grid->addWidget(disp_mode_combo_, 4, 0, 1, 2);
    sc_grid->addWidget(b_disp, 4, 2);
    sc_grid->addWidget(new QLabel("Amp/Freq:"), 5, 0);
    sc_grid->addLayout(disp_row, 5, 1, 1, 2);

    array_count_spin_ = new QSpinBox();
    array_count_spin_->setRange(2, 48);
    array_count_spin_->setValue(6);
    array_radius_spin_ = make_spin(0.0, 500.0, 1.0, 1, " mm");
    array_radius_spin_->setValue(15.0);
    auto* b_arr = new QPushButton("Radial Array");
    connect(b_arr, &QPushButton::clicked, this, &MainWindow::on_apply_radial_array);
    auto* arr_row = new QHBoxLayout();
    arr_row->addWidget(array_count_spin_);
    arr_row->addWidget(array_radius_spin_);
    sc_grid->addWidget(new QLabel("Array N/R:"), 6, 0);
    sc_grid->addLayout(arr_row, 6, 1);
    sc_grid->addWidget(b_arr, 6, 2);

    mod_lay->addWidget(sculpt_box);

    // Planar Cut
    auto* cut_box = new QGroupBox("Planar Cut / Slice");
    auto* cut_grid = new QGridLayout(cut_box);
    cut_axis_combo_ = new QComboBox();
    cut_axis_combo_->addItems({"X Plane", "Y Plane", "Z Plane"});
    cut_axis_combo_->setCurrentIndex(2);
    cut_pos_spin_ = make_spin(-2000.0, 2000.0, 1.0, 2, " mm");
    cut_pos_spin_->setValue(10.0);
    cut_keep_above_cb_ = new QCheckBox("Keep Above (>=)");
    cut_keep_above_cb_->setChecked(true);
    cut_cap_cb_ = new QCheckBox("Cap Cut Face");
    cut_cap_cb_->setChecked(true);
    auto* b_cut = new QPushButton("Execute Planar Cut");
    connect(b_cut, &QPushButton::clicked, this, &MainWindow::on_apply_planar_cut);

    cut_grid->addWidget(cut_axis_combo_, 0, 0);
    cut_grid->addWidget(cut_pos_spin_, 0, 1);
    cut_grid->addWidget(cut_keep_above_cb_, 1, 0);
    cut_grid->addWidget(cut_cap_cb_, 1, 1);
    cut_grid->addWidget(b_cut, 2, 0, 1, 2);
    mod_lay->addWidget(cut_box);

    // CSG Boolean
    auto* csg_box = new QGroupBox("Boolean CSG (A op B)");
    auto* csg_lay = new QVBoxLayout(csg_box);
    csg_a_label_ = new QLabel("A (Primary): —");
    csg_b_label_ = new QLabel("B (Shift+Click): —");
    csg_a_label_->setStyleSheet("color: #f0b849;");
    csg_b_label_->setStyleSheet("color: #4ddbd6;");
    csg_lay->addWidget(csg_a_label_);
    csg_lay->addWidget(csg_b_label_);

    auto* csg_btns = new QGridLayout();
    auto* b_uni = new QPushButton("Union (A+B)");
    auto* b_sub = new QPushButton("Subtract (A-B)");
    auto* b_int = new QPushButton("Intersect (A&B)");
    auto* b_swp = new QPushButton("Swap A <-> B");
    connect(b_uni, &QPushButton::clicked, [this]() { on_csg_op(CsgOp::Union); });
    connect(b_sub, &QPushButton::clicked, [this]() { on_csg_op(CsgOp::Subtract); });
    connect(b_int, &QPushButton::clicked, [this]() { on_csg_op(CsgOp::Intersect); });
    connect(b_swp, &QPushButton::clicked, this, &MainWindow::on_swap_csg_ab);
    csg_btns->addWidget(b_uni, 0, 0);
    csg_btns->addWidget(b_sub, 0, 1);
    csg_btns->addWidget(b_int, 1, 0);
    csg_btns->addWidget(b_swp, 1, 1);
    csg_lay->addLayout(csg_btns);
    mod_lay->addWidget(csg_box);
    mod_lay->addStretch();

    mod_scroll->setWidget(tab_mod);

    // TAB 3: 3D Print Diagnostics & Hardware / 10GB DDR3 Budget
    auto* tab_hw = new QWidget();
    auto* hw_lay = new QVBoxLayout(tab_hw);

    auto* diag_box = new QGroupBox("STL 3D-Print Diagnostics");
    auto* diag_v = new QVBoxLayout(diag_box);
    diag_badge_label_ = new QLabel("No Object Selected");
    diag_badge_label_->setAlignment(Qt::AlignCenter);
    diag_badge_label_->setStyleSheet("padding: 5px; border-radius: 4px; background: #2c3340; font-weight: bold;");
    diag_summary_label_ = new QLabel("Select an object to inspect dimensions, volume, and watertightness.");
    diag_summary_label_->setWordWrap(true);
    diag_v->addWidget(diag_badge_label_);
    diag_v->addWidget(diag_summary_label_);
    hw_lay->addWidget(diag_box);

    auto* sys_box = new QGroupBox("Target Hardware & 10 GB DDR3 Budget");
    auto* sys_v = new QVBoxLayout(sys_box);
    hw_cpu_label_ = new QLabel();
    hw_cpu_label_->setWordWrap(true);
    hw_gpu_label_ = new QLabel();
    hw_gpu_label_->setWordWrap(true);
    hw_wayland_label_ = new QLabel();
    hw_ram_label_ = new QLabel();
    hw_ram_label_->setWordWrap(true);
    ram_bar_ = new QProgressBar();
    ram_bar_->setRange(0, 1000);

    auto* budget_row = new QHBoxLayout();
    budget_row->addWidget(new QLabel("App RAM Ceiling:"));
    auto* ceil_spin = make_spin(1.0, 8.5, 0.5, 1, " GiB");
    ceil_spin->setValue(6.5);
    connect(ceil_spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double gib) {
        MemoryBudget::instance().set_app_ceiling_bytes(static_cast<uint64_t>(gib * 1024.0 * 1024.0 * 1024.0));
        update_hardware_monitor();
    });
    budget_row->addWidget(ceil_spin);

    sys_v->addWidget(hw_cpu_label_);
    sys_v->addWidget(hw_gpu_label_);
    sys_v->addWidget(hw_wayland_label_);
    sys_v->addWidget(ram_bar_);
    sys_v->addWidget(hw_ram_label_);
    sys_v->addLayout(budget_row);
    hw_lay->addWidget(sys_box);
    hw_lay->addStretch();

    // TAB 3.5: Chitubox-style Resin Supports (Auto & Manual)
    auto* sup_scroll = new QScrollArea();
    sup_scroll->setWidgetResizable(true);
    auto* tab_sup = new QWidget();
    auto* sup_lay = new QVBoxLayout(tab_sup);

    auto* preset_box = new QGroupBox("Support Profile (Supports Engine v3 Presets)");
    auto* preset_row = new QHBoxLayout(preset_box);
    auto* b_fine   = new QPushButton("Fine/Keycap");
    auto* b_light  = new QPushButton("Light");
    auto* b_medium = new QPushButton("Medium");
    auto* b_heavy  = new QPushButton("Heavy");
    b_fine->setStyleSheet("background-color: #2b5d8c; font-weight: bold;");
    b_fine->setToolTip("High-detail small parts & keycaps: 0.35mm tips, 2.0mm spacing, Y-branch merging, slice verification");
    connect(b_fine,   &QPushButton::clicked, [this]() { on_support_preset(SupportPreset::FineKeycap); });
    connect(b_light,  &QPushButton::clicked, [this]() { on_support_preset(SupportPreset::Light); });
    connect(b_medium, &QPushButton::clicked, [this]() { on_support_preset(SupportPreset::Medium); });
    connect(b_heavy,  &QPushButton::clicked, [this]() { on_support_preset(SupportPreset::Heavy); });
    preset_row->addWidget(b_fine);
    preset_row->addWidget(b_light);
    preset_row->addWidget(b_medium);
    preset_row->addWidget(b_heavy);
    sup_lay->addWidget(preset_box);

    // Quick Z-Lift + Overhang Detection
    auto* b_open_antisnap = new QPushButton("Open Anti-Snap Engine (Engineering Lab)...");
    b_open_antisnap->setStyleSheet("background-color: #2f5d8c; font-weight: bold; padding: 5px;");
    connect(b_open_antisnap, &QPushButton::clicked, this, [this]() {
        if (eng_lab_dock_) { eng_lab_dock_->show(); eng_lab_dock_->raise(); }
        if (eng_lab_tabs_) eng_lab_tabs_->setCurrentIndex(0);
    });
    sup_lay->addWidget(b_open_antisnap);

    auto* det_box = new QGroupBox("Overhang Detection & Z-Lift");
    auto* det_form = new QFormLayout(det_box);
    auto* zlift_row = new QHBoxLayout();
    sup_zlift_spin_ = make_spin(0.0, 40.0, 1.0, 1, " mm");
    sup_zlift_spin_->setValue(5.0);
    auto* b_zlift = new QPushButton("Lift Model");
    connect(b_zlift, &QPushButton::clicked, this, &MainWindow::on_support_lift_model);
    zlift_row->addWidget(sup_zlift_spin_);
    zlift_row->addWidget(b_zlift);

    sup_angle_spin_ = make_spin(10.0, 80.0, 5.0, 0, " deg");
    sup_angle_spin_->setValue(45.0);
    connect(sup_angle_spin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double deg) {
        viewport_->set_overhang_highlight(sup_highlight_ovh_cb_->isChecked(), static_cast<float>(deg));
    });
    sup_spacing_spin_ = make_spin(1.5, 25.0, 0.5, 1, " mm");
    sup_spacing_spin_->setValue(5.5);
    sup_density_spin_ = make_spin(10.0, 100.0, 5.0, 0, " %");
    sup_density_spin_->setValue(50.0);
    sup_highlight_ovh_cb_ = new QCheckBox("Highlight Overhangs (Red)");
    connect(sup_highlight_ovh_cb_, &QCheckBox::toggled, this, [this](bool on) {
        viewport_->set_overhang_highlight(on, static_cast<float>(sup_angle_spin_->value()));
    });

    det_form->addRow("Z-Lift Height:", zlift_row);
    det_form->addRow("Overhang Angle:", sup_angle_spin_);
    det_form->addRow("Base Spacing:", sup_spacing_spin_);
    det_form->addRow("Support Density:", sup_density_spin_);
    det_form->addRow(sup_highlight_ovh_cb_);
    sup_lay->addWidget(det_box);

    // Pillar Dimensions (Top / Middle / Bottom)
    auto* dim_box = new QGroupBox("Pillar Geometry (Top / Mid / Bottom)");
    auto* dim_form = new QFormLayout(dim_box);
    sup_top_diam_spin_      = make_spin(0.20, 2.50, 0.05, 2, " mm");
    sup_top_len_spin_       = make_spin(0.50, 10.0, 0.2,  2, " mm");
    sup_contact_depth_spin_ = make_spin(0.00, 1.00, 0.05, 2, " mm");
    sup_mid_diam_spin_      = make_spin(0.40, 4.00, 0.10, 2, " mm");
    sup_bot_diam_spin_      = make_spin(1.50, 12.0, 0.20, 2, " mm");
    sup_bot_h_spin_         = make_spin(0.30, 4.00, 0.10, 2, " mm");
    dim_form->addRow("Top Tip Diam:", sup_top_diam_spin_);
    dim_form->addRow("Top Neck Len:", sup_top_len_spin_);
    dim_form->addRow("Contact Depth:", sup_contact_depth_spin_);
    dim_form->addRow("Mid Shaft Diam:", sup_mid_diam_spin_);
    dim_form->addRow("Bottom Foot Diam:", sup_bot_diam_spin_);
    dim_form->addRow("Bottom Foot H:", sup_bot_h_spin_);
    sup_lay->addWidget(dim_box);

    // Structure options
    auto* opt_box = new QGroupBox("Structure, Build Plate & v3 Engine");
    auto* opt_lay = new QVBoxLayout(opt_box);
    sup_plate_only_cb_  = new QCheckBox("Touch Build Plate Only (dog-leg around model)");
    sup_bracing_cb_     = new QCheckBox("Auto X-Cross-Bracing (rigid tall pillars)");
    sup_raft_cb_        = new QCheckBox("Add Beveled Skate Raft (Z=0 adhesion)");
    sup_slice_verify_cb_= new QCheckBox("v3 Slice-Verified Auto-Heal + Suction Check");
    sup_y_branch_cb_    = new QCheckBox("v3 Y-Branch Tree Merging (cleaner cavities)");
    sup_rails_cb_       = new QCheckBox("v3 Leading-Edge / Thin-Rim Stabilizer Rails");
    sup_internal_fb_cb_ = new QCheckBox("v3 Zero-Drop Internal Mini-Support Fallback");
    sup_slice_verify_cb_->setChecked(true);
    sup_y_branch_cb_->setChecked(true);
    sup_rails_cb_->setChecked(true);
    sup_internal_fb_cb_->setChecked(true);
    opt_lay->addWidget(sup_plate_only_cb_);
    opt_lay->addWidget(sup_bracing_cb_);
    opt_lay->addWidget(sup_raft_cb_);
    opt_lay->addWidget(sup_slice_verify_cb_);
    opt_lay->addWidget(sup_y_branch_cb_);
    opt_lay->addWidget(sup_rails_cb_);
    opt_lay->addWidget(sup_internal_fb_cb_);
    sup_lay->addWidget(opt_box);

    // Action buttons (Auto + Manual Add/Delete + Rebuild + Clear)
    auto* b_auto_sup = new QPushButton("+ All (Auto Supports)");
    b_auto_sup->setStyleSheet("background-color: #2b7a4b; font-weight: bold; padding: 7px;");
    connect(b_auto_sup, &QPushButton::clicked, this, &MainWindow::on_support_auto_generate);

    auto* man_row = new QHBoxLayout();
    sup_manual_add_btn_ = new QPushButton("Manual Add (P)");
    sup_manual_add_btn_->setCheckable(true);
    sup_manual_add_btn_->setStyleSheet("QPushButton:checked { background-color: #2c6aa0; border-color: #7cc0ff; font-weight: bold; }");
    sup_manual_del_btn_ = new QPushButton("Manual Delete");
    sup_manual_del_btn_->setCheckable(true);
    sup_manual_del_btn_->setStyleSheet("QPushButton:checked { background-color: #8f2d2d; border-color: #ff8c8c; font-weight: bold; }");

    connect(sup_manual_add_btn_, &QPushButton::clicked, this, [this](bool on) {
        if (on) act_tool_sup_add_->trigger();
        else    act_tool_move_->trigger();
    });
    connect(sup_manual_del_btn_, &QPushButton::clicked, this, [this](bool on) {
        if (on) act_tool_sup_del_->trigger();
        else    act_tool_move_->trigger();
    });
    man_row->addWidget(sup_manual_add_btn_);
    man_row->addWidget(sup_manual_del_btn_);

    auto* util_row = new QHBoxLayout();
    auto* b_rebuild_sup = new QPushButton("Rebuild Mesh");
    auto* b_clear_sup   = new QPushButton("Clear Supports");
    connect(b_rebuild_sup, &QPushButton::clicked, this, &MainWindow::on_support_rebuild);
    connect(b_clear_sup,   &QPushButton::clicked, this, &MainWindow::on_support_clear);
    util_row->addWidget(b_rebuild_sup);
    util_row->addWidget(b_clear_sup);

    auto* standalone_row = new QHBoxLayout();
    auto* b_copy_sup_obj = new QPushButton("Copy Supports as Object");
    b_copy_sup_obj->setToolTip("Clone the support mesh into an independent, unlocked editable 3D object");
    auto* b_merge_rep_sup = new QPushButton("Merge & Repair w/ Model");
    b_merge_rep_sup->setStyleSheet("background-color: #2f5d8c; font-weight: bold;");
    b_merge_rep_sup->setToolTip("Merge selected model + supports (or multi-selected standalone supports + model) and run Repair & Weld");
    connect(b_copy_sup_obj,  &QPushButton::clicked, this, &MainWindow::on_support_copy_standalone);
    connect(b_merge_rep_sup, &QPushButton::clicked, this, &MainWindow::on_merge_and_repair);
    standalone_row->addWidget(b_copy_sup_obj);
    standalone_row->addWidget(b_merge_rep_sup);

    sup_summary_label_ = new QLabel("Select a model to generate or manually place supports.");
    sup_summary_label_->setWordWrap(true);
    sup_summary_label_->setStyleSheet("color: #aebcd0; padding: 4px;");

    sup_v3_diag_label_ = new QLabel("Supports Engine v3 ready (Non-Zero Winding solid union + 2D slice island verifier).");
    sup_v3_diag_label_->setWordWrap(true);
    sup_v3_diag_label_->setStyleSheet("color: #6ee7b7; background-color: #13221d; border: 1px solid #1f4d3b; border-radius: 4px; padding: 5px; font-size: 11px;");

    sup_lay->addWidget(b_auto_sup);
    sup_lay->addLayout(man_row);
    sup_lay->addLayout(util_row);
    sup_lay->addLayout(standalone_row);
    sup_lay->addWidget(sup_summary_label_);
    sup_lay->addWidget(sup_v3_diag_label_);
    sup_lay->addStretch();
    sup_scroll->setWidget(tab_sup);
    auto sync_sup_preview = [this]() {
        if (viewport_) viewport_->set_preview_support_settings(read_support_settings());
    };
    for (QDoubleSpinBox* sp : {sup_spacing_spin_, sup_density_spin_, sup_top_diam_spin_,
                               sup_top_len_spin_, sup_contact_depth_spin_, sup_mid_diam_spin_,
                               sup_bot_diam_spin_, sup_bot_h_spin_}) {
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, sync_sup_preview);
    }
    connect(sup_plate_only_cb_, &QCheckBox::toggled, this, sync_sup_preview);
    apply_support_settings_to_ui(SupportSettings::from_preset(SupportPreset::Medium));

    // TAB 4: Creality Halot R6 Slicer (.cxdlpv4)
    auto* slice_scroll = new QScrollArea();
    slice_scroll->setWidgetResizable(true);
    auto* tab_slice = new QWidget();
    auto* sl_lay = new QVBoxLayout(tab_slice);

    auto* r6_hdr = new QLabel("Creality Halot R6 (HALOT-R6)\n1620 x 2560 px | 82.62 x 130.56 x 160 mm | 0.051 mm XY");
    r6_hdr->setStyleSheet("background: #232b38; color: #8ec5fc; padding: 6px; border-radius: 4px; font-weight: bold;");
    r6_hdr->setWordWrap(true);
    sl_lay->addWidget(r6_hdr);

    auto* exp_box = new QGroupBox("Exposure & Layer Parameters");
    auto* exp_form = new QFormLayout(exp_box);
    slice_lh_spin_ = make_spin(0.01, 0.20, 0.01, 3, " mm");
    slice_lh_spin_->setValue(0.05);
    slice_bot_layers_spin_ = new QSpinBox();
    slice_bot_layers_spin_->setRange(0, 50);
    slice_bot_layers_spin_->setValue(4);
    slice_bot_exp_spin_ = make_spin(1.0, 180.0, 1.0, 1, " s");
    slice_bot_exp_spin_->setValue(25.0);
    slice_exp_spin_ = make_spin(0.2, 60.0, 0.1, 2, " s");
    slice_exp_spin_->setValue(1.8);
    slice_loff_spin_ = make_spin(0.0, 30.0, 0.5, 1, " s");
    slice_loff_spin_->setValue(4.0);
    slice_aa_combo_ = new QComboBox();
    slice_aa_combo_->addItems({"Off (1x crisp)", "2x2 SSAA (smooth)", "4x4 SSAA (ultra)"});

    exp_form->addRow("Layer Height:", slice_lh_spin_);
    exp_form->addRow("Bottom Layers:", slice_bot_layers_spin_);
    exp_form->addRow("Bottom Exposure:", slice_bot_exp_spin_);
    exp_form->addRow("Normal Exposure:", slice_exp_spin_);
    exp_form->addRow("Light-Off Delay:", slice_loff_spin_);
    exp_form->addRow("Anti-Aliasing:", slice_aa_combo_);
    sl_lay->addWidget(exp_box);

    auto* mot_box = new QGroupBox("Motion & Placement");
    auto* mot_form = new QFormLayout(mot_box);
    slice_bot_lift_h_spin_ = make_spin(1.0, 25.0, 0.5, 1, " mm");
    slice_bot_lift_h_spin_->setValue(6.0);
    slice_lift_h_spin_ = make_spin(1.0, 25.0, 0.5, 1, " mm");
    slice_lift_h_spin_->setValue(5.0);
    slice_bot_lift_spd_spin_ = make_spin(10.0, 300.0, 10.0, 0, " mm/min");
    slice_bot_lift_spd_spin_->setValue(60.0);
    slice_lift_spd_spin_ = make_spin(10.0, 400.0, 10.0, 0, " mm/min");
    slice_lift_spd_spin_->setValue(120.0);
    slice_retract_spd_spin_ = make_spin(10.0, 400.0, 10.0, 0, " mm/min");
    slice_retract_spd_spin_->setValue(60.0);
    slice_auto_center_cb_ = new QCheckBox("Auto-Center XY on Halot R6 Plate");
    slice_auto_center_cb_->setChecked(true);
    slice_auto_drop_cb_ = new QCheckBox("Auto-Drop Min Z to 0.0 mm");
    slice_auto_drop_cb_->setChecked(true);

    mot_form->addRow("Bottom Lift Height:", slice_bot_lift_h_spin_);
    mot_form->addRow("Lift Height:", slice_lift_h_spin_);
    mot_form->addRow("Bottom Lift Speed:", slice_bot_lift_spd_spin_);
    mot_form->addRow("Lift Speed:", slice_lift_spd_spin_);
    mot_form->addRow("Retract Speed:", slice_retract_spd_spin_);
    mot_form->addRow(slice_auto_center_cb_);
    mot_form->addRow(slice_auto_drop_cb_);
    sl_lay->addWidget(mot_box);

    auto* b_slice_prev = new QPushButton("Slice & Preview Layers...");
    b_slice_prev->setStyleSheet("background-color: #2c6aa0; font-weight: bold; padding: 7px;");
    connect(b_slice_prev, &QPushButton::clicked, this, &MainWindow::on_slice_and_preview_halot_r6);

    auto* b_slice_save = new QPushButton("Quick Slice & Save .cxdlpv4...");
    b_slice_save->setStyleSheet("background-color: #2b7a4b; font-weight: bold; padding: 7px;");
    connect(b_slice_save, &QPushButton::clicked, this, &MainWindow::on_slice_and_export_halot_r6);

    auto* b_inspect = new QPushButton("Inspect / Verify Existing .cxdlpv4...");
    connect(b_inspect, &QPushButton::clicked, this, &MainWindow::on_inspect_cxdlpv4);

    slice_summary_label_ = new QLabel("Ready to slice visible scene objects for Creality Halot R6.");
    slice_summary_label_->setWordWrap(true);
    slice_summary_label_->setStyleSheet("color: #aebcd0; padding: 4px;");

    sl_lay->addWidget(b_slice_prev);
    sl_lay->addWidget(b_slice_save);
    sl_lay->addWidget(b_inspect);
    sl_lay->addWidget(slice_summary_label_);
    sl_lay->addStretch();
    slice_scroll->setWidget(tab_slice);

    // Connect all Halot R6 printer parameter changes to live Print Estimate updates
    for (auto* sp : {slice_lh_spin_, slice_bot_exp_spin_, slice_exp_spin_, slice_loff_spin_,
                     slice_bot_lift_h_spin_, slice_lift_h_spin_,
                     slice_bot_lift_spd_spin_, slice_lift_spd_spin_, slice_retract_spd_spin_}) {
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &MainWindow::update_print_estimate);
    }
    connect(slice_bot_layers_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &MainWindow::update_print_estimate);
    connect(slice_auto_center_cb_, &QCheckBox::toggled, this, &MainWindow::update_print_estimate);
    connect(slice_auto_drop_cb_, &QCheckBox::toggled, this, &MainWindow::update_print_estimate);

    // TAB 5: Approximated Print Time & Resin Estimate
    auto* est_scroll = new QScrollArea();
    est_scroll->setWidgetResizable(true);
    auto* tab_est = new QWidget();
    auto* est_lay = new QVBoxLayout(tab_est);

    est_fit_badge_ = new QLabel("HALOT R6 FIT CHECK");
    est_fit_badge_->setAlignment(Qt::AlignCenter);
    est_fit_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
    est_lay->addWidget(est_fit_badge_);

    // Headline cards
    est_headline_time_ = new QLabel("Est. Print Time: --");
    est_headline_time_->setAlignment(Qt::AlignCenter);
    est_headline_time_->setStyleSheet("background: #232b38; color: #8ec5fc; padding: 8px; border-radius: 4px; font-size: 14px; font-weight: bold;");
    est_headline_resin_ = new QLabel("Est. Resin: --");
    est_headline_resin_->setAlignment(Qt::AlignCenter);
    est_headline_resin_->setStyleSheet("background: #232b38; color: #7ee3b5; padding: 8px; border-radius: 4px; font-size: 14px; font-weight: bold;");
    est_lay->addWidget(est_headline_time_);
    est_lay->addWidget(est_headline_resin_);

    auto* time_box = new QGroupBox("Print Time Breakdown (Halot R6 Settings)");
    auto* time_v = new QVBoxLayout(time_box);
    est_time_breakdown_ = new QLabel();
    est_time_breakdown_->setWordWrap(true);
    time_v->addWidget(est_time_breakdown_);
    est_lay->addWidget(time_box);

    auto* resin_box = new QGroupBox("Resin Volume, Weight & Cost Breakdown");
    auto* resin_v = new QVBoxLayout(resin_box);
    est_resin_breakdown_ = new QLabel();
    est_resin_breakdown_->setWordWrap(true);
    est_bottle_bar_ = new QProgressBar();
    est_bottle_bar_->setRange(0, 1000);
    resin_v->addWidget(est_resin_breakdown_);
    resin_v->addWidget(est_bottle_bar_);
    est_lay->addWidget(resin_box);

    // Resin Cost & Bottle Parameters (kept cleanly in Print Estimate tab)
    auto* cost_box = new QGroupBox("Bottle Size, Cost & Wash Loss");
    auto* cost_form = new QFormLayout(cost_box);
    est_price_spin_ = make_spin(0.0, 500.0, 1.0, 2, " /L");
    est_price_spin_->setValue(30.0);
    est_bottle_ml_spin_ = make_spin(100.0, 5000.0, 100.0, 0, " mL");
    est_bottle_ml_spin_->setValue(1000.0);
    est_wash_loss_spin_ = make_spin(0.0, 30.0, 1.0, 1, " %");
    est_wash_loss_spin_->setValue(5.0);
    for (auto* sp : {est_price_spin_, est_bottle_ml_spin_, est_wash_loss_spin_}) {
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &MainWindow::update_print_estimate);
    }
    cost_form->addRow("Resin Price:", est_price_spin_);
    cost_form->addRow("Bottle Size:", est_bottle_ml_spin_);
    cost_form->addRow("Wash/Coat Loss:", est_wash_loss_spin_);
    auto* b_open_exp_lab = new QPushButton("Open Exposure Time Core (Engineering Lab)...");
    b_open_exp_lab->setStyleSheet("background-color: #2f5d8c; font-weight: bold; padding: 5px;");
    connect(b_open_exp_lab, &QPushButton::clicked, this, [this]() {
        if (eng_lab_dock_) { eng_lab_dock_->show(); eng_lab_dock_->raise(); }
        if (eng_lab_tabs_) eng_lab_tabs_->setCurrentIndex(1);
    });
    cost_form->addRow(b_open_exp_lab);
    est_lay->addWidget(cost_box);

    auto* exact_box = new QGroupBox("Exact Sliced Comparison");
    auto* exact_v = new QVBoxLayout(exact_box);
    est_exact_slice_label_ = new QLabel("Not sliced yet — live estimate uses AVX 3D mesh volume + active Halot R6 settings.");
    est_exact_slice_label_->setWordWrap(true);
    est_exact_slice_label_->setStyleSheet("color: #aebcd0;");
    auto* b_recalc_slice = new QPushButton("Compute Exact Slice & Preview...");
    b_recalc_slice->setStyleSheet("background-color: #2c6aa0; font-weight: bold; padding: 6px;");
    connect(b_recalc_slice, &QPushButton::clicked, this, &MainWindow::on_slice_and_preview_halot_r6);
    exact_v->addWidget(est_exact_slice_label_);
    exact_v->addWidget(b_recalc_slice);
    est_lay->addWidget(exact_box);
    est_lay->addStretch();
    est_scroll->setWidget(tab_est);

    // General Inspector Tabs (focused on 3D modeling, supports placement, slicing & diagnostics)
    tabs->addTab(tab_tr, "Transform");
    tabs->addTab(mod_scroll, "Modifiers");
    tabs->addTab(sup_scroll, "Supports");
    tabs->addTab(slice_scroll, "Halot R6");
    tabs->addTab(est_scroll, "Print Est.");
    tabs->addTab(tab_hw, "Diag / HW");

    right_dock->setWidget(tabs);
    right_dock->setMinimumWidth(340);
    addDockWidget(Qt::RightDockWidgetArea, right_dock);

    // =========================================================================
    // SEPARATE TABBED ZONE (OUTSIDE GENERAL INSPECTOR): Resin & Engineering Lab
    // Houses the 3 dedicated physics cores under one unified tabbed dock:
    //   Tab 1: Anti-Snap   |   Tab 2: Exposure Time   |   Tab 3: Strength
    // =========================================================================
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);

    eng_lab_dock_ = new QDockWidget("Resin & Engineering Lab (Anti-Snap  •  Exposure Time  •  Strength)", this);
    eng_lab_dock_->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea |
                                   Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    eng_lab_tabs_ = new QTabWidget();

    const QStringList kCrealityResinItems = {
        "Creality Standard UV (~280 mPa.s)",
        "Creality Standard Plus Rigid (~350 mPa.s)",
        "Creality Plant-Based PLA (~320 mPa.s)",
        "Creality Water-Washable (~260 mPa.s)",
        "Creality Water-Washable Plus (~280 mPa.s)",
        "Creality ABS-Like (~420 mPa.s)",
        "Creality ABS-Like 2.0 Tough (~500 mPa.s)",
        "Creality 8K High-Precision (~250 mPa.s)",
        "Creality Fast / High-Speed (~85 mPa.s)",
        "Creality Tough / Engineering (~480 mPa.s)",
        "Creality Flexible / Elastomeric (~550 mPa.s)"
    };
    const QStringList kGenericResinItems = {
        "Standard Photopolymer",
        "Plant-Based / Eco (Soybean)",
        "ABS-Like (Tough Rigid)",
        "Water-Washable",
        "Fast / High-Speed (8K Rapid)",
        "Tough / Engineering (Nylon)",
        "Flexible / Elastomeric (TPU)",
        "Ceramic-Filled / High-Density",
        "Castable / Jewelry Wax-Resin"
    };
    QStringList kCrealityWithGeneric;
    kCrealityWithGeneric << "Generic Chemistry (Use Generic Type)" << kCrealityResinItems;

    // --- ENGINEERING LAB TAB 1: Anti-Snap Support Engine v2 ---
    auto* lab_anti_scroll = new QScrollArea();
    lab_anti_scroll->setWidgetResizable(true);
    auto* lab_anti_w = new QWidget();
    auto* lab_anti_row = new QHBoxLayout(lab_anti_w);
    lab_anti_row->setSpacing(10);

    auto* anti_in_box = new QGroupBox("Resin Preset / Blend & Print Factors (13 Physical Factors)");
    auto* calc_form = new QFormLayout(anti_in_box);

    sup_creality_preset_combo_ = new QComboBox();
    sup_creality_preset_combo_->addItems(kCrealityWithGeneric);
    sup_creality_preset_combo_->setCurrentIndex(static_cast<int>(CrealityResinPreset::CrealityStandard));

    sup_resin_type_combo_ = new QComboBox();
    sup_resin_type_combo_->addItems(kGenericResinItems);
    sup_resin_type_combo_->setEnabled(false);

    sup_blend_enable_cb_ = new QCheckBox("Enable Custom Resin Mix (% Blend)");
    sup_blend_enable_cb_->setChecked(false);

    sup_blend_container_ = new QWidget();
    auto* blend_v = new QVBoxLayout(sup_blend_container_);
    blend_v->setContentsMargins(0, 2, 0, 2);
    blend_v->setSpacing(4);
    auto make_blend_row = [&](QComboBox*& cb, QSpinBox*& sp, int def_preset_idx, int def_pct) {
        auto* row = new QHBoxLayout();
        row->setSpacing(4);
        cb = new QComboBox();
        cb->addItems(kCrealityResinItems);
        cb->setCurrentIndex(def_preset_idx);
        sp = new QSpinBox();
        sp->setRange(0, 100);
        sp->setSingleStep(5);
        sp->setSuffix(" %");
        sp->setValue(def_pct);
        sp->setFixedWidth(68);
        row->addWidget(cb, 1);
        row->addWidget(sp);
        blend_v->addLayout(row);
        connect(cb, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
            update_support_thickness_estimate();
            update_exposure_estimate();
            update_structural_estimate();
            update_post_cure_estimate();
        });
        connect(sp, QOverload<int>::of(&QSpinBox::valueChanged), this, [this]() {
            update_support_thickness_estimate();
            update_exposure_estimate();
            update_structural_estimate();
            update_post_cure_estimate();
        });
    };
    make_blend_row(sup_blend1_combo_, sup_blend1_pct_, 2, 30);
    make_blend_row(sup_blend2_combo_, sup_blend2_pct_, 0, 70);
    make_blend_row(sup_blend3_combo_, sup_blend3_pct_, 6,  0);

    auto* qmix_row = new QHBoxLayout();
    qmix_row->setSpacing(3);
    auto add_qmix = [&](const char* lbl, int p1, int pct1, int p2, int pct2, int p3, int pct3) {
        auto* b = new QPushButton(lbl);
        b->setStyleSheet("padding: 2px 5px; font-size: 10px;");
        connect(b, &QPushButton::clicked, this, [this, p1, pct1, p2, pct2, p3, pct3]() {
            sup_blend1_combo_->setCurrentIndex(p1); sup_blend1_pct_->setValue(pct1);
            sup_blend2_combo_->setCurrentIndex(p2); sup_blend2_pct_->setValue(pct2);
            sup_blend3_combo_->setCurrentIndex(p3); sup_blend3_pct_->setValue(pct3);
            update_support_thickness_estimate();
            update_exposure_estimate();
            update_structural_estimate();
            update_post_cure_estimate();
        });
        qmix_row->addWidget(b);
    };
    add_qmix("30 PLA/70 Std", 2, 30, 0, 70, 6, 0);
    add_qmix("50 PLA/50 Std+", 2, 50, 1, 50, 6, 0);
    add_qmix("20 ABS2/80 Std", 6, 20, 0, 80, 2, 0);
    add_qmix("15 Flx/85 ABS2", 10, 15, 6, 85, 0, 0);
    blend_v->addLayout(qmix_row);
    sup_blend_container_->setVisible(false);

    connect(sup_blend_enable_cb_, &QCheckBox::toggled, this, [this](bool on) {
        sync_blend_enabled_across_tabs(on);
    });
    connect(sup_creality_preset_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        sync_creality_preset_across_tabs(idx);
    });

    auto* env_row = new QHBoxLayout();
    sup_room_temp_spin_ = make_spin(10.0, 38.0, 1.0, 0, " C");
    sup_room_temp_spin_->setValue(22.0);
    sup_humidity_spin_ = new QSpinBox();
    sup_humidity_spin_->setRange(20, 90);
    sup_humidity_spin_->setSingleStep(5);
    sup_humidity_spin_->setValue(45);
    sup_humidity_spin_->setSuffix(" %RH");
    env_row->addWidget(sup_room_temp_spin_, 1);
    env_row->addWidget(sup_humidity_spin_, 1);

    auto* vat_row = new QHBoxLayout();
    sup_vat_film_combo_ = new QComboBox();
    sup_vat_film_combo_->addItems({"Standard FEP", "Worn/Cloudy FEP (+24%)", "nFEP / PFA (-18%)", "ACF Matte (-28%)"});
    sup_fep_age_spin_ = new QSpinBox();
    sup_fep_age_spin_->setRange(0, 250);
    sup_fep_age_spin_->setSingleStep(10);
    sup_fep_age_spin_->setValue(10);
    sup_fep_age_spin_->setSuffix(" prints");
    vat_row->addWidget(sup_vat_film_combo_, 1);
    vat_row->addWidget(sup_fep_age_spin_);

    sup_pigment_combo_ = new QComboBox();
    sup_pigment_combo_->addItems({"Clear / Translucent", "Light / White", "Standard Gray", "Dark / Black"});
    sup_pigment_combo_->setCurrentIndex(2);

    sup_cavity_combo_ = new QComboBox();
    sup_cavity_combo_->addItems({
        "Solid Model",
        "Hollow + Drain/Vent Holes (-22% peel)",
        "Hollow UNVENTED Suction Cup (+55%!)"
    });

    auto* geom_row = new QHBoxLayout();
    sup_tilt_spin_ = new QSpinBox();
    sup_tilt_spin_->setRange(0, 60);
    sup_tilt_spin_->setSingleStep(5);
    sup_tilt_spin_->setValue(25);
    sup_tilt_spin_->setSuffix(" deg tilt");
    sup_exp_margin_spin_ = new QSpinBox();
    sup_exp_margin_spin_->setRange(-25, 25);
    sup_exp_margin_spin_->setSingleStep(5);
    sup_exp_margin_spin_->setValue(0);
    sup_exp_margin_spin_->setPrefix("Exp ");
    sup_exp_margin_spin_->setSuffix("%");
    geom_row->addWidget(sup_tilt_spin_, 1);
    geom_row->addWidget(sup_exp_margin_spin_, 1);

    calc_form->addRow("Creality Resin:", sup_creality_preset_combo_);
    calc_form->addRow("Generic Type:", sup_resin_type_combo_);
    calc_form->addRow(sup_blend_enable_cb_);
    calc_form->addRow(sup_blend_container_);
    calc_form->addRow("Temp / Hum:", env_row);
    calc_form->addRow("Vat / FEP Age:", vat_row);
    calc_form->addRow("Pigment:", sup_pigment_combo_);
    calc_form->addRow("Cavity / Vent:", sup_cavity_combo_);
    calc_form->addRow("Tilt / Exp:", geom_row);

    auto* anti_out_box = new QGroupBox("Anti-Snap Support Diagnosis & Actions (AVX 1.0)");
    auto* anti_out_v = new QVBoxLayout(anti_out_box);
    sup_risk_badge_ = new QLabel("VAT-STICK RISK: --");
    sup_risk_badge_->setAlignment(Qt::AlignCenter);
    sup_risk_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
    sup_calc_result_label_ = new QLabel();
    sup_calc_result_label_->setWordWrap(true);
    sup_calc_result_label_->setStyleSheet("background: #171d26; color: #cde2f7; padding: 8px; border-radius: 4px;");
    auto* calc_btn_row = new QHBoxLayout();
    auto* b_apply_thick = new QPushButton("Apply Thickness to Supports");
    b_apply_thick->setStyleSheet("background-color: #2b7a4b; font-weight: bold; padding: 6px;");
    auto* b_apply_lift = new QPushButton("Apply Safe Lift to Halot R6");
    b_apply_lift->setStyleSheet("background-color: #2f5d8c; font-weight: bold; padding: 6px;");
    connect(b_apply_thick, &QPushButton::clicked, this, &MainWindow::on_apply_support_thickness);
    connect(b_apply_lift,  &QPushButton::clicked, this, &MainWindow::on_apply_support_safe_lift);
    calc_btn_row->addWidget(b_apply_thick);
    calc_btn_row->addWidget(b_apply_lift);
    anti_out_v->addWidget(sup_risk_badge_);
    anti_out_v->addWidget(sup_calc_result_label_, 1);
    anti_out_v->addLayout(calc_btn_row);

    connect(sup_resin_type_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::on_sup_resin_type_changed);
    connect(sup_room_temp_spin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &MainWindow::on_sup_room_temp_changed);
    connect(sup_humidity_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this]() {
        update_support_thickness_estimate();
        update_exposure_estimate();
        update_structural_estimate();
    });
    connect(sup_vat_film_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        update_support_thickness_estimate();
        update_exposure_estimate();
    });
    connect(sup_fep_age_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this]() {
        update_support_thickness_estimate();
        update_exposure_estimate();
    });
    connect(sup_pigment_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (est_pigment_combo_ && est_pigment_combo_->currentIndex() != idx) {
            est_pigment_combo_->blockSignals(true);
            est_pigment_combo_->setCurrentIndex(idx);
            est_pigment_combo_->blockSignals(false);
        }
        update_support_thickness_estimate();
        update_exposure_estimate();
    });
    connect(sup_cavity_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::update_support_thickness_estimate);
    connect(sup_tilt_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &MainWindow::update_support_thickness_estimate);
    connect(sup_exp_margin_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &MainWindow::update_support_thickness_estimate);

    lab_anti_row->addWidget(anti_in_box, 1);
    lab_anti_row->addWidget(anti_out_box, 1);
    lab_anti_scroll->setWidget(lab_anti_w);

    // --- ENGINEERING LAB TAB 2: Exposure Time Engine v2 ---
    auto* lab_exp_scroll = new QScrollArea();
    lab_exp_scroll->setWidgetResizable(true);
    auto* lab_exp_w = new QWidget();
    auto* lab_exp_row = new QHBoxLayout(lab_exp_w);
    lab_exp_row->setSpacing(10);

    auto* exp_in_box = new QGroupBox("Resin Chemistry, Viscosity & UV Optics");
    auto* mat_form = new QFormLayout(exp_in_box);

    est_creality_preset_combo_ = new QComboBox();
    est_creality_preset_combo_->addItems(kCrealityWithGeneric);
    est_creality_preset_combo_->setCurrentIndex(static_cast<int>(CrealityResinPreset::CrealityStandard));
    est_use_blend_cb_ = new QCheckBox("Use Active Custom Mix (% Blend from Anti-Snap Tab)");
    est_use_blend_cb_->setChecked(false);

    est_resin_type_combo_ = new QComboBox();
    est_resin_type_combo_->addItems(kGenericResinItems);
    est_resin_type_combo_->setEnabled(false);

    est_pigment_combo_ = new QComboBox();
    est_pigment_combo_->addItems({"Clear / Translucent", "Light / White", "Standard Gray", "Dark / Black"});
    est_pigment_combo_->setCurrentIndex(2);

    est_density_spin_ = make_spin(0.80, 2.50, 0.02, 2, " g/mL");
    est_density_spin_->setValue(1.12);
    est_temp_spin_ = make_spin(10.0, 38.0, 1.0, 0, " C");
    est_temp_spin_->setValue(22.0);
    est_uv_mw_spin_ = make_spin(1.0, 20.0, 0.5, 1, " mW/cm^2");
    est_uv_mw_spin_->setValue(5.0);
    est_lcd_age_spin_ = new QSpinBox();
    est_lcd_age_spin_->setRange(0, 3000);
    est_lcd_age_spin_->setSingleStep(100);
    est_lcd_age_spin_->setValue(0);
    est_lcd_age_spin_->setSuffix(" hrs");
    est_lcd_age_spin_->setToolTip("Mono LCD / 405 nm UV LED printing hours (~10% UV decay per 1000 hrs)");

    connect(est_creality_preset_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        sync_creality_preset_across_tabs(idx);
    });
    connect(est_use_blend_cb_, &QCheckBox::toggled, this, [this](bool on) {
        sync_blend_enabled_across_tabs(on);
    });
    connect(est_resin_type_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::on_resin_type_changed);
    connect(est_pigment_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (sup_pigment_combo_ && sup_pigment_combo_->currentIndex() != idx) {
            sup_pigment_combo_->blockSignals(true);
            sup_pigment_combo_->setCurrentIndex(idx);
            sup_pigment_combo_->blockSignals(false);
        }
        update_exposure_estimate();
        update_support_thickness_estimate();
    });
    connect(est_temp_spin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double temp_c) {
        if (sup_room_temp_spin_) {
            sup_room_temp_spin_->blockSignals(true);
            sup_room_temp_spin_->setValue(temp_c);
            sup_room_temp_spin_->blockSignals(false);
        }
        update_exposure_estimate();
        update_support_thickness_estimate();
        update_structural_estimate();
    });
    connect(est_uv_mw_spin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &MainWindow::update_exposure_estimate);
    connect(est_lcd_age_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &MainWindow::update_exposure_estimate);
    connect(est_density_spin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &MainWindow::update_print_estimate);

    mat_form->addRow("Creality Resin:", est_creality_preset_combo_);
    mat_form->addRow(est_use_blend_cb_);
    mat_form->addRow("Generic Type:", est_resin_type_combo_);
    mat_form->addRow("Pigment / Color:", est_pigment_combo_);
    mat_form->addRow("Resin Density:", est_density_spin_);
    mat_form->addRow("Resin Temp:", est_temp_spin_);
    mat_form->addRow("UV Intensity:", est_uv_mw_spin_);
    mat_form->addRow("LCD / UV Age:", est_lcd_age_spin_);

    auto* exp_out_box = new QGroupBox("Jacobs' Working Curve Calibration (AVX 1.0)");
    auto* exp_out_v = new QVBoxLayout(exp_out_box);
    est_exposure_result_label_ = new QLabel();
    est_exposure_result_label_->setWordWrap(true);
    est_exposure_result_label_->setStyleSheet("background: #171d26; color: #cde2f7; padding: 8px; border-radius: 4px;");
    auto* b_apply_exp = new QPushButton("Apply Recommended Exposure & Lift to Halot R6");
    b_apply_exp->setStyleSheet("background-color: #2b7a4b; font-weight: bold; padding: 6px;");
    connect(b_apply_exp, &QPushButton::clicked, this, &MainWindow::on_apply_estimated_exposure);
    exp_out_v->addWidget(est_exposure_result_label_, 1);
    exp_out_v->addWidget(b_apply_exp);

    lab_exp_row->addWidget(exp_in_box, 1);
    lab_exp_row->addWidget(exp_out_box, 1);
    lab_exp_scroll->setWidget(lab_exp_w);

    // --- ENGINEERING LAB TAB 3: Structural Strength Engine v2 ---
    auto* lab_str_scroll = new QScrollArea();
    lab_str_scroll->setWidgetResizable(true);
    auto* lab_str_w = new QWidget();
    auto* lab_str_row = new QHBoxLayout(lab_str_w);
    lab_str_row->setSpacing(10);

    auto* str_in_box = new QGroupBox("Geometric Figure, Resin Blend & Real-World Load Factors");
    auto* str_form = new QFormLayout(str_in_box);

    str_creality_preset_combo_ = new QComboBox();
    str_creality_preset_combo_->addItems(kCrealityWithGeneric);
    str_creality_preset_combo_->setCurrentIndex(static_cast<int>(CrealityResinPreset::CrealityStandard));
    str_use_blend_cb_ = new QCheckBox("Use Active Custom Mix (% Blend from Anti-Snap Tab)");
    str_use_blend_cb_->setChecked(false);

    str_resin_combo_ = new QComboBox();
    str_resin_combo_->addItems(kGenericResinItems);
    str_resin_combo_->setEnabled(false);

    str_post_cure_combo_ = new QComboBox();
    str_post_cure_combo_->addItems({
        "Green / Uncured (~40% strength)",
        "Standard UV Post-Cure (100%)",
        "Optimal UV + Heat 50 C (+12%)",
        "Over-Cured / Brittle (-10%, +SF)"
    });
    str_post_cure_combo_->setCurrentIndex(1);

    str_load_dur_combo_ = new QComboBox();
    str_load_dur_combo_->addItems({
        "Short-Term / Momentary (100%)",
        "Sustained Static Creep (-38%)",
        "Cyclic / Repeated Flex (-42%)",
        "Impact / Drop Shock (Ductility)"
    });

    str_svc_temp_spin_ = new QSpinBox();
    str_svc_temp_spin_->setRange(0, 75);
    str_svc_temp_spin_->setSingleStep(5);
    str_svc_temp_spin_->setValue(22);
    str_svc_temp_spin_->setSuffix(" C");

    str_shape_combo_ = new QComboBox();
    str_shape_combo_->addItems({
        "Flat Plate / Beam / Shelf",
        "Cantilever Arm / L-Bracket",
        "Hollow Box / Enclosure",
        "Solid Cylinder / Rod / Pin",
        "Hollow Tube / Pipe / Sleeve",
        "Cone / Frustum / Tapered Post",
        "Hollow Sphere / Dome / Shell",
        "Torus / Ring / Handle"
    });
    str_load_mode_combo_ = new QComboBox();
    str_load_mode_combo_->addItems({
        "Bending / Flexural",
        "Compression / Buckling",
        "Axial Tension / Pull",
        "Combined Worst-Case"
    });
    str_orient_combo_ = new QComboBox();
    str_orient_combo_->addItems({"XY In-Plane (100%)", "Angled 45 deg (92%)", "Z Across Layers (82%)"});
    str_orient_combo_->setCurrentIndex(1);

    auto* dims_row = new QHBoxLayout();
    str_span_spin_   = make_spin(2.0, 400.0, 2.0, 1, " mm"); str_span_spin_->setValue(50.0);
    str_width_spin_  = make_spin(2.0, 400.0, 2.0, 1, " mm"); str_width_spin_->setValue(30.0);
    str_height_spin_ = make_spin(2.0, 400.0, 2.0, 1, " mm"); str_height_spin_->setValue(30.0);
    dims_row->addWidget(str_span_spin_);
    dims_row->addWidget(str_width_spin_);
    dims_row->addWidget(str_height_spin_);

    auto* tw_row = new QHBoxLayout();
    str_thick_spin_ = make_spin(0.2, 100.0, 0.2, 1, " mm"); str_thick_spin_->setValue(2.5);
    str_sf_spin_    = make_spin(1.0, 8.0, 0.2, 1, " x SF"); str_sf_spin_->setValue(2.4);
    tw_row->addWidget(str_thick_spin_);
    tw_row->addWidget(str_sf_spin_);

    auto* load_row = new QHBoxLayout();
    str_target_kg_spin_ = make_spin(0.05, 2000.0, 0.5, 2, " kg");
    str_target_kg_spin_->setValue(2.0);
    str_target_n_spin_  = make_spin(0.5, 20000.0, 5.0, 1, " N");
    str_target_n_spin_->setValue(2.0 * StructuralCalcResult::kGravityMs2);
    load_row->addWidget(str_target_kg_spin_);
    load_row->addWidget(str_target_n_spin_);

    auto* b_str_read = new QPushButton("Read Dimensions From Selected Model");
    b_str_read->setStyleSheet("background-color: #2f5d8c; font-weight: bold; padding: 5px;");
    connect(b_str_read, &QPushButton::clicked, this, &MainWindow::on_str_read_from_selected);

    connect(str_creality_preset_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        sync_creality_preset_across_tabs(idx);
    });
    connect(str_use_blend_cb_, &QCheckBox::toggled, this, [this](bool on) {
        sync_blend_enabled_across_tabs(on);
    });
    connect(str_resin_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::on_str_resin_type_changed);
    connect(str_post_cure_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::update_structural_estimate);
    connect(str_load_dur_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::update_structural_estimate);
    connect(str_svc_temp_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &MainWindow::update_structural_estimate);
    connect(str_shape_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::update_structural_estimate);
    connect(str_load_mode_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::update_structural_estimate);
    connect(str_orient_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::update_structural_estimate);
    for (auto* sp : {str_span_spin_, str_width_spin_, str_height_spin_, str_thick_spin_, str_sf_spin_}) {
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &MainWindow::update_structural_estimate);
    }
    connect(str_target_kg_spin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &MainWindow::on_str_load_kg_changed);
    connect(str_target_n_spin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &MainWindow::on_str_load_n_changed);

    str_form->addRow("Creality Resin:", str_creality_preset_combo_);
    str_form->addRow(str_use_blend_cb_);
    str_form->addRow("Generic Type:", str_resin_combo_);
    str_form->addRow("Post-Cure State:", str_post_cure_combo_);
    str_form->addRow("Load Duration:", str_load_dur_combo_);
    str_form->addRow("Service Temp:", str_svc_temp_spin_);
    str_form->addRow("Figure:", str_shape_combo_);
    str_form->addRow("Load Mode:", str_load_mode_combo_);
    str_form->addRow("Print Orient:", str_orient_combo_);
    str_form->addRow("L / W(D) / H:", dims_row);
    str_form->addRow("Wall / SF:", tw_row);
    str_form->addRow("Target Load:", load_row);
    str_form->addRow(b_str_read);

    auto* str_res_box = new QGroupBox("Strength & Load Capacity Breakdown (AVX 1.0)");
    auto* str_res_v = new QVBoxLayout(str_res_box);
    str_status_badge_ = new QLabel("STRUCTURAL CHECK");
    str_status_badge_->setAlignment(Qt::AlignCenter);
    str_status_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
    str_headline_label_ = new QLabel("Adequate Thickness & Load Capacity: --");
    str_headline_label_->setAlignment(Qt::AlignCenter);
    str_headline_label_->setWordWrap(true);
    str_headline_label_->setStyleSheet("background: #232b38; color: #8ec5fc; padding: 7px; border-radius: 4px; font-size: 13px; font-weight: bold;");
    str_detail_label_ = new QLabel();
    str_detail_label_->setWordWrap(true);
    str_detail_label_->setStyleSheet("background: #171d26; color: #cde2f7; padding: 8px; border-radius: 4px;");
    auto* str_act_row = new QHBoxLayout();
    auto* b_str_use_rec = new QPushButton("Use Recommended Thickness");
    b_str_use_rec->setStyleSheet("background-color: #2b7a4b; font-weight: bold; padding: 6px;");
    auto* b_str_hollow = new QPushButton("Send to Hollow Wall");
    b_str_hollow->setStyleSheet("background-color: #3b5998; font-weight: bold; padding: 6px;");
    connect(b_str_use_rec, &QPushButton::clicked, this, &MainWindow::on_str_set_recommended_thickness);
    connect(b_str_hollow,  &QPushButton::clicked, this, &MainWindow::on_str_apply_wall_to_hollow);
    str_act_row->addWidget(b_str_use_rec);
    str_act_row->addWidget(b_str_hollow);
    str_res_v->addWidget(str_status_badge_);
    str_res_v->addWidget(str_headline_label_);
    str_res_v->addWidget(str_detail_label_, 1);
    str_res_v->addLayout(str_act_row);

    lab_str_row->addWidget(str_in_box, 1);
    lab_str_row->addWidget(str_res_box, 1);
    lab_str_scroll->setWidget(lab_str_w);

    // --- ENGINEERING LAB TAB 4: Average Post-Cure Time Engine (AVX 1.0) ---
    auto* lab_cure_scroll = new QScrollArea();
    lab_cure_scroll->setWidgetResizable(true);
    auto* lab_cure_w = new QWidget();
    auto* lab_cure_row = new QHBoxLayout(lab_cure_w);
    lab_cure_row->setSpacing(10);

    auto* cure_in_box = new QGroupBox("Post-Cure Inputs — Material, UV Source & Model");
    auto* cure_form = new QFormLayout(cure_in_box);

    cure_creality_preset_combo_ = new QComboBox();
    cure_creality_preset_combo_->addItems(kCrealityWithGeneric);
    cure_creality_preset_combo_->setCurrentIndex(static_cast<int>(CrealityResinPreset::CrealityStandard));

    cure_use_blend_cb_ = new QCheckBox("Use Active Custom Resin Mix (% Blend)");
    cure_use_blend_cb_->setChecked(false);

    cure_resin_combo_ = new QComboBox();
    cure_resin_combo_->addItems(kGenericResinItems);
    cure_resin_combo_->setEnabled(false);

    cure_pigment_combo_ = new QComboBox();
    cure_pigment_combo_->addItems({
        "Clear / Translucent (Fast, High Yellowing)",
        "Light / White / Skin",
        "Standard Gray / Colored (Baseline)",
        "Dark / Black / Opaque (+28% Cure Time)"
    });
    cure_pigment_combo_->setCurrentIndex(2);

    cure_station_combo_ = new QComboBox();
    cure_station_combo_->addItems({
        "Creality UW-02 / UW-03 (22 mW/cm²)",
        "Standard 405nm Station (14 mW/cm²)",
        "Compact / Budget UV Box (8 mW/cm²)",
        "DIY 405nm LED Lamp (4.5 mW/cm²)",
        "Direct Sunlight (~3.5 mW/cm²)",
        "Custom UV Irradiance"
    });

    cure_uv_mw_spin_ = make_spin(0.5, 150.0, 1.0, 1, " mW/cm²");
    cure_uv_mw_spin_->setValue(22.0);
    auto* cure_uv_row = new QHBoxLayout();
    cure_uv_row->setSpacing(4);
    cure_uv_row->addWidget(cure_station_combo_, 2);
    cure_uv_row->addWidget(cure_uv_mw_spin_, 1);

    cure_method_combo_ = new QComboBox();
    cure_method_combo_->addItems({
        "Dry Air (Rotating Turntable)",
        "Submerged in Water (O2-Free, Faster & Tack-Free)",
        "Heated UV Chamber (45–60 C, Max Crosslink)",
        "Stationary Lamp / Manual Flip (+28% Time)"
    });

    cure_goal_combo_ = new QComboBox();
    cure_goal_combo_->addItems({
        "Balanced Everyday Cure (1.0x)",
        "Max Mechanical Strength (1.35x)",
        "Low-Yellowing / Clear Cosmetic (0.78x)"
    });

    cure_geom_combo_ = new QComboBox();
    cure_geom_combo_->addItems({
        "Auto (From Selected 3D Model)",
        "Solid Part",
        "Hollow (With Drain Holes — Needs Interior UV)",
        "Thin-Walled / Miniature (< 2 mm)",
        "Thick Structural (> 8 mm, Staged Cycles)"
    });

    cure_wall_spin_ = make_spin(0.0, 30.0, 0.5, 1, " mm");
    cure_wall_spin_->setSpecialValueText("Auto (Model)");
    cure_wall_spin_->setValue(0.0);
    cure_wall_spin_->setToolTip("0.0 = Auto-compute characteristic thickness (2*V/A) from selected 3D model");

    cure_temp_spin_ = make_spin(10.0, 65.0, 1.0, 0, " C");
    cure_temp_spin_->setValue(24.0);

    cure_exp_margin_spin_ = new QSpinBox();
    cure_exp_margin_spin_->setRange(-25, 25);
    cure_exp_margin_spin_->setSingleStep(5);
    cure_exp_margin_spin_->setSuffix(" %");
    cure_exp_margin_spin_->setValue(0);
    cure_exp_margin_spin_->setToolTip("Green-state print exposure margin (-% under-exposed needs longer cure)");

    auto* cure_wt_row = new QHBoxLayout();
    cure_wt_row->setSpacing(4);
    cure_wt_row->addWidget(cure_wall_spin_, 1);
    cure_wt_row->addWidget(cure_temp_spin_, 1);
    cure_wt_row->addWidget(cure_exp_margin_spin_, 1);

    auto* b_cure_read = new QPushButton("Auto-Read Selected 3D Model");
    b_cure_read->setStyleSheet("background-color: #2f5d8c; font-weight: bold; padding: 5px;");
    connect(b_cure_read, &QPushButton::clicked, this, &MainWindow::on_cure_read_from_selected);

    connect(cure_creality_preset_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        sync_creality_preset_across_tabs(idx);
    });
    connect(cure_use_blend_cb_, &QCheckBox::toggled, this, [this](bool on) {
        sync_blend_enabled_across_tabs(on);
    });
    connect(cure_resin_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::on_cure_resin_type_changed);
    connect(cure_station_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::on_cure_station_changed);
    for (auto* cb : {cure_pigment_combo_, cure_method_combo_, cure_goal_combo_, cure_geom_combo_}) {
        connect(cb, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &MainWindow::update_post_cure_estimate);
    }
    for (auto* sp : {cure_uv_mw_spin_, cure_wall_spin_, cure_temp_spin_}) {
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &MainWindow::update_post_cure_estimate);
    }
    connect(cure_exp_margin_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &MainWindow::update_post_cure_estimate);

    cure_form->addRow("Creality Resin:", cure_creality_preset_combo_);
    cure_form->addRow(cure_use_blend_cb_);
    cure_form->addRow("Generic Type:", cure_resin_combo_);
    cure_form->addRow("Pigment / Color:", cure_pigment_combo_);
    cure_form->addRow("UV Cure Source:", cure_uv_row);
    cure_form->addRow("Cure Method:", cure_method_combo_);
    cure_form->addRow("Target Goal:", cure_goal_combo_);
    cure_form->addRow("Part Geometry:", cure_geom_combo_);
    cure_form->addRow("Wall / Temp / Exp:", cure_wt_row);
    cure_form->addRow(b_cure_read);

    auto* cure_res_box = new QGroupBox("Average Post-Cure Time Breakdown (AVX 1.0)");
    auto* cure_res_v = new QVBoxLayout(cure_res_box);
    cure_risk_badge_ = new QLabel("POST-CURE WINDOW: OPTIMAL");
    cure_risk_badge_->setAlignment(Qt::AlignCenter);
    cure_risk_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
    cure_headline_label_ = new QLabel("Average Post-Cure Time: --");
    cure_headline_label_->setAlignment(Qt::AlignCenter);
    cure_headline_label_->setWordWrap(true);
    cure_headline_label_->setStyleSheet("background: #232b38; color: #8ec5fc; padding: 7px; border-radius: 4px; font-size: 13px; font-weight: bold;");
    cure_detail_label_ = new QLabel();
    cure_detail_label_->setWordWrap(true);
    cure_detail_label_->setStyleSheet("background: #171d26; color: #cde2f7; padding: 8px; border-radius: 4px;");
    cure_res_v->addWidget(cure_risk_badge_);
    cure_res_v->addWidget(cure_headline_label_);
    cure_res_v->addWidget(cure_detail_label_, 1);

    lab_cure_row->addWidget(cure_in_box, 1);
    lab_cure_row->addWidget(cure_res_box, 1);
    lab_cure_scroll->setWidget(lab_cure_w);

    eng_lab_tabs_->addTab(lab_anti_scroll, "Anti-Snap");
    eng_lab_tabs_->addTab(lab_exp_scroll,  "Exposure Time");
    eng_lab_tabs_->addTab(lab_str_scroll,  "Strength");
    eng_lab_tabs_->addTab(lab_cure_scroll, "Post-Cure");

    // --- ENGINEERING LAB TAB 5: 3D UV Light Source Simulator (AVX 1.0 Raycast + Viewport Overlay) ---
    auto* lab_uv_scroll = new QScrollArea();
    lab_uv_scroll->setWidgetResizable(true);
    auto* lab_uv_w = new QWidget();
    auto* lab_uv_row = new QHBoxLayout(lab_uv_w);
    lab_uv_row->setSpacing(10);

    auto* uv_in_box = new QGroupBox("3D UV 405nm Light Source (X, Y, Z) & Chamber Specs");
    auto* uv_form = new QFormLayout(uv_in_box);

    uv_overlay_cb_ = new QCheckBox("Show 3D UV Light Source & Heatmap on Model");
    uv_overlay_cb_->setChecked(false);
    uv_overlay_cb_->setStyleSheet("font-weight: bold; color: #c4a6ff;");

    uv_pos_x_spin_ = make_spin(-300.0, 300.0, 5.0, 1, " mm"); uv_pos_x_spin_->setValue(0.0);
    uv_pos_y_spin_ = make_spin(-300.0, 300.0, 5.0, 1, " mm"); uv_pos_y_spin_->setValue(-65.0);
    uv_pos_z_spin_ = make_spin(5.0, 350.0, 5.0, 1, " mm");    uv_pos_z_spin_->setValue(95.0);
    auto* uv_xyz_row = new QHBoxLayout();
    uv_xyz_row->setSpacing(4);
    uv_xyz_row->addWidget(uv_pos_x_spin_, 1);
    uv_xyz_row->addWidget(uv_pos_y_spin_, 1);
    uv_xyz_row->addWidget(uv_pos_z_spin_, 1);

    auto* uv_preset_row = new QHBoxLayout();
    uv_preset_row->setSpacing(3);
    auto add_uv_pos_btn = [&](const char* lbl, double x, double y, double z) {
        auto* b = new QPushButton(lbl);
        b->setStyleSheet("padding: 2px 5px; font-size: 10px;");
        connect(b, &QPushButton::clicked, this, [this, x, y, z]() {
            uv_pos_x_spin_->blockSignals(true); uv_pos_x_spin_->setValue(x); uv_pos_x_spin_->blockSignals(false);
            uv_pos_y_spin_->blockSignals(true); uv_pos_y_spin_->setValue(y); uv_pos_y_spin_->blockSignals(false);
            uv_pos_z_spin_->blockSignals(true); uv_pos_z_spin_->setValue(z); uv_pos_z_spin_->blockSignals(false);
            if (uv_overlay_cb_ && !uv_overlay_cb_->isChecked()) uv_overlay_cb_->setChecked(true);
            else update_uv_light_simulation();
        });
        uv_preset_row->addWidget(b);
    };
    add_uv_pos_btn("Top (0,0,120)", 0.0, 0.0, 120.0);
    add_uv_pos_btn("Front 45°", 0.0, -75.0, 85.0);
    add_uv_pos_btn("Side Close", 55.0, 0.0, 45.0);
    add_uv_pos_btn("Box Corner", 65.0, -65.0, 95.0);

    uv_watts_spin_ = make_spin(0.5, 60.0, 0.5, 1, " W"); uv_watts_spin_->setValue(6.0);
    uv_watts_spin_->setToolTip("405nm UV optical output power (typical 20W DIY LED lamp ≈ 5–8W optical)");
    uv_beam_deg_spin_ = make_spin(15.0, 120.0, 5.0, 0, " deg"); uv_beam_deg_spin_->setValue(55.0);
    uv_foil_pct_spin_ = new QSpinBox();
    uv_foil_pct_spin_->setRange(0, 60);
    uv_foil_pct_spin_->setSingleStep(5);
    uv_foil_pct_spin_->setSuffix(" %");
    uv_foil_pct_spin_->setValue(15);
    uv_foil_pct_spin_->setToolTip("Reflective aluminum foil / mirror chamber ambient bounce");
    auto* uv_lamp_row = new QHBoxLayout();
    uv_lamp_row->setSpacing(4);
    uv_lamp_row->addWidget(uv_watts_spin_, 1);
    uv_lamp_row->addWidget(uv_beam_deg_spin_, 1);
    uv_lamp_row->addWidget(uv_foil_pct_spin_, 1);

    uv_turntable_cb_ = new QCheckBox("360° Turntable Rotation Avg");
    uv_turntable_cb_->setChecked(false);
    uv_shadows_cb_ = new QCheckBox("AVX Self-Shadow Raycast");
    uv_shadows_cb_->setChecked(true);
    auto* uv_opt_row = new QHBoxLayout();
    uv_opt_row->addWidget(uv_turntable_cb_);
    uv_opt_row->addWidget(uv_shadows_cb_);

    uv_live_diy_sync_cb_ = new QCheckBox("Auto-Link with Post-Cure 'DIY 405nm LED Lamp' Mode");
    uv_live_diy_sync_cb_->setChecked(true);

    connect(uv_overlay_cb_, &QCheckBox::toggled, this, [this](bool on) {
        if (on) update_uv_light_simulation();
        else if (viewport_) viewport_->set_uv_sim_visible(false);
    });
    for (auto* sp : {uv_pos_x_spin_, uv_pos_y_spin_, uv_pos_z_spin_, uv_watts_spin_, uv_beam_deg_spin_}) {
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &MainWindow::update_uv_light_simulation);
    }
    connect(uv_foil_pct_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &MainWindow::update_uv_light_simulation);
    connect(uv_turntable_cb_, &QCheckBox::toggled, this, &MainWindow::update_uv_light_simulation);
    connect(uv_shadows_cb_,   &QCheckBox::toggled, this, &MainWindow::update_uv_light_simulation);
    connect(uv_live_diy_sync_cb_, &QCheckBox::toggled, this, &MainWindow::update_uv_light_simulation);

    uv_form->addRow(uv_overlay_cb_);
    uv_form->addRow("UV Pos (X/Y/Z):", uv_xyz_row);
    uv_form->addRow("Quick Pos:", uv_preset_row);
    uv_form->addRow("Power / Beam / Foil:", uv_lamp_row);
    uv_form->addRow(uv_opt_row);
    uv_form->addRow(uv_live_diy_sync_cb_);

    auto* uv_res_box = new QGroupBox("3D UV Irradiance & Shadow Simulation (AVX 1.0)");
    auto* uv_res_v = new QVBoxLayout(uv_res_box);
    uv_status_badge_ = new QLabel("UV SIMULATOR READY");
    uv_status_badge_->setAlignment(Qt::AlignCenter);
    uv_status_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #2c2452; color: #dcd0ff; font-weight: bold;");
    uv_headline_label_ = new QLabel("Effective DIY UV: -- mW/cm²  |  Shadowed Area: --%");
    uv_headline_label_->setAlignment(Qt::AlignCenter);
    uv_headline_label_->setWordWrap(true);
    uv_headline_label_->setStyleSheet("background: #232b38; color: #8ec5fc; padding: 7px; border-radius: 4px; font-size: 13px; font-weight: bold;");
    uv_detail_label_ = new QLabel();
    uv_detail_label_->setWordWrap(true);
    uv_detail_label_->setStyleSheet("background: #171d26; color: #cde2f7; padding: 8px; border-radius: 4px;");

    auto* uv_act_row = new QHBoxLayout();
    auto* b_uv_diy = new QPushButton("Sync to Post-Cure (DIY UV Lamp)");
    b_uv_diy->setStyleSheet("background-color: #5b3ca6; font-weight: bold; padding: 6px;");
    auto* b_uv_exp = new QPushButton("Push UV mW/cm² to Exposure Time");
    b_uv_exp->setStyleSheet("background-color: #2f5d8c; font-weight: bold; padding: 6px;");
    connect(b_uv_diy, &QPushButton::clicked, this, &MainWindow::on_uv_sync_to_post_cure_diy);
    connect(b_uv_exp, &QPushButton::clicked, this, &MainWindow::on_uv_push_to_exposure);
    uv_act_row->addWidget(b_uv_diy, 1);
    uv_act_row->addWidget(b_uv_exp, 1);

    uv_res_v->addWidget(uv_status_badge_);
    uv_res_v->addWidget(uv_headline_label_);
    uv_res_v->addWidget(uv_detail_label_, 1);
    uv_res_v->addLayout(uv_act_row);

    lab_uv_row->addWidget(uv_in_box, 1);
    lab_uv_row->addWidget(uv_res_box, 1);
    lab_uv_scroll->setWidget(lab_uv_w);

    eng_lab_tabs_->addTab(lab_uv_scroll, "UV Simulator");

    // Automatically show 3D UV overlay when the user switches onto the UV Simulator tab!
    connect(eng_lab_tabs_, &QTabWidget::currentChanged, this, [this](int idx) {
        if (idx == 4 && uv_overlay_cb_) {
            if (!uv_overlay_cb_->isChecked()) {
                uv_overlay_cb_->setChecked(true);
            } else {
                update_uv_light_simulation();
            }
        }
    });

    eng_lab_dock_->setWidget(eng_lab_tabs_);
    eng_lab_dock_->setMinimumHeight(230);
    connect(eng_lab_dock_, &QDockWidget::visibilityChanged, this, [this](bool vis) {
        if (act_eng_lab_) {
            act_eng_lab_->blockSignals(true);
            act_eng_lab_->setChecked(vis);
            act_eng_lab_->blockSignals(false);
        }
    });
    addDockWidget(Qt::BottomDockWidgetArea, eng_lab_dock_);
    resizeDocks({eng_lab_dock_}, {275}, Qt::Vertical);
}

void MainWindow::setup_status_bar() {
    status_tris_label_ = new QLabel("Tris: 0");
    status_ram_label_ = new QLabel("RAM: 0 MiB");
    const IsaLevel active_isa = active_isa_level();
    QString isa_text = QString::fromUtf8(isa_level_name(active_isa));
    if (GpuComputeEngine::instance().init()) {
        const GpuDeviceInfo gi = GpuComputeEngine::instance().device_info();
        isa_text += QString(" + VK (%1)").arg(QString::fromStdString(gi.name));
    }
    status_avx_label_ = new QLabel(isa_text);
    status_avx_label_->setStyleSheet(active_isa != IsaLevel::Scalar
        ? "color: #62d989; font-weight: bold; padding: 0 8px;"
        : "color: #e6a23c; padding: 0 8px;");

    statusBar()->addPermanentWidget(status_tris_label_);
    statusBar()->addPermanentWidget(status_ram_label_);
    statusBar()->addPermanentWidget(status_avx_label_);
    statusBar()->showMessage(QString("Ready — Native Wayland / OpenGL 3.3 Core / %1").arg(isa_text));
}

void MainWindow::populate_starter_scene() {
    Mesh base = make_box(40.0f, 40.0f, 18.0f, 2, 2, 2);
    scene_.add_object("Base Block", std::move(base), false);

    Mesh cyl = make_cylinder(10.0f, 30.0f, 36);
    uint64_t cid = scene_.add_object("Center Bore", std::move(cyl), false);
    if (auto* c = scene_.find(cid)) {
        c->position = {0.0f, 0.0f, -2.0f};
    }
    // Select Base Block as A, Center Bore as B so user can immediately test CSG Subtract or edit!
    if (scene_.objects().size() >= 2) {
        scene_.set_selected(scene_.objects()[0].id);
        scene_.set_secondary(scene_.objects()[1].id);
    }
}

void MainWindow::update_window_title() {
    if (current_file_path_.isEmpty()) {
        setWindowTitle("SandyR6 v0.7 — AVX 3D STL/OBJ Modeler, Sculptor, Supports v3, Resin Lab & Halot R6 Slicer");
    } else {
        QString fname = QFileInfo(current_file_path_).fileName();
        setWindowTitle(QString("%1%2 — SandyR6 v0.7")
                           .arg(fname)
                           .arg(scene_dirty_ ? "*" : ""));
    }
}

void MainWindow::open_stl_path(const QString& path) {
    Mesh imported;
    StlIoResult res = load_stl_file(path.toStdString(), imported, true);
    if (!res.ok) {
        QMessageBox::warning(this, "STL Import Failed", QString::fromStdString(res.error));
        return;
    }
    bool was_empty = scene_.objects().empty();
    QString name = QFileInfo(path).completeBaseName();
    scene_.add_object(name.toStdString(), std::move(imported), true);
    if (was_empty || current_file_path_.isEmpty()) {
        current_file_path_ = path;
        current_stl_format_ = res.detected_format;
        scene_dirty_ = false;
        update_window_title();
    }
    refresh_all_ui();
    viewport_->frame_selected();
    statusBar()->showMessage(
        QString("Opened '%1' (%2 STL, %3 tris, %4 welded verts)")
            .arg(name)
            .arg(res.detected_format == StlFormat::Binary ? "Binary" : "ASCII")
            .arg(res.raw_triangles)
            .arg(res.welded_vertices),
        6000);
}

void MainWindow::open_obj_path(const QString& path, const ObjImportOptions& opts, bool clear_scene) {
    std::vector<ObjComponent> comps;
    ObjIoResult res = load_obj_file(path.toStdString(), comps, opts);
    if (!res.ok) {
        QMessageBox::warning(this, "OBJ Import Failed", QString::fromStdString(res.error));
        return;
    }
    bool was_empty = scene_.objects().empty();
    if (clear_scene) {
        scene_.clear_all(false);
    } else {
        scene_.push_undo_state("Import OBJ " + QFileInfo(path).fileName().toStdString());
    }
    QString base = QFileInfo(path).completeBaseName();
    for (auto& c : comps) {
        std::string obj_name = c.name.empty() ? base.toStdString() : c.name;
        scene_.add_object(obj_name, std::move(c.mesh), false);
    }
    if (clear_scene || was_empty || current_file_path_.isEmpty()) {
        current_file_path_ = path;
        current_obj_y_up_ = opts.convert_y_up_to_z_up;
        scene_dirty_ = false;
        update_window_title();
    }
    refresh_all_ui();
    viewport_->frame_all();
    statusBar()->showMessage(
        QString("Opened Blender OBJ '%1' (%2 component%3, %4 tris)")
            .arg(base)
            .arg(res.component_count)
            .arg(res.component_count == 1 ? "" : "s")
            .arg(res.output_triangles),
        6000);
}

void MainWindow::open_project_path(const QString& path) {
    ProjectSettings ps;
    ProjectIoResult res = load_sr6_project(path.toStdString(), scene_, ps);
    if (!res.ok) {
        QMessageBox::warning(this, "Open Project Failed", QString::fromStdString(res.message));
        return;
    }
    last_dir_ = QFileInfo(path).absolutePath();
    current_file_path_ = path;
    scene_dirty_ = false;
    apply_project_settings_to_ui(ps);
    update_window_title();
    refresh_all_ui();
    viewport_->frame_all();
    statusBar()->showMessage(QString::fromStdString(res.message), 6000);
}

void MainWindow::open_model_path(const QString& path, bool clear_scene) {
    if (path.endsWith(".sr6", Qt::CaseInsensitive)) {
        open_project_path(path);
    } else if (path.endsWith(".obj", Qt::CaseInsensitive)) {
        open_obj_path(path, ObjImportOptions{}, clear_scene);
    } else {
        if (clear_scene) scene_.clear_all(false);
        open_stl_path(path);
    }
}

void MainWindow::on_new_scene() {
    scene_.clear_all(true);
    current_file_path_.clear();
    scene_dirty_ = false;
    update_window_title();
    refresh_all_ui();
    viewport_->frame_all();
    statusBar()->showMessage("Cleared scene.", 3000);
}

ProjectSettings MainWindow::capture_project_settings() const {
    ProjectSettings ps;
    ps.slice = read_slicer_settings();
    ps.supports = read_support_settings();

    if (sup_creality_preset_combo_) ps.resin_shared.creality_preset = sup_creality_preset_combo_->currentIndex();
    if (sup_blend_enable_cb_)       ps.resin_shared.use_blend       = sup_blend_enable_cb_->isChecked();
    if (sup_blend1_combo_)          ps.resin_shared.blend_presets[0] = sup_blend1_combo_->currentIndex();
    if (sup_blend1_pct_)            ps.resin_shared.blend_pcts[0]    = sup_blend1_pct_->value();
    if (sup_blend2_combo_)          ps.resin_shared.blend_presets[1] = sup_blend2_combo_->currentIndex();
    if (sup_blend2_pct_)            ps.resin_shared.blend_pcts[1]    = sup_blend2_pct_->value();
    if (sup_blend3_combo_)          ps.resin_shared.blend_presets[2] = sup_blend3_combo_->currentIndex();
    if (sup_blend3_pct_)            ps.resin_shared.blend_pcts[2]    = sup_blend3_pct_->value();
    if (sup_resin_type_combo_)      ps.resin_shared.resin_type       = sup_resin_type_combo_->currentIndex();
    if (sup_pigment_combo_)         ps.resin_shared.pigment          = sup_pigment_combo_->currentIndex();
    if (sup_room_temp_spin_)        ps.resin_shared.room_temp_c      = static_cast<float>(sup_room_temp_spin_->value());
    if (sup_humidity_spin_)         ps.resin_shared.humidity_pct     = sup_humidity_spin_->value();
    if (sup_vat_film_combo_)        ps.resin_shared.vat_film         = sup_vat_film_combo_->currentIndex();
    if (sup_fep_age_spin_)          ps.resin_shared.fep_age_prints   = sup_fep_age_spin_->value();
    if (sup_cavity_combo_)          ps.resin_shared.cavity_type      = sup_cavity_combo_->currentIndex();
    if (sup_tilt_spin_)             ps.resin_shared.tilt_deg         = sup_tilt_spin_->value();
    if (sup_exp_margin_spin_)       ps.resin_shared.exp_margin_pct   = sup_exp_margin_spin_->value();

    if (est_density_spin_)          ps.exposure.density_g_ml         = static_cast<float>(est_density_spin_->value());
    if (est_price_spin_)            ps.exposure.price_per_liter      = static_cast<float>(est_price_spin_->value());
    if (est_bottle_ml_spin_)        ps.exposure.bottle_ml            = static_cast<float>(est_bottle_ml_spin_->value());
    if (est_wash_loss_spin_)        ps.exposure.wash_loss_pct        = static_cast<float>(est_wash_loss_spin_->value());
    if (est_creality_preset_combo_) ps.exposure.creality_preset      = est_creality_preset_combo_->currentIndex();
    if (est_use_blend_cb_)          ps.exposure.use_blend            = est_use_blend_cb_->isChecked();
    if (est_resin_type_combo_)      ps.exposure.resin_type           = est_resin_type_combo_->currentIndex();
    if (est_pigment_combo_)         ps.exposure.pigment              = est_pigment_combo_->currentIndex();
    if (est_temp_spin_)             ps.exposure.temp_c               = static_cast<float>(est_temp_spin_->value());
    if (est_uv_mw_spin_)            ps.exposure.uv_mw_cm2            = static_cast<float>(est_uv_mw_spin_->value());
    if (est_lcd_age_spin_)          ps.exposure.lcd_age_hours        = est_lcd_age_spin_->value();

    if (str_creality_preset_combo_) ps.structural.creality_preset    = str_creality_preset_combo_->currentIndex();
    if (str_use_blend_cb_)          ps.structural.use_blend          = str_use_blend_cb_->isChecked();
    if (str_resin_combo_)           ps.structural.resin_type         = str_resin_combo_->currentIndex();
    if (str_post_cure_combo_)       ps.structural.post_cure          = str_post_cure_combo_->currentIndex();
    if (str_load_dur_combo_)        ps.structural.load_duration      = str_load_dur_combo_->currentIndex();
    if (str_svc_temp_spin_)         ps.structural.service_temp_c     = str_svc_temp_spin_->value();
    if (str_shape_combo_)           ps.structural.shape              = str_shape_combo_->currentIndex();
    if (str_load_mode_combo_)       ps.structural.load_mode          = str_load_mode_combo_->currentIndex();
    if (str_orient_combo_)          ps.structural.orientation        = str_orient_combo_->currentIndex();
    if (str_span_spin_)             ps.structural.span_mm            = static_cast<float>(str_span_spin_->value());
    if (str_width_spin_)            ps.structural.width_mm           = static_cast<float>(str_width_spin_->value());
    if (str_height_spin_)           ps.structural.height_mm          = static_cast<float>(str_height_spin_->value());
    if (str_thick_spin_)            ps.structural.thickness_mm       = static_cast<float>(str_thick_spin_->value());
    if (str_target_kg_spin_)        ps.structural.target_load_kg     = static_cast<float>(str_target_kg_spin_->value());
    if (str_sf_spin_)               ps.structural.safety_factor      = static_cast<float>(str_sf_spin_->value());

    if (cure_creality_preset_combo_) ps.post_cure.creality_preset    = cure_creality_preset_combo_->currentIndex();
    if (cure_use_blend_cb_)         ps.post_cure.use_blend           = cure_use_blend_cb_->isChecked();
    if (cure_resin_combo_)          ps.post_cure.resin_type          = cure_resin_combo_->currentIndex();
    if (cure_pigment_combo_)        ps.post_cure.pigment             = cure_pigment_combo_->currentIndex();
    if (cure_station_combo_)        ps.post_cure.uv_station          = cure_station_combo_->currentIndex();
    if (cure_uv_mw_spin_)           ps.post_cure.custom_uv_mw        = static_cast<float>(cure_uv_mw_spin_->value());
    if (cure_method_combo_)         ps.post_cure.cure_method         = cure_method_combo_->currentIndex();
    if (cure_goal_combo_)           ps.post_cure.target_goal         = cure_goal_combo_->currentIndex();
    if (cure_geom_combo_)           ps.post_cure.part_geometry       = cure_geom_combo_->currentIndex();
    if (cure_wall_spin_)            ps.post_cure.wall_thickness_mm   = static_cast<float>(cure_wall_spin_->value());
    if (cure_temp_spin_)            ps.post_cure.chamber_temp_c      = static_cast<float>(cure_temp_spin_->value());
    if (cure_exp_margin_spin_)      ps.post_cure.exp_margin_pct      = cure_exp_margin_spin_->value();

    if (uv_overlay_cb_)             ps.uv_sim.show_overlay           = uv_overlay_cb_->isChecked();
    if (uv_pos_x_spin_)             ps.uv_sim.lamp_pos_x             = static_cast<float>(uv_pos_x_spin_->value());
    if (uv_pos_y_spin_)             ps.uv_sim.lamp_pos_y             = static_cast<float>(uv_pos_y_spin_->value());
    if (uv_pos_z_spin_)             ps.uv_sim.lamp_pos_z             = static_cast<float>(uv_pos_z_spin_->value());
    if (uv_watts_spin_)             ps.uv_sim.lamp_optical_watts     = static_cast<float>(uv_watts_spin_->value());
    if (uv_beam_deg_spin_)          ps.uv_sim.beam_half_angle_deg    = static_cast<float>(uv_beam_deg_spin_->value());
    if (uv_foil_pct_spin_)          ps.uv_sim.foil_bounce_pct        = uv_foil_pct_spin_->value();
    if (uv_turntable_cb_)           ps.uv_sim.turntable_360          = uv_turntable_cb_->isChecked();
    if (uv_shadows_cb_)             ps.uv_sim.enable_self_shadows    = uv_shadows_cb_->isChecked();
    if (uv_live_diy_sync_cb_)       ps.uv_sim.live_diy_sync          = uv_live_diy_sync_cb_->isChecked();
    return ps;
}

void MainWindow::apply_project_settings_to_ui(const ProjectSettings& ps) {
    auto set_combo = [](QComboBox* cb, int idx) {
        if (!cb) return;
        QSignalBlocker b(cb);
        if (idx >= 0 && idx < cb->count()) cb->setCurrentIndex(idx);
    };
    auto set_dspin = [](QDoubleSpinBox* sp, double v) {
        if (!sp) return;
        QSignalBlocker b(sp);
        sp->setValue(v);
    };
    auto set_spin = [](QSpinBox* sp, int v) {
        if (!sp) return;
        QSignalBlocker b(sp);
        sp->setValue(v);
    };
    auto set_cb = [](QCheckBox* cb, bool v) {
        if (!cb) return;
        QSignalBlocker b(cb);
        cb->setChecked(v);
    };

    // 1. Slicer settings
    set_dspin(slice_lh_spin_, ps.slice.layer_height_mm);
    set_spin(slice_bot_layers_spin_, static_cast<int>(ps.slice.bottom_layer_count));
    set_dspin(slice_bot_exp_spin_, ps.slice.bottom_exposure_s);
    set_dspin(slice_exp_spin_, ps.slice.normal_exposure_s);
    set_dspin(slice_loff_spin_, ps.slice.light_off_delay_s);
    set_dspin(slice_bot_lift_h_spin_, ps.slice.bottom_lift_height_mm);
    set_dspin(slice_lift_h_spin_, ps.slice.lift_height_mm);
    set_dspin(slice_bot_lift_spd_spin_, ps.slice.bottom_lift_speed_mm_m);
    set_dspin(slice_lift_spd_spin_, ps.slice.lift_speed_mm_m);
    set_dspin(slice_retract_spd_spin_, ps.slice.retract_speed_mm_m);
    set_combo(slice_aa_combo_, ps.slice.anti_aliasing >= 4 ? 2 : (ps.slice.anti_aliasing >= 2 ? 1 : 0));
    set_cb(slice_auto_center_cb_, ps.slice.auto_center_xy);
    set_cb(slice_auto_drop_cb_, ps.slice.auto_drop_z);

    // 2. Supports settings
    apply_support_settings_to_ui(ps.supports);

    // 3. Shared resin / anti-snap settings
    set_combo(sup_creality_preset_combo_, ps.resin_shared.creality_preset);
    set_cb(sup_blend_enable_cb_, ps.resin_shared.use_blend);
    if (sup_blend_container_) sup_blend_container_->setVisible(ps.resin_shared.use_blend);
    set_combo(sup_blend1_combo_, ps.resin_shared.blend_presets[0]);
    set_spin(sup_blend1_pct_, ps.resin_shared.blend_pcts[0]);
    set_combo(sup_blend2_combo_, ps.resin_shared.blend_presets[1]);
    set_spin(sup_blend2_pct_, ps.resin_shared.blend_pcts[1]);
    set_combo(sup_blend3_combo_, ps.resin_shared.blend_presets[2]);
    set_spin(sup_blend3_pct_, ps.resin_shared.blend_pcts[2]);
    set_combo(sup_resin_type_combo_, ps.resin_shared.resin_type);
    set_combo(sup_pigment_combo_, ps.resin_shared.pigment);
    set_dspin(sup_room_temp_spin_, ps.resin_shared.room_temp_c);
    set_spin(sup_humidity_spin_, ps.resin_shared.humidity_pct);
    set_combo(sup_vat_film_combo_, ps.resin_shared.vat_film);
    set_spin(sup_fep_age_spin_, ps.resin_shared.fep_age_prints);
    set_combo(sup_cavity_combo_, ps.resin_shared.cavity_type);
    set_spin(sup_tilt_spin_, ps.resin_shared.tilt_deg);
    set_spin(sup_exp_margin_spin_, ps.resin_shared.exp_margin_pct);

    // 4. Exposure & cost settings
    set_dspin(est_density_spin_, ps.exposure.density_g_ml);
    set_dspin(est_price_spin_, ps.exposure.price_per_liter);
    set_dspin(est_bottle_ml_spin_, ps.exposure.bottle_ml);
    set_dspin(est_wash_loss_spin_, ps.exposure.wash_loss_pct);
    set_combo(est_creality_preset_combo_, ps.exposure.creality_preset);
    set_cb(est_use_blend_cb_, ps.exposure.use_blend);
    set_combo(est_resin_type_combo_, ps.exposure.resin_type);
    set_combo(est_pigment_combo_, ps.exposure.pigment);
    set_dspin(est_temp_spin_, ps.exposure.temp_c);
    set_dspin(est_uv_mw_spin_, ps.exposure.uv_mw_cm2);
    set_spin(est_lcd_age_spin_, ps.exposure.lcd_age_hours);

    // 5. Structural strength settings
    set_combo(str_creality_preset_combo_, ps.structural.creality_preset);
    set_cb(str_use_blend_cb_, ps.structural.use_blend);
    set_combo(str_resin_combo_, ps.structural.resin_type);
    set_combo(str_post_cure_combo_, ps.structural.post_cure);
    set_combo(str_load_dur_combo_, ps.structural.load_duration);
    set_spin(str_svc_temp_spin_, ps.structural.service_temp_c);
    set_combo(str_shape_combo_, ps.structural.shape);
    set_combo(str_load_mode_combo_, ps.structural.load_mode);
    set_combo(str_orient_combo_, ps.structural.orientation);
    set_dspin(str_span_spin_, ps.structural.span_mm);
    set_dspin(str_width_spin_, ps.structural.width_mm);
    set_dspin(str_height_spin_, ps.structural.height_mm);
    set_dspin(str_thick_spin_, ps.structural.thickness_mm);
    set_dspin(str_target_kg_spin_, ps.structural.target_load_kg);
    set_dspin(str_target_n_spin_, ps.structural.target_load_kg * StructuralCalcResult::kGravityMs2);
    set_dspin(str_sf_spin_, ps.structural.safety_factor);

    // 6. Post-cure settings
    set_combo(cure_creality_preset_combo_, ps.post_cure.creality_preset);
    set_cb(cure_use_blend_cb_, ps.post_cure.use_blend);
    set_combo(cure_resin_combo_, ps.post_cure.resin_type);
    set_combo(cure_pigment_combo_, ps.post_cure.pigment);
    set_combo(cure_station_combo_, ps.post_cure.uv_station);
    set_dspin(cure_uv_mw_spin_, ps.post_cure.custom_uv_mw);
    set_combo(cure_method_combo_, ps.post_cure.cure_method);
    set_combo(cure_goal_combo_, ps.post_cure.target_goal);
    set_combo(cure_geom_combo_, ps.post_cure.part_geometry);
    set_dspin(cure_wall_spin_, ps.post_cure.wall_thickness_mm);
    set_dspin(cure_temp_spin_, ps.post_cure.chamber_temp_c);
    set_spin(cure_exp_margin_spin_, ps.post_cure.exp_margin_pct);

    // 7. 3D UV Light Simulator settings
    set_cb(uv_overlay_cb_, ps.uv_sim.show_overlay);
    set_dspin(uv_pos_x_spin_, ps.uv_sim.lamp_pos_x);
    set_dspin(uv_pos_y_spin_, ps.uv_sim.lamp_pos_y);
    set_dspin(uv_pos_z_spin_, ps.uv_sim.lamp_pos_z);
    set_dspin(uv_watts_spin_, ps.uv_sim.lamp_optical_watts);
    set_dspin(uv_beam_deg_spin_, ps.uv_sim.beam_half_angle_deg);
    set_spin(uv_foil_pct_spin_, ps.uv_sim.foil_bounce_pct);
    set_cb(uv_turntable_cb_, ps.uv_sim.turntable_360);
    set_cb(uv_shadows_cb_, ps.uv_sim.enable_self_shadows);
    set_cb(uv_live_diy_sync_cb_, ps.uv_sim.live_diy_sync);

    update_print_estimate();
    update_exposure_estimate();
    update_support_thickness_estimate();
    update_structural_estimate();
    update_post_cure_estimate();
    update_uv_light_simulation();
}

bool MainWindow::save_project_to_path(const QString& path) {
    QString out_path = path;
    if (!out_path.endsWith(".sr6", Qt::CaseInsensitive)) out_path += ".sr6";
    ProjectSettings ps = capture_project_settings();
    ProjectIoResult res = save_sr6_project(out_path.toStdString(), scene_, ps);
    if (!res.ok) {
        QMessageBox::warning(this, "Save Project Failed", QString::fromStdString(res.message));
        return false;
    }
    last_dir_ = QFileInfo(out_path).absolutePath();
    current_file_path_ = out_path;
    scene_dirty_ = false;
    update_window_title();
    statusBar()->showMessage(QString::fromStdString(res.message), 6000);
    return true;
}

void MainWindow::on_open_project() {
    QString path = QFileDialog::getOpenFileName(
        this, "Open SandyR6 Project (.sr6)", last_dir_,
        "SandyR6 Projects (*.sr6 *.SR6);;All Files (*)");
    if (path.isEmpty()) return;
    open_project_path(path);
}

void MainWindow::on_save_project() {
    if (!current_file_path_.isEmpty() && current_file_path_.endsWith(".sr6", Qt::CaseInsensitive)) {
        save_project_to_path(current_file_path_);
    } else {
        on_save_project_as();
    }
}

void MainWindow::on_save_project_as() {
    QString suggested = current_file_path_;
    if (suggested.isEmpty() || !suggested.endsWith(".sr6", Qt::CaseInsensitive)) {
        QString base = "sandyr6_project";
        if (const SceneObject* sel = scene_.selected()) {
            base = QString::fromStdString(sel->name).replace(' ', '_');
        }
        suggested = last_dir_.isEmpty() ? (base + ".sr6") : (last_dir_ + "/" + base + ".sr6");
    }
    QString path = QFileDialog::getSaveFileName(
        this, "Save SandyR6 Project (.sr6)", suggested,
        "SandyR6 Project (*.sr6)");
    if (path.isEmpty()) return;
    save_project_to_path(path);
}

bool MainWindow::save_scene_to_path(const QString& path, StlFormat stl_fmt, bool obj_y_up, bool selected_only,
                                    bool include_attached_supports) {
    if (!selected_only && path.endsWith(".sr6", Qt::CaseInsensitive)) {
        return save_project_to_path(path);
    }
    std::vector<std::string> names;
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;

    auto objs = collect_scene_export_objects(scene_, selected_only, include_attached_supports);
    for (const SceneObject* o : objs) {
        if (o && !o->mesh.empty()) {
            names.push_back(o->name);
            meshes.push_back(&o->mesh);
            mats.push_back(o->world_matrix());
        }
    }

    if (meshes.empty()) {
        QMessageBox::information(this, "Save Model",
            selected_only ? "Select one or more objects to save." : "No visible objects to save.");
        return false;
    }

    last_dir_ = QFileInfo(path).absolutePath();
    if (path.endsWith(".obj", Qt::CaseInsensitive)) {
        ObjIoResult r = save_obj_file(path.toStdString(), names, meshes, mats, obj_y_up);
        if (!r.ok) {
            QMessageBox::warning(this, "Save OBJ Failed", QString::fromStdString(r.error));
            return false;
        }
        if (!selected_only) {
            current_file_path_ = path;
            current_obj_y_up_ = obj_y_up;
            scene_dirty_ = false;
            update_window_title();
        }
        statusBar()->showMessage(
            QString("Saved Wavefront OBJ (%1 component%2, %3 tris) -> %4")
                .arg(r.component_count)
                .arg(r.component_count == 1 ? "" : "s")
                .arg(r.output_triangles)
                .arg(path),
            6000);
        return true;
    }

    // Save as STL (Binary or ASCII)
    StlIoResult sr;
    QString solid_name = QFileInfo(path).completeBaseName();
    if (meshes.size() == 1) {
        sr = save_stl_file(path.toStdString(), *meshes[0], stl_fmt, &mats[0], names[0]);
    } else {
        Mesh merged;
        OpResult mr = merge_meshes(meshes, mats, merged);
        if (!mr.ok) {
            QMessageBox::warning(this, "Save STL Failed", QString::fromStdString(mr.message));
            return false;
        }
        sr = save_stl_file(path.toStdString(), merged, stl_fmt, nullptr, solid_name.toStdString());
    }

    if (!sr.ok) {
        QMessageBox::warning(this, "Save STL Failed", QString::fromStdString(sr.error));
        return false;
    }
    if (!selected_only) {
        current_file_path_ = path;
        current_stl_format_ = stl_fmt;
        scene_dirty_ = false;
        update_window_title();
    }
    statusBar()->showMessage(
        QString("Saved %1 STL (%2 tris) -> %3")
            .arg(stl_fmt == StlFormat::Binary ? "Binary" : "ASCII")
            .arg(sr.raw_triangles)
            .arg(path),
        6000);
    return true;
}

bool MainWindow::prompt_save_dialog(bool selected_only, int include_supports_override) {
    bool include_attached_supports = (include_supports_override > 0);
    if (selected_only) {
        if (scene_.selected_objects().empty()) {
            QMessageBox::information(this, "Save Selected", "Select one or more objects or a group to save.");
            return false;
        }
        if (include_supports_override < 0) {
            std::size_t attached = count_selection_attached_supports(scene_);
            if (attached > 0) {
                QMessageBox box(this);
                box.setWindowTitle("Include Attached Supports?");
                box.setText(QString("Your selection has %1 attached [Supports] mesh%2.")
                                .arg(attached)
                                .arg(attached == 1 ? "" : "es"));
                box.setInformativeText("Would you like to include the attached support geometry in the exported .stl / .obj?");
                QPushButton* btn_inc = box.addButton("Include Supports", QMessageBox::AcceptRole);
                QPushButton* btn_only = box.addButton("Models Only", QMessageBox::RejectRole);
                QPushButton* btn_cancel = box.addButton(QMessageBox::Cancel);
                box.setDefaultButton(btn_inc);
                box.exec();
                if (box.clickedButton() == btn_cancel || box.clickedButton() == nullptr) return false;
                include_attached_supports = (box.clickedButton() == btn_inc);
                (void)btn_only;
            }
        }
    }

    QString suggested = current_file_path_;
    if (suggested.isEmpty() || selected_only || suggested.endsWith(".sr6", Qt::CaseInsensitive)) {
        QString base = "scene_model";
        if (const SceneObject* sel = scene_.selected(); sel && (selected_only || scene_.objects().size() == 1)) {
            base = QString::fromStdString(sel->name).replace(' ', '_');
        }
        suggested = last_dir_.isEmpty() ? (base + ".stl") : (last_dir_ + "/" + base + ".stl");
    }

    QString selected_filter;
    if (suggested.endsWith(".obj", Qt::CaseInsensitive)) {
        selected_filter = current_obj_y_up_ ? "Wavefront OBJ - Blender Y-Up (*.obj)"
                                            : "Wavefront OBJ - Blender Z-Up (*.obj)";
    } else {
        selected_filter = (current_stl_format_ == StlFormat::Ascii) ? "ASCII STL (*.stl)"
                                                                    : "Binary STL (*.stl)";
    }

    const QString filters = selected_only
        ? "Binary STL (*.stl);;"
          "ASCII STL (*.stl);;"
          "Wavefront OBJ - Blender Z-Up (*.obj);;"
          "Wavefront OBJ - Blender Y-Up (*.obj)"
        : "Binary STL (*.stl);;"
          "ASCII STL (*.stl);;"
          "Wavefront OBJ - Blender Z-Up (*.obj);;"
          "Wavefront OBJ - Blender Y-Up (*.obj);;"
          "SandyR6 Project (*.sr6)";

    QString path = QFileDialog::getSaveFileName(
        this,
        selected_only ? "Save Selected As (.stl / .obj)" : "Save Model / Project As",
        suggested, filters, &selected_filter);
    if (path.isEmpty()) return false;

    if (!selected_only && (path.endsWith(".sr6", Qt::CaseInsensitive) || selected_filter.contains(".sr6"))) {
        return save_project_to_path(path);
    }

    bool wants_obj = path.endsWith(".obj", Qt::CaseInsensitive) ||
                     (!path.endsWith(".stl", Qt::CaseInsensitive) && selected_filter.contains("OBJ"));
    if (wants_obj && !path.endsWith(".obj", Qt::CaseInsensitive)) {
        path += ".obj";
    } else if (!wants_obj && !path.endsWith(".stl", Qt::CaseInsensitive)) {
        path += ".stl";
    }

    StlFormat stl_fmt = selected_filter.startsWith("ASCII") ? StlFormat::Ascii : StlFormat::Binary;
    bool obj_y_up = selected_filter.contains("Y-Up");
    return save_scene_to_path(path, stl_fmt, obj_y_up, selected_only, include_attached_supports);
}

void MainWindow::on_save() {
    if (!current_file_path_.isEmpty()) {
        if (current_file_path_.endsWith(".sr6", Qt::CaseInsensitive)) {
            save_project_to_path(current_file_path_);
        } else {
            save_scene_to_path(current_file_path_, current_stl_format_, current_obj_y_up_, false);
        }
    } else {
        on_save_project_as();
    }
}

void MainWindow::on_save_as() {
    prompt_save_dialog(false);
}

void MainWindow::on_save_selected_as() {
    prompt_save_dialog(true);
}

void MainWindow::on_import_stl() {
    QString path = QFileDialog::getOpenFileName(
        this, "Open Project / Import 3D Model (.sr6 / .stl / .obj)", last_dir_,
        "SandyR6 & 3D Models (*.sr6 *.SR6 *.stl *.STL *.obj *.OBJ);;SandyR6 Projects (*.sr6 *.SR6);;STL Models (*.stl *.STL);;Blender Wavefront OBJ (*.obj *.OBJ);;All Files (*)");
    if (path.isEmpty()) return;
    last_dir_ = QFileInfo(path).absolutePath();
    open_model_path(path, false);
}

void MainWindow::on_import_obj_options() {
    QString path = QFileDialog::getOpenFileName(
        this, "Import Blender OBJ", last_dir_,
        "Blender Wavefront OBJ (*.obj *.OBJ);;All Files (*)");
    if (path.isEmpty()) return;
    last_dir_ = QFileInfo(path).absolutePath();

    QDialog dlg(this);
    dlg.setWindowTitle("Blender OBJ Import Options");
    auto* form = new QFormLayout(&dlg);

    auto* split_cb = new QCheckBox("Split 'o' / 'g' components into separate editable objects");
    split_cb->setChecked(true);
    auto* clear_cb = new QCheckBox("Replace current scene");
    clear_cb->setChecked(false);
    auto* axis_cb = new QComboBox();
    axis_cb->addItems({"Keep Z-Up (mm upright)", "Convert Blender Y-Up -> Z-Up (+90 deg X)"});
    auto* units_cb = new QComboBox();
    units_cb->addItems({"Millimeters (x1.0)", "Centimeters (x10.0)", "Inches (x25.4)", "Meters (x1000.0)"});
    auto* weld_cb = new QCheckBox("Weld duplicate vertices");
    weld_cb->setChecked(true);

    form->addRow("File:", new QLabel(QFileInfo(path).fileName()));
    form->addRow(split_cb);
    form->addRow(clear_cb);
    form->addRow("Axis Convention:", axis_cb);
    form->addRow("Source Units:", units_cb);
    form->addRow(weld_cb);

    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(bb);

    if (dlg.exec() != QDialog::Accepted) return;

    ObjImportOptions opts;
    opts.split_objects = split_cb->isChecked();
    opts.convert_y_up_to_z_up = (axis_cb->currentIndex() == 1);
    const float unit_scales[4] = {1.0f, 10.0f, 25.4f, 1000.0f};
    opts.scale_factor = unit_scales[units_cb->currentIndex()];
    opts.weld_vertices = weld_cb->isChecked();

    open_obj_path(path, opts, clear_cb->isChecked());
}

void MainWindow::on_convert_obj_to_stl() {
    QString obj_path = QFileDialog::getOpenFileName(
        this, "Select Blender OBJ to Convert", last_dir_,
        "Blender Wavefront OBJ (*.obj *.OBJ);;All Files (*)");
    if (obj_path.isEmpty()) return;
    last_dir_ = QFileInfo(obj_path).absolutePath();

    QDialog dlg(this);
    dlg.setWindowTitle("Convert Blender OBJ -> STL");
    auto* form = new QFormLayout(&dlg);

    auto* fmt_cb = new QComboBox();
    fmt_cb->addItems({"Binary STL (recommended)", "ASCII STL"});
    auto* axis_cb = new QComboBox();
    axis_cb->addItems({"Keep Z-Up (mm upright)", "Convert Blender Y-Up -> Z-Up (+90 deg X)"});
    auto* units_cb = new QComboBox();
    units_cb->addItems({"Millimeters (x1.0)", "Centimeters (x10.0)", "Inches (x25.4)", "Meters (x1000.0)"});
    auto* open_after_cb = new QCheckBox("Also load converted model into viewport");
    open_after_cb->setChecked(true);

    form->addRow("Source OBJ:", new QLabel(QFileInfo(obj_path).fileName()));
    form->addRow("STL Format:", fmt_cb);
    form->addRow("Axis Convention:", axis_cb);
    form->addRow("Source Units:", units_cb);
    form->addRow(open_after_cb);

    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(bb);

    if (dlg.exec() != QDialog::Accepted) return;

    QString default_stl = QFileInfo(obj_path).absolutePath() + "/" +
                          QFileInfo(obj_path).completeBaseName() + ".stl";
    QString stl_path = QFileDialog::getSaveFileName(
        this, "Save Converted STL", default_stl, "STL 3D Models (*.stl);;All Files (*)");
    if (stl_path.isEmpty()) return;
    if (!stl_path.endsWith(".stl", Qt::CaseInsensitive)) stl_path += ".stl";

    ObjImportOptions opts;
    opts.convert_y_up_to_z_up = (axis_cb->currentIndex() == 1);
    const float unit_scales[4] = {1.0f, 10.0f, 25.4f, 1000.0f};
    opts.scale_factor = unit_scales[units_cb->currentIndex()];
    StlFormat fmt = (fmt_cb->currentIndex() == 1) ? StlFormat::Ascii : StlFormat::Binary;

    StlIoResult r = convert_obj_to_stl(obj_path.toStdString(), stl_path.toStdString(), fmt, opts);
    if (!r.ok) {
        QMessageBox::warning(this, "OBJ -> STL Conversion Failed", QString::fromStdString(r.error));
        return;
    }

    statusBar()->showMessage(
        QString("Converted OBJ -> %1 STL (%2 tris) saved to %3")
            .arg(fmt == StlFormat::Binary ? "Binary" : "ASCII")
            .arg(r.raw_triangles).arg(stl_path),
        6000);
    QMessageBox::information(
        this, "OBJ -> STL Complete",
        QString("Converted '%1' to '%2'\nTriangles: %3 | Welded Vertices: %4")
            .arg(QFileInfo(obj_path).fileName())
            .arg(QFileInfo(stl_path).fileName())
            .arg(r.raw_triangles).arg(r.welded_vertices));

    if (open_after_cb->isChecked()) {
        open_stl_path(stl_path);
    }
}

void MainWindow::on_export_blender_obj() {
    std::vector<std::string> names;
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    for (const auto& o : scene_.objects()) {
        if (o.visible && !o.mesh.empty()) {
            names.push_back(o.name);
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    if (meshes.empty()) {
        QMessageBox::information(this, "Export Blender OBJ", "No visible objects to export.");
        return;
    }

    QString default_path = last_dir_.isEmpty() ? "scene_export.obj" : (last_dir_ + "/scene_export.obj");
    QString path = QFileDialog::getSaveFileName(
        this, "Export Blender-Compatible OBJ", default_path,
        "Blender Wavefront OBJ (*.obj);;All Files (*)");
    if (path.isEmpty()) return;
    if (!path.endsWith(".obj", Qt::CaseInsensitive)) path += ".obj";
    last_dir_ = QFileInfo(path).absolutePath();

    ObjIoResult r = save_obj_file(path.toStdString(), names, meshes, mats, false);
    if (!r.ok) {
        QMessageBox::warning(this, "Export OBJ Failed", QString::fromStdString(r.error));
        return;
    }
    statusBar()->showMessage(
        QString("Exported Blender OBJ (%1 components, %2 tris) to %3")
            .arg(r.component_count).arg(r.output_triangles).arg(path),
        6000);
}

void MainWindow::export_mesh_dialog(const Mesh& mesh, const Mat4* transform, const QString& suggested_name) {
    QString selected_filter;
    QString default_path = last_dir_.isEmpty() ? (suggested_name + ".stl")
                                               : (last_dir_ + "/" + suggested_name + ".stl");
    QString path = QFileDialog::getSaveFileName(
        this, "Export STL Model", default_path,
        "Binary STL (*.stl);;ASCII STL (*.stl)", &selected_filter);
    if (path.isEmpty()) return;
    if (!path.endsWith(".stl", Qt::CaseInsensitive)) path += ".stl";
    last_dir_ = QFileInfo(path).absolutePath();

    StlFormat fmt = selected_filter.startsWith("ASCII") ? StlFormat::Ascii : StlFormat::Binary;
    StlIoResult res = save_stl_file(path.toStdString(), mesh, fmt, transform, suggested_name.toStdString());
    if (!res.ok) {
        QMessageBox::warning(this, "STL Export Failed", QString::fromStdString(res.error));
        return;
    }
    statusBar()->showMessage(
        QString("Exported %1 STL (%2 triangles) to %3")
            .arg(fmt == StlFormat::Binary ? "Binary" : "ASCII")
            .arg(res.raw_triangles)
            .arg(path),
        6000);
}

void MainWindow::on_export_selected_stl() {
    auto sel = scene_.selected_objects();
    if (sel.empty()) {
        QMessageBox::information(this, "Export STL", "Select one or more objects to export.");
        return;
    }
    if (sel.size() == 1) {
        Mat4 m = sel[0]->world_matrix();
        export_mesh_dialog(sel[0]->mesh, &m, QString::fromStdString(sel[0]->name));
        return;
    }
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    for (const SceneObject* o : sel) {
        if (o && !o->mesh.empty()) {
            meshes.push_back(&o->mesh);
            mats.push_back(o->world_matrix());
        }
    }
    if (meshes.empty()) return;
    Mesh merged;
    OpResult mr = merge_meshes(meshes, mats, merged);
    if (!mr.ok) {
        QMessageBox::warning(this, "Export Failed", QString::fromStdString(mr.message));
        return;
    }
    export_mesh_dialog(merged, nullptr, "selected_export");
}

void MainWindow::on_export_all_stl() {
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    for (const auto& o : scene_.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    if (meshes.empty()) {
        QMessageBox::information(this, "Export All STL", "No visible objects to export.");
        return;
    }
    Mesh merged;
    OpResult mr = merge_meshes(meshes, mats, merged);
    if (!mr.ok) {
        QMessageBox::warning(this, "Export Failed", QString::fromStdString(mr.message));
        return;
    }
    export_mesh_dialog(merged, nullptr, "scene_export");
}

HalotR6SliceSettings MainWindow::read_slicer_settings() const {
    HalotR6SliceSettings s;
    s.layer_height_mm        = static_cast<float>(slice_lh_spin_->value());
    s.bottom_layer_count     = static_cast<uint32_t>(slice_bot_layers_spin_->value());
    s.bottom_exposure_s      = static_cast<float>(slice_bot_exp_spin_->value());
    s.normal_exposure_s      = static_cast<float>(slice_exp_spin_->value());
    s.light_off_delay_s      = static_cast<float>(slice_loff_spin_->value());
    s.bottom_lift_height_mm  = static_cast<float>(slice_bot_lift_h_spin_->value());
    s.lift_height_mm         = static_cast<float>(slice_lift_h_spin_->value());
    s.bottom_lift_speed_mm_m = static_cast<float>(slice_bot_lift_spd_spin_->value());
    s.lift_speed_mm_m        = static_cast<float>(slice_lift_spd_spin_->value());
    s.retract_speed_mm_m     = static_cast<float>(slice_retract_spd_spin_->value());
    int aa_idx = slice_aa_combo_->currentIndex();
    s.anti_aliasing          = (aa_idx == 2) ? 4u : ((aa_idx == 1) ? 2u : 1u);
    s.auto_center_xy         = slice_auto_center_cb_->isChecked();
    s.auto_drop_z            = slice_auto_drop_cb_->isChecked();
    if (est_density_spin_) s.resin_density_g_ml   = static_cast<float>(est_density_spin_->value());
    if (est_price_spin_)   s.resin_cost_per_liter = static_cast<float>(est_price_spin_->value());
    return s;
}

bool MainWindow::run_halot_r6_slicer(SlicedJob& out_job) {
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    for (const auto& o : scene_.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    if (meshes.empty()) {
        QMessageBox::information(this, "Halot R6 Slicer", "No visible 3D models to slice.");
        return false;
    }

    HalotR6SliceSettings settings = read_slicer_settings();
    QProgressDialog prog("Slicing for Creality Halot R6 (1620x2560)...", "Cancel", 0, 100, this);
    prog.setWindowModality(Qt::WindowModal);
    prog.setMinimumDuration(0);
    prog.setValue(0);
    prog.show();

    // Run OpenMP slicer on a dedicated background thread so Qt/Wayland UI events
    // are strictly processed on the main GUI thread (prevents Wayland/Qt deadlocks).
    std::atomic<std::size_t> done_layers{0};
    std::atomic<std::size_t> total_layers{0};
    std::atomic<bool> cancel_requested{false};
    std::atomic<bool> worker_done{false};
    SliceResult res;

    QEventLoop loop;
    connect(&prog, &QProgressDialog::canceled, [&]() {
        cancel_requested.store(true, std::memory_order_relaxed);
    });

    std::thread worker([&]() {
        res = slice_meshes_for_halot_r6(
            meshes, mats, settings, out_job,
            [&](std::size_t done, std::size_t total) -> bool {
                total_layers.store(total, std::memory_order_relaxed);
                done_layers.store(done, std::memory_order_relaxed);
                return !cancel_requested.load(std::memory_order_relaxed);
            });
        worker_done.store(true, std::memory_order_release);
        QMetaObject::invokeMethod(&loop, "quit", Qt::QueuedConnection);
    });

    QTimer poll_timer;
    poll_timer.setInterval(30);
    connect(&poll_timer, &QTimer::timeout, [&]() {
        std::size_t tot = total_layers.load(std::memory_order_relaxed);
        std::size_t dn  = done_layers.load(std::memory_order_relaxed);
        if (tot > 0) {
            int pct = static_cast<int>(std::min<std::size_t>(99, (dn * 100) / tot));
            prog.setValue(pct);
            prog.setLabelText(QString("Slicing Creality Halot R6: layer %1 / %2...")
                                  .arg(dn).arg(tot));
        }
        if (worker_done.load(std::memory_order_acquire)) {
            loop.quit();
        }
    });
    poll_timer.start();
    if (!worker_done.load(std::memory_order_acquire)) {
        loop.exec();
    }
    poll_timer.stop();
    worker.join();
    prog.setValue(100);
    prog.close();

    if (!res.ok) {
        QMessageBox::warning(this, "Halot R6 Slicer", QString::fromStdString(res.message));
        return false;
    }

    uint32_t mins = out_job.estimated_print_time_s / 60;
    uint32_t hrs = mins / 60;
    mins %= 60;
    QString summary = QString(
        "Last Slice: %1 layers | Height: %2 mm\n"
        "Resin: %3 mL (~%4 g) | Est. Time: %5h %6m%7")
        .arg(out_job.layers.size())
        .arg(out_job.total_height_mm, 0, 'f', 2)
        .arg(out_job.volume_ml, 0, 'f', 2)
        .arg(out_job.weight_g, 0, 'f', 1)
        .arg(hrs).arg(mins, 2, 10, QChar('0'))
        .arg(res.clipped_to_build_volume ? "\nWARNING: Part exceeded Halot R6 volume and was clipped!" : "");
    slice_summary_label_->setText(summary);
    update_print_estimate();
    statusBar()->showMessage(QString::fromStdString(res.message), 6000);
    return true;
}

void MainWindow::save_sliced_job_dialog(const SlicedJob& job) {
    QString base = "halot_r6_print";
    if (const SceneObject* sel = scene_.selected()) {
        base = QString::fromStdString(sel->name).replace(' ', '_');
    }
    QString stamp = QDateTime::currentDateTime().toString("yyyy_MM_dd_HH_mm_ss");
    QString suggested = QString("%1_%2_%3_%4.cxdlpv4")
        .arg(base)
        .arg(job.settings.layer_height_mm, 0, 'f', 2)
        .arg(job.settings.normal_exposure_s, 0, 'f', 1)
        .arg(stamp);
    QString default_path = last_dir_.isEmpty() ? suggested : (last_dir_ + "/" + suggested);

    QString path = QFileDialog::getSaveFileName(
        this, "Export Creality Halot R6 File", default_path,
        "Creality Halot R6 (*.cxdlpv4);;All Files (*)");
    if (path.isEmpty()) return;
    if (!path.endsWith(".cxdlpv4", Qt::CaseInsensitive)) path += ".cxdlpv4";
    last_dir_ = QFileInfo(path).absolutePath();

    SliceResult wr = write_cxdlpv4_file(path.toStdString(), job);
    if (!wr.ok) {
        QMessageBox::warning(this, "Export .cxdlpv4 Failed", QString::fromStdString(wr.message));
        return;
    }
    statusBar()->showMessage(QString::fromStdString(wr.message), 7000);
    QMessageBox::information(this, "Halot R6 Export Complete",
                             QString::fromStdString(wr.message) + "\nCRC-32/IEEE0 verified.");
}

void MainWindow::show_slice_preview_dialog(const SlicedJob& job) {
    if (job.layers.empty()) return;

    QDialog dlg(this);
    dlg.setWindowTitle(QString("Halot R6 Slice Preview — %1 Layers (1620x2560)")
                           .arg(job.layers.size()));
    dlg.resize(820, 680);

    auto* main_v = new QVBoxLayout(&dlg);
    auto* top_h = new QHBoxLayout();

    // Left: Layer UV mask preview (scaled to fit dialog cleanly, preserving 1620:2560 aspect)
    auto* mask_label = new QLabel();
    mask_label->setAlignment(Qt::AlignCenter);
    mask_label->setMinimumSize(360, 560);
    mask_label->setStyleSheet("background: #080a0e; border: 1px solid #3c4759;");
    top_h->addWidget(mask_label, 1);

    // Right: Embedded 300x300 RGB565 touchscreen thumbnail + stats
    auto* side_v = new QVBoxLayout();
    auto* thumb_title = new QLabel("Halot R6 Touchscreen Preview (300x300):");
    thumb_title->setStyleSheet("font-weight: bold; color: #8fb8e6;");
    auto* thumb_label = new QLabel();
    thumb_label->setAlignment(Qt::AlignCenter);
    thumb_label->setFixedSize(260, 260);
    thumb_label->setStyleSheet("background: #10141c; border: 1px solid #3c4759;");

    if (job.preview_large_rgb565.size() == 300 * 300) {
        QImage timg(300, 300, QImage::Format_RGB888);
        for (int y = 0; y < 300; ++y) {
            uchar* dst = timg.scanLine(y);
            for (int x = 0; x < 300; ++x) {
                uint16_t c = job.preview_large_rgb565[static_cast<std::size_t>(y * 300 + x)];
                dst[x * 3 + 0] = static_cast<uchar>(((c >> 11) & 0x1F) * 255 / 31);
                dst[x * 3 + 1] = static_cast<uchar>(((c >> 5) & 0x3F) * 255 / 63);
                dst[x * 3 + 2] = static_cast<uchar>((c & 0x1F) * 255 / 31);
            }
        }
        thumb_label->setPixmap(QPixmap::fromImage(timg).scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }

    auto* layer_info = new QLabel();
    layer_info->setWordWrap(true);
    layer_info->setStyleSheet("background: #171b22; padding: 8px; border-radius: 4px;");

    side_v->addWidget(thumb_title);
    side_v->addWidget(thumb_label);
    side_v->addWidget(layer_info);
    side_v->addStretch();
    top_h->addLayout(side_v);
    main_v->addLayout(top_h, 1);

    // Layer scrubber slider
    auto* slider_row = new QHBoxLayout();
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setRange(0, static_cast<int>(job.layers.size()) - 1);
    auto* layer_spin = new QSpinBox();
    layer_spin->setRange(1, static_cast<int>(job.layers.size()));
    slider_row->addWidget(new QLabel("Layer:"));
    slider_row->addWidget(slider, 1);
    slider_row->addWidget(layer_spin);
    main_v->addLayout(slider_row);

    auto render_layer_idx = [&](int idx) {
        const auto& sl = job.layers[static_cast<std::size_t>(idx)];
        std::vector<uint8_t> fb;
        decode_cxdlp_layer_rle(sl.rle_data.data(), sl.rle_data.size(), fb,
                               static_cast<std::size_t>(job.res_x) * job.res_y);

        // Downsample 4x (1620x2560 -> 405x640) for fast crisp preview rendering
        const int dw = job.res_x / 4;
        const int dh = job.res_y / 4;
        QImage img(dw, dh, QImage::Format_RGB888);
        for (int y = 0; y < dh; ++y) {
            uchar* dst = img.scanLine(y);
            const uint8_t* src = fb.data() + static_cast<std::size_t>(y * 4) * job.res_x;
            for (int x = 0; x < dw; ++x) {
                uint8_t g = static_cast<uint8_t>(std::min<int>(255, static_cast<int>(src[x * 4]) * 2));
                // UV purple-white tint for cured resin pixels
                dst[x * 3 + 0] = static_cast<uchar>((g * 200) / 255);
                dst[x * 3 + 1] = static_cast<uchar>((g * 215) / 255);
                dst[x * 3 + 2] = g;
            }
        }
        QSize target_sz = mask_label->size().expandedTo(QSize(360, 560)) - QSize(8, 8);
        mask_label->setPixmap(QPixmap::fromImage(img).scaled(
            target_sz, Qt::KeepAspectRatio, Qt::SmoothTransformation));

        double area_mm2 = static_cast<double>(sl.cured_pixels) *
                          HalotR6Profile::kPixelPitchMm * HalotR6Profile::kPixelPitchMm;
        uint32_t mins = job.estimated_print_time_s / 60;
        layer_info->setText(QString(
            "Layer %1 / %2  (Z = %3 mm)\n"
            "Type: %4\n"
            "Exposure: %5 s | Light-Off: %6 s\n"
            "Lift: %7 mm @ %8 mm/min\n"
            "Cured Area: %9 mm^2 (%10 px)\n"
            "RLE Compressed: %11\n\n"
            "Total Volume: %12 mL (~%13 g)\n"
            "Est. Print Time: %14h %15m")
            .arg(idx + 1).arg(job.layers.size()).arg(sl.z_mm, 0, 'f', 3)
            .arg(static_cast<uint32_t>(idx) < job.settings.bottom_layer_count ? "Bottom Burn-In" : "Normal")
            .arg(sl.exposure_s, 0, 'f', 2).arg(sl.light_off_s, 0, 'f', 1)
            .arg(sl.lift_height_mm, 0, 'f', 1).arg(sl.lift_speed_mm_m, 0, 'f', 0)
            .arg(area_mm2, 0, 'f', 2).arg(sl.cured_pixels)
            .arg(QString::fromStdString(MemoryBudget::format_bytes(sl.rle_data.size())))
            .arg(job.volume_ml, 0, 'f', 2).arg(job.weight_g, 0, 'f', 1)
            .arg(mins / 60).arg(mins % 60, 2, 10, QChar('0')));
    };

    connect(slider, &QSlider::valueChanged, [&](int v) {
        layer_spin->blockSignals(true);
        layer_spin->setValue(v + 1);
        layer_spin->blockSignals(false);
        render_layer_idx(v);
    });
    connect(layer_spin, QOverload<int>::of(&QSpinBox::valueChanged), [&](int v) {
        slider->setValue(v - 1);
    });

    auto* btns = new QHBoxLayout();
    auto* b_save = new QPushButton("Save .cxdlpv4 File...");
    b_save->setStyleSheet("background-color: #2b7a4b; font-weight: bold; padding: 6px 14px;");
    auto* b_close = new QPushButton("Close");
    connect(b_save, &QPushButton::clicked, [&]() { save_sliced_job_dialog(job); });
    connect(b_close, &QPushButton::clicked, &dlg, &QDialog::accept);
    btns->addStretch();
    btns->addWidget(b_save);
    btns->addWidget(b_close);
    main_v->addLayout(btns);

    render_layer_idx(0);
    dlg.exec();
}

void MainWindow::on_slice_and_preview_halot_r6() {
    if (run_halot_r6_slicer(last_sliced_job_)) {
        show_slice_preview_dialog(last_sliced_job_);
    }
}

void MainWindow::on_slice_and_export_halot_r6() {
    if (run_halot_r6_slicer(last_sliced_job_)) {
        save_sliced_job_dialog(last_sliced_job_);
    }
}

void MainWindow::on_inspect_cxdlpv4() {
    QString path = QFileDialog::getOpenFileName(
        this, "Inspect Creality .cxdlpv4 File", last_dir_,
        "Creality Halot R6 (*.cxdlpv4);;All Files (*)");
    if (path.isEmpty()) return;
    last_dir_ = QFileInfo(path).absolutePath();

    Cxdlpv4FileInfo info = inspect_cxdlpv4_file(path.toStdString(), true);
    if (!info.ok) {
        QMessageBox::warning(this, "Invalid .cxdlpv4", QString::fromStdString(info.error));
        return;
    }

    QString report = QString(
        "File: %1\n"
        "Magic: %2 (v%3) | Machine: %4\n"
        "Resolution: %5 x %6 px (%7 x %8 x %9 mm)\n"
        "Layers: %10 (Bottom: %11) | Layer Height: %12 mm | Total Z: %13 mm\n"
        "Exposure: %14 s (Bottom: %15 s)\n"
        "Volume: %16 mL (~%17 g) | Print Time: %18 s\n"
        "Previews: %19x%20 & %21x%22 (RLE verified)\n"
        "All %10 Layer RLE Streams: VALID\n"
        "CRC-32/IEEE0 Footer: %23 (stored 0x%24 vs computed 0x%25)")
        .arg(QFileInfo(path).fileName())
        .arg(QString::fromStdString(info.magic)).arg(info.version)
        .arg(QString::fromStdString(info.machine_name))
        .arg(info.res_x).arg(info.res_y)
        .arg(info.display_width_mm, 0, 'f', 2).arg(info.display_height_mm, 0, 'f', 2).arg(info.machine_z_mm, 0, 'f', 1)
        .arg(info.layer_count).arg(info.bottom_layer_count)
        .arg(info.layer_height_mm, 0, 'f', 3).arg(info.total_height_mm, 0, 'f', 2)
        .arg(info.exposure_s, 0, 'f', 2).arg(info.bottom_exposure_s, 0, 'f', 1)
        .arg(info.volume_ml, 0, 'f', 4).arg(info.weight_g, 0, 'f', 4).arg(info.print_time_s)
        .arg(info.preview_large_w).arg(info.preview_large_h)
        .arg(info.preview_small_w).arg(info.preview_small_h)
        .arg(info.checksum_valid ? "VALID" : "MISMATCH")
        .arg(info.stored_crc32, 8, 16, QChar('0'))
        .arg(info.computed_crc32, 8, 16, QChar('0'));

    QMessageBox::information(this, ".cxdlpv4 Verification Report", report);
}

// --- Chitubox-style Resin Support Actions ---

SupportSettings MainWindow::read_support_settings() const {
    SupportSettings s;
    s.z_lift_mm               = static_cast<float>(sup_zlift_spin_->value());
    s.overhang_angle_deg      = static_cast<float>(sup_angle_spin_->value());
    s.min_spacing_mm          = static_cast<float>(sup_spacing_spin_->value());
    s.density_percent         = static_cast<float>(sup_density_spin_->value());
    s.top_diameter_mm         = static_cast<float>(sup_top_diam_spin_->value());
    s.top_length_mm           = static_cast<float>(sup_top_len_spin_->value());
    s.contact_depth_mm        = static_cast<float>(sup_contact_depth_spin_->value());
    s.mid_diameter_mm         = static_cast<float>(sup_mid_diam_spin_->value());
    s.bottom_diameter_mm      = static_cast<float>(sup_bot_diam_spin_->value());
    s.bottom_height_mm        = static_cast<float>(sup_bot_h_spin_->value());
    s.touch_buildplate_only   = sup_plate_only_cb_->isChecked();
    s.cross_bracing           = sup_bracing_cb_->isChecked();
    s.add_raft                = sup_raft_cb_->isChecked();
    if (sup_slice_verify_cb_) s.enable_slice_verify       = sup_slice_verify_cb_->isChecked();
    if (sup_y_branch_cb_)     s.enable_y_branches         = sup_y_branch_cb_->isChecked();
    if (sup_rails_cb_)        s.enable_leading_edge_rails = sup_rails_cb_->isChecked();
    if (sup_internal_fb_cb_)  s.auto_internal_fallback    = sup_internal_fb_cb_->isChecked();
    return s;
}

void MainWindow::apply_support_settings_to_ui(const SupportSettings& s) {
    sup_zlift_spin_->setValue(s.z_lift_mm);
    sup_angle_spin_->setValue(s.overhang_angle_deg);
    sup_spacing_spin_->setValue(s.min_spacing_mm);
    sup_density_spin_->setValue(s.density_percent);
    sup_top_diam_spin_->setValue(s.top_diameter_mm);
    sup_top_len_spin_->setValue(s.top_length_mm);
    sup_contact_depth_spin_->setValue(s.contact_depth_mm);
    sup_mid_diam_spin_->setValue(s.mid_diameter_mm);
    sup_bot_diam_spin_->setValue(s.bottom_diameter_mm);
    sup_bot_h_spin_->setValue(s.bottom_height_mm);
    sup_plate_only_cb_->setChecked(s.touch_buildplate_only);
    sup_bracing_cb_->setChecked(s.cross_bracing);
    sup_raft_cb_->setChecked(s.add_raft);
    if (sup_slice_verify_cb_) sup_slice_verify_cb_->setChecked(s.enable_slice_verify);
    if (sup_y_branch_cb_)     sup_y_branch_cb_->setChecked(s.enable_y_branches);
    if (sup_rails_cb_)        sup_rails_cb_->setChecked(s.enable_leading_edge_rails);
    if (sup_internal_fb_cb_)  sup_internal_fb_cb_->setChecked(s.auto_internal_fallback);
    if (viewport_) viewport_->set_preview_support_settings(read_support_settings());
}

void MainWindow::on_support_preset(SupportPreset preset) {
    SupportSettings cur = read_support_settings();
    SupportSettings ps = SupportSettings::from_preset(preset);
    ps.z_lift_mm = cur.z_lift_mm;
    ps.overhang_angle_deg = cur.overhang_angle_deg;
    if (preset != SupportPreset::FineKeycap) {
        ps.density_percent = cur.density_percent;
    }
    ps.touch_buildplate_only = cur.touch_buildplate_only;
    ps.cross_bracing = cur.cross_bracing;
    ps.add_raft = cur.add_raft;
    apply_support_settings_to_ui(ps);
    const char* name = (preset == SupportPreset::FineKeycap) ? "Fine / Keycap"
                     : (preset == SupportPreset::Light) ? "Light"
                     : (preset == SupportPreset::Medium) ? "Medium" : "Heavy";
    statusBar()->showMessage(QString("Applied %1 support preset (Supports Engine v3).").arg(name), 3000);
}

void MainWindow::on_support_lift_model() {
    std::vector<uint64_t> target_ids;
    for (uint64_t id : scene_.selected_ids()) {
        if (SceneObject* t = scene_.resolve_support_target(id); t && !t->locked) {
            if (std::find(target_ids.begin(), target_ids.end(), t->id) == target_ids.end()) {
                target_ids.push_back(t->id);
            }
        }
    }
    if (target_ids.empty()) {
        QMessageBox::information(this, "Z-Lift", "Select one or more unlocked 3D models first.");
        return;
    }
    AABB group_wb;
    for (uint64_t id : target_ids) {
        if (auto* t = scene_.find(id)) group_wb.expand(t->world_aabb());
    }
    if (!group_wb.valid()) return;
    float lift = static_cast<float>(sup_zlift_spin_->value());
    float dz = lift - group_wb.min_pt.z;
    scene_.push_undo_state("Lift Model(s) for Supports");
    for (uint64_t id : target_ids) {
        if (auto* t = scene_.find(id)) t->position.z += dz;
    }
    refresh_all_ui();
    statusBar()->showMessage(QString("Lifted %1 model(s) to Z = %2 mm.")
                                 .arg(target_ids.size())
                                 .arg(lift, 0, 'f', 1), 4000);
}

void MainWindow::on_support_auto_generate() {
    std::vector<uint64_t> target_ids;
    for (uint64_t id : scene_.selected_ids()) {
        if (SceneObject* t = scene_.resolve_support_target(id)) {
            if (std::find(target_ids.begin(), target_ids.end(), t->id) == target_ids.end()) {
                target_ids.push_back(t->id);
            }
        }
    }
    if (target_ids.empty()) {
        QMessageBox::information(this, "Auto Supports", "Select one or more 3D models first.");
        return;
    }

    SupportSettings cfg = read_support_settings();
    scene_.push_undo_state(target_ids.size() == 1
        ? ("Auto Supports " + scene_.find(target_ids[0])->name)
        : ("Auto Supports (" + std::to_string(target_ids.size()) + " models)"));

    // Lift assembly if sitting flush on Z=0 and no pins exist yet
    AABB group_wb;
    bool any_pins = false;
    for (uint64_t id : target_ids) {
        if (auto* t = scene_.find(id)) {
            group_wb.expand(t->world_aabb());
            if (!t->support_pins.empty()) any_pins = true;
        }
    }
    if (group_wb.valid() && group_wb.min_pt.z < 0.25f && cfg.z_lift_mm >= 0.5f && !any_pins) {
        float dz = cfg.z_lift_mm - group_wb.min_pt.z;
        for (uint64_t id : target_ids) {
            if (auto* t = scene_.find(id)) t->position.z += dz;
        }
    }

    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::size_t total_pins = 0, total_braces = 0, total_healed = 0, total_y = 0, total_rem = 0, total_fb = 0;
    bool any_suction = false;
    float worst_suction_mm2 = 0.0f;
    QStringList warnings;

    for (uint64_t tid : target_ids) {
        SceneObject* target = scene_.find(tid);
        if (!target) continue;

        // v3 Assembly/Group-Aware Routing: gather sibling meshes in the active selection or same SceneGroup
        // so supports never pierce through sister components (e.g. 4-component Blender keycaps!)
        std::vector<std::pair<const Mesh*, Mat4>> siblings;
        for (const auto& other : scene_.objects()) {
            if (other.id == tid || other.is_support_mesh || !other.visible || other.mesh.empty()) continue;
            bool in_sel = (std::find(target_ids.begin(), target_ids.end(), other.id) != target_ids.end());
            bool same_grp = (target->group_id != 0 && other.group_id == target->group_id);
            if (in_sel || same_grp) {
                siblings.emplace_back(&other.mesh, other.world_matrix());
            }
        }

        SupportGenResult gr = generate_auto_supports(
            target->mesh, target->world_matrix(), cfg,
            target->support_pins, scene_.next_pin_id(), true /*preserve manual*/, siblings);
        total_pins += gr.pins_placed;
        total_healed += gr.slice_islands_healed;
        total_y += gr.y_branches_merged;
        total_rem += gr.remaining_slice_islands;
        total_fb += gr.internal_fallbacks_used;
        if (gr.suction_cup_warning) {
            any_suction = true;
            worst_suction_mm2 = std::max(worst_suction_mm2, gr.max_suction_pocket_mm2);
        }
        if (!gr.warning_message.empty()) {
            warnings << QString::fromStdString(gr.warning_message);
        }

        SupportGenResult mr;
        scene_.sync_support_mesh_for(tid, cfg, &mr);
        total_braces += mr.braces_added;
    }
    QApplication::restoreOverrideCursor();

    if (sup_v3_diag_label_) {
        QString diag_txt = QString("v3 Verified: %1 pins (%2 Y-merged, %3 braces) | Slice-Healed: %4 | Remaining Floating Islands: %5")
            .arg(total_pins).arg(total_y).arg(total_braces).arg(total_healed).arg(total_rem);
        if (any_suction) {
            diag_txt += QString("\n⚠ SUCTION CUP (~%1 mm² enclosed cavity) — tilt 30–45° or add vent hole!")
                .arg(static_cast<int>(std::round(worst_suction_mm2)));
        }
        if (total_fb > 0) {
            diag_txt += QString("\nℹ %1 enclosed island(s) saved with slim internal mini-supports.").arg(total_fb);
        }
        if (any_suction || total_rem > 0) {
            sup_v3_diag_label_->setStyleSheet("color: #fde68a; background-color: #2c2010; border: 1px solid #92600e; border-radius: 4px; padding: 5px; font-size: 11px;");
        } else {
            sup_v3_diag_label_->setStyleSheet("color: #6ee7b7; background-color: #13221d; border: 1px solid #1f4d3b; border-radius: 4px; padding: 5px; font-size: 11px;");
        }
        sup_v3_diag_label_->setText(diag_txt);
    }

    refresh_all_ui();
    statusBar()->showMessage(
        QString("v3 Auto-generated %1 supports (%2 Y-merged, %3 braces, %4 remaining islands) across %5 model(s).")
            .arg(total_pins).arg(total_y).arg(total_braces).arg(total_rem).arg(target_ids.size()), 7000);
}

void MainWindow::on_support_rebuild() {
    std::vector<uint64_t> target_ids;
    for (uint64_t id : scene_.selected_ids()) {
        if (SceneObject* t = scene_.resolve_support_target(id)) {
            if (std::find(target_ids.begin(), target_ids.end(), t->id) == target_ids.end()) {
                target_ids.push_back(t->id);
            }
        }
    }
    if (target_ids.empty()) return;
    SupportSettings cfg = read_support_settings();
    scene_.push_undo_state("Rebuild Supports");
    std::size_t total_pins = 0;
    for (uint64_t tid : target_ids) {
        SceneObject* target = scene_.find(tid);
        if (!target) continue;
        for (auto& p : target->support_pins) {
            p.top_diameter_mm = cfg.top_diameter_mm;
            p.mid_diameter_mm = cfg.mid_diameter_mm;
            p.bottom_diameter_mm = cfg.bottom_diameter_mm;
            p.bottom_height_mm = cfg.bottom_height_mm;
            p.contact_depth_mm = cfg.contact_depth_mm;
        }
        total_pins += target->support_pins.size();
        scene_.sync_support_mesh_for(tid, cfg);
    }
    refresh_all_ui();
    statusBar()->showMessage(QString("Rebuilt %1 support pins across %2 model(s).")
                                 .arg(total_pins).arg(target_ids.size()), 5000);
}

void MainWindow::on_support_clear() {
    std::vector<uint64_t> target_ids;
    for (uint64_t id : scene_.selected_ids()) {
        if (SceneObject* t = scene_.resolve_support_target(id)) {
            if ((!t->support_pins.empty() || scene_.find_support_object_for(t->id) != nullptr) &&
                std::find(target_ids.begin(), target_ids.end(), t->id) == target_ids.end()) {
                target_ids.push_back(t->id);
            }
        }
    }
    if (target_ids.empty()) return;
    scene_.push_undo_state("Clear Supports");
    SupportSettings cfg = read_support_settings();
    for (uint64_t tid : target_ids) {
        if (auto* t = scene_.find(tid)) {
            t->support_pins.clear();
            scene_.sync_support_mesh_for(tid, cfg);
        }
    }
    refresh_all_ui();
    statusBar()->showMessage(QString("Cleared supports for %1 model(s).").arg(target_ids.size()), 4000);
}

void MainWindow::on_support_copy_standalone() {
    uint64_t sid = scene_.selected_id();
    if (sid == 0) {
        QMessageBox::information(this, "Copy Supports as Standalone",
                                 "Select a supported model (or its [Supports] mesh) first.");
        return;
    }
    uint64_t new_id = scene_.copy_supports_as_standalone(sid, true);
    if (new_id == 0) {
        QMessageBox::information(this, "Copy Supports as Standalone",
                                 "No support mesh found for the selected object (or exceeds 10 GB RAM budget).");
        return;
    }
    refresh_all_ui();
    const SceneObject* obj = scene_.find(new_id);
    statusBar()->showMessage(
        QString("Copied supports as standalone editable object '%1' (%2 tris). Select with model and click 'Merge & Repair' to unify.")
            .arg(obj ? QString::fromStdString(obj->name) : "Supports")
            .arg(obj ? obj->mesh.triangle_count() : 0),
        6500);
}

void MainWindow::on_merge_and_repair() {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    uint64_t merged_id = 0;
    OpResult r = scene_.merge_and_repair_selected(merged_id, true /*hide originals*/, true /*push undo*/);
    QApplication::restoreOverrideCursor();
    if (!r.ok) {
        QMessageBox::information(this, "Merge & Repair", QString::fromStdString(r.message));
        return;
    }
    refresh_all_ui();
    statusBar()->showMessage(QString::fromStdString(r.message) + " (originals hidden)", 7000);
}

void MainWindow::on_viewport_add_support(quint64 object_id, const Vec3& hit_pos, const Vec3& hit_normal) {
    SceneObject* target = scene_.resolve_support_target(static_cast<uint64_t>(object_id));
    if (!target) return;

    SupportSettings cfg = read_support_settings();
    SupportPin pin;
    uint64_t pid = scene_.next_pin_id();
    if (!build_support_pin(target->mesh, target->world_matrix(), hit_pos, hit_normal,
                           cfg, true /*is_manual*/, pid, pin))
    {
        statusBar()->showMessage("Cannot place support here (too close to plate, upward-facing, or obstructed).", 4000);
        return;
    }

    scene_.push_undo_state("Add Manual Support");
    ++scene_.next_pin_id();
    uint64_t tid = target->id;
    target->support_pins.push_back(pin);
    std::size_t new_count = target->support_pins.size();
    scene_.set_selected(tid);
    scene_.sync_support_mesh_for(tid, cfg);
    refresh_all_ui();
    statusBar()->showMessage(
        QString("Added manual support #%1 at (%2, %3, %4) mm -> %5")
            .arg(new_count)
            .arg(hit_pos.x, 0, 'f', 1).arg(hit_pos.y, 0, 'f', 1).arg(hit_pos.z, 0, 'f', 1)
            .arg(pin.hits_model_base ? "Model" : "Build Plate"),
        4500);
}

void MainWindow::on_viewport_delete_support(quint64 model_id, quint64 pin_id) {
    SceneObject* target = scene_.find(static_cast<uint64_t>(model_id));
    if (!target) return;

    auto it = std::find_if(target->support_pins.begin(), target->support_pins.end(),
                           [pin_id](const SupportPin& p) { return p.id == static_cast<uint64_t>(pin_id); });
    if (it == target->support_pins.end()) return;

    scene_.push_undo_state("Delete Support Pin");
    uint64_t tid = target->id;
    target->support_pins.erase(it);
    std::size_t rem_count = target->support_pins.size();
    scene_.sync_support_mesh_for(tid, read_support_settings());
    refresh_all_ui();
    statusBar()->showMessage(QString("Deleted support pin (%1 remaining).").arg(rem_count), 3500);
}

void MainWindow::on_undo() {
    if (scene_.undo()) {
        refresh_all_ui();
        statusBar()->showMessage("Undo applied.", 3000);
    }
}

void MainWindow::on_redo() {
    if (scene_.redo()) {
        refresh_all_ui();
        statusBar()->showMessage("Redo applied.", 3000);
    }
}

void MainWindow::on_select_all() {
    scene_.select_all(true, false);
    refresh_all_ui();
    statusBar()->showMessage(QString("Selected all %1 visible object(s).").arg(scene_.selection_count()), 3000);
}

void MainWindow::on_deselect_all() {
    if (scene_.selection_count() == 0) return;
    scene_.clear_selection();
    refresh_all_ui();
    statusBar()->showMessage("Selection cleared.", 2500);
}

void MainWindow::on_invert_selection() {
    scene_.invert_selection(true);
    refresh_all_ui();
    statusBar()->showMessage(QString("Inverted selection (%1 selected).").arg(scene_.selection_count()), 3000);
}

void MainWindow::on_copy() {
    if (scene_.copy_selected()) {
        refresh_all_ui();
        statusBar()->showMessage(
            QString("Copied %1 to clipboard.").arg(QString::fromStdString(scene_.clipboard_name())), 3000);
    }
}

void MainWindow::on_cut() {
    if (scene_.cut_selected()) {
        refresh_all_ui();
        statusBar()->showMessage(
            QString("Cut %1 to clipboard.").arg(QString::fromStdString(scene_.clipboard_name())), 3000);
    }
}

void MainWindow::on_paste() {
    if (!scene_.has_clipboard()) return;
    auto ids = scene_.paste_multi(false);
    if (ids.empty()) {
        QMessageBox::warning(this, "Memory Budget", "Cannot paste: exceeds 10 GB DDR3 RAM budget.");
        return;
    }
    refresh_all_ui();
    statusBar()->showMessage(
        ids.size() == 1
            ? QString("Pasted '%1'.").arg(QString::fromStdString(scene_.selected()->name))
            : QString("Pasted %1 objects.").arg(ids.size()),
        3000);
}

void MainWindow::on_paste_in_place() {
    if (!scene_.has_clipboard()) return;
    auto ids = scene_.paste_multi(true);
    if (ids.empty()) {
        QMessageBox::warning(this, "Memory Budget", "Cannot paste: exceeds 10 GB DDR3 RAM budget.");
        return;
    }
    refresh_all_ui();
    statusBar()->showMessage(
        ids.size() == 1
            ? QString("Pasted '%1' in place.").arg(QString::fromStdString(scene_.selected()->name))
            : QString("Pasted %1 objects in place.").arg(ids.size()),
        3000);
}

void MainWindow::on_duplicate() {
    if (scene_.selection_count() == 0) return;
    auto ids = scene_.duplicate_selected();
    if (ids.empty()) {
        QMessageBox::warning(this, "Memory Budget", "Cannot duplicate: exceeds 10 GB DDR3 RAM budget.");
        return;
    }
    refresh_all_ui();
    statusBar()->showMessage(QString("Duplicated %1 object(s).").arg(ids.size()), 3000);
}

void MainWindow::on_auto_copy() {
    if (scene_.selection_count() == 0) {
        QMessageBox::information(this, "Auto Copy",
                                 "Select one or more models (or an entire multi-selected assembly) to Auto Copy.");
        return;
    }

    const bool is_r6 = (viewport_->build_plate() == BuildPlatePreset::HalotR6);
    const float plate_w = is_r6 ? HalotR6Profile::kDisplayWidthMm  : 220.0f;
    const float plate_d = is_r6 ? HalotR6Profile::kDisplayHeightMm : 220.0f;

    QDialog dlg(this);
    dlg.setWindowTitle("Auto Copy / Fill Build Plate");
    dlg.setMinimumWidth(390);
    auto* form = new QFormLayout(&dlg);

    auto* plate_lbl = new QLabel(QString("%1 (%2 x %3 mm)")
        .arg(is_r6 ? "Creality Halot R6" : "Generic 220x220")
        .arg(plate_w, 0, 'f', 2).arg(plate_d, 0, 'f', 2));
    plate_lbl->setStyleSheet("color: #8ec5fc; font-weight: bold;");

    auto* mode_cb = new QComboBox();
    mode_cb->addItems({
        "Auto-Fill Build Plate (Max Fit)",
        "Fixed Copy Count (Add N Copies)",
        "Custom Grid (Cols x Rows)"
    });

    auto* count_spin = new QSpinBox();
    count_spin->setRange(1, 200);
    count_spin->setValue(3);

    auto* cols_spin = new QSpinBox();
    cols_spin->setRange(1, 32);
    cols_spin->setValue(2);
    auto* rows_spin = new QSpinBox();
    rows_spin->setRange(1, 32);
    rows_spin->setValue(2);
    auto* grid_row = new QHBoxLayout();
    grid_row->addWidget(cols_spin);
    grid_row->addWidget(new QLabel("x"));
    grid_row->addWidget(rows_spin);

    auto* gap_spin = make_spin(0.0, 50.0, 0.5, 1, " mm");
    gap_spin->setValue(3.0);
    auto* margin_spin = make_spin(0.0, 20.0, 0.5, 1, " mm");
    margin_spin->setValue(2.0);

    auto* center_cb = new QCheckBox("Center tiled array on build plate (XY = 0,0)");
    center_cb->setChecked(true);
    auto* rot90_cb = new QCheckBox("Auto-rotate 90 deg around Z if more copies fit");
    rot90_cb->setChecked(true);
    auto* sup_cb = new QCheckBox("Clone & shift resin supports with each copy");
    sup_cb->setChecked(true);

    auto* preview_lbl = new QLabel();
    preview_lbl->setWordWrap(true);
    preview_lbl->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e3a2b; color: #b9f6ca; font-weight: bold;");

    form->addRow("Active Plate:", plate_lbl);
    form->addRow("Layout Mode:", mode_cb);
    form->addRow("Copies to Add:", count_spin);
    form->addRow("Grid (Cols x Rows):", grid_row);
    form->addRow("Part Spacing:", gap_spin);
    form->addRow("Plate Margin:", margin_spin);
    form->addRow(center_cb);
    form->addRow(rot90_cb);
    form->addRow(sup_cb);
    form->addRow(preview_lbl);

    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(bb);

    auto build_opts = [&]() -> AutoCopyOptions {
        AutoCopyOptions o;
        int m = mode_cb->currentIndex();
        o.mode = (m == 0) ? AutoCopyMode::FillBuildPlate
               : (m == 1) ? AutoCopyMode::FixedCount
                          : AutoCopyMode::Grid;
        o.copy_count = count_spin->value();
        o.grid_cols = cols_spin->value();
        o.grid_rows = rows_spin->value();
        o.spacing_mm = static_cast<float>(gap_spin->value());
        o.plate_width_mm = plate_w;
        o.plate_depth_mm = plate_d;
        o.plate_margin_mm = static_cast<float>(margin_spin->value());
        o.center_on_plate = center_cb->isChecked();
        o.allow_rotate_90 = rot90_cb->isChecked();
        o.include_supports = sup_cb->isChecked();
        o.support_settings = read_support_settings();
        return o;
    };

    auto refresh_preview = [&]() {
        int m = mode_cb->currentIndex();
        count_spin->setEnabled(m == 1);
        cols_spin->setEnabled(m == 2);
        rows_spin->setEnabled(m == 2);
        rot90_cb->setEnabled(m == 0);

        AutoCopyResult pr = scene_.preview_auto_copy_layout(build_opts());
        preview_lbl->setText(QString::fromStdString(pr.message));
        if (pr.ok) {
            preview_lbl->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e4630; color: #b9f6ca; font-weight: bold;");
        } else {
            preview_lbl->setStyleSheet("padding: 6px; border-radius: 4px; background: #6b3b20; color: #ffe0b2; font-weight: bold;");
        }
        if (auto* ok_btn = bb->button(QDialogButtonBox::Ok)) ok_btn->setEnabled(pr.ok);
    };

    connect(mode_cb, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, refresh_preview);
    connect(count_spin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg, refresh_preview);
    connect(cols_spin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg, refresh_preview);
    connect(rows_spin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg, refresh_preview);
    connect(gap_spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dlg, refresh_preview);
    connect(margin_spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dlg, refresh_preview);
    connect(rot90_cb, &QCheckBox::toggled, &dlg, refresh_preview);
    connect(sup_cb, &QCheckBox::toggled, &dlg, refresh_preview);
    refresh_preview();

    if (dlg.exec() != QDialog::Accepted) return;

    QApplication::setOverrideCursor(Qt::WaitCursor);
    AutoCopyResult res = scene_.auto_copy_selected(build_opts());
    QApplication::restoreOverrideCursor();

    if (!res.ok) {
        QMessageBox::warning(this, "Auto Copy", QString::fromStdString(res.message));
        return;
    }
    refresh_all_ui();
    viewport_->frame_all();
    statusBar()->showMessage(QString::fromStdString(res.message), 6000);
}

void MainWindow::on_delete() {
    std::size_t n = scene_.selection_count();
    if (n == 0) return;
    scene_.remove_selected(true);
    refresh_all_ui();
    statusBar()->showMessage(QString("Deleted %1 object(s).").arg(n), 3000);
}

void MainWindow::on_rename_selected() {
    // If a Group header is currently focused in the Outliner, rename the group
    if (outliner_tree_) {
        if (QTreeWidgetItem* cur = outliner_tree_->currentItem();
            cur && cur->isSelected() && cur->data(0, kOutlinerRoleIsGroup).toBool()) {
            uint64_t gid = static_cast<uint64_t>(cur->data(0, kOutlinerRoleId).toULongLong());
            if (const SceneGroup* g = scene_.find_group(gid)) {
                bool ok = false;
                QString next = QInputDialog::getText(this, "Rename Group", "Group Name:", QLineEdit::Normal,
                                                     QString::fromStdString(g->name), &ok);
                if (ok && !next.trimmed().isEmpty()) {
                    scene_.rename_group(gid, next.trimmed().toStdString(), true);
                    refresh_all_ui();
                    statusBar()->showMessage("Renamed group to '" + next.trimmed() + "'.", 3000);
                }
                return;
            }
        }
    }

    auto* o = scene_.selected();
    if (!o) return;
    bool ok = false;
    QString next = QInputDialog::getText(this, "Rename Object", "Name:", QLineEdit::Normal,
                                         QString::fromStdString(o->name), &ok);
    if (ok && !next.trimmed().isEmpty()) {
        scene_.push_undo_state("Rename " + o->name);
        o->name = next.trimmed().toStdString();
        refresh_all_ui();
    }
}

void MainWindow::on_group_selected() {
    if (scene_.selection_count() == 0) {
        statusBar()->showMessage("Select one or more objects first to create a group.", 3500);
        return;
    }
    uint64_t gid = scene_.group_selected("", true);
    if (gid == 0) return;
    refresh_all_ui();
    if (const SceneGroup* g = scene_.find_group(gid)) {
        statusBar()->showMessage(
            QString("Created group '%1' with %2 item(s).")
                .arg(QString::fromStdString(g->name))
                .arg(scene_.group_member_ids(gid).size()),
            4000);
    }
}

void MainWindow::on_ungroup_selected() {
    // If a Group header is focused in the Outliner, ungroup it directly
    if (outliner_tree_) {
        if (QTreeWidgetItem* cur = outliner_tree_->currentItem();
            cur && cur->isSelected() && cur->data(0, kOutlinerRoleIsGroup).toBool()) {
            uint64_t gid = static_cast<uint64_t>(cur->data(0, kOutlinerRoleId).toULongLong());
            if (scene_.ungroup(gid, true)) {
                refresh_all_ui();
                statusBar()->showMessage("Ungrouped items.", 3500);
                return;
            }
        }
    }
    if (scene_.ungroup_selected(true)) {
        refresh_all_ui();
        statusBar()->showMessage("Ungrouped selected items.", 3500);
    } else {
        statusBar()->showMessage("Selected items are not in a group.", 3000);
    }
}

void MainWindow::on_move_outliner_up() {
    if (!outliner_tree_) return;
    QTreeWidgetItem* cur = outliner_tree_->currentItem();
    bool moved = false;
    uint64_t focus_group_id = 0;
    if (cur && cur->data(0, kOutlinerRoleIsGroup).toBool()) {
        uint64_t gid = static_cast<uint64_t>(cur->data(0, kOutlinerRoleId).toULongLong());
        moved = scene_.move_group_in_order(gid, -1, true);
        focus_group_id = gid;
    } else {
        uint64_t oid = cur ? static_cast<uint64_t>(cur->data(0, kOutlinerRoleId).toULongLong())
                           : scene_.selected_id();
        if (oid != 0) moved = scene_.move_object_in_order(oid, -1, true);
    }
    if (moved) {
        refresh_all_ui();
        if (focus_group_id != 0) {
            updating_ui_ = true;
            for (int i = 0; i < outliner_tree_->topLevelItemCount(); ++i) {
                QTreeWidgetItem* top = outliner_tree_->topLevelItem(i);
                if (top->data(0, kOutlinerRoleIsGroup).toBool() &&
                    static_cast<uint64_t>(top->data(0, kOutlinerRoleId).toULongLong()) == focus_group_id) {
                    outliner_tree_->setCurrentItem(top, 0, QItemSelectionModel::NoUpdate);
                    break;
                }
            }
            updating_ui_ = false;
        }
        statusBar()->showMessage("Moved item up in Scene Outliner.", 2000);
    }
}

void MainWindow::on_move_outliner_down() {
    if (!outliner_tree_) return;
    QTreeWidgetItem* cur = outliner_tree_->currentItem();
    bool moved = false;
    uint64_t focus_group_id = 0;
    if (cur && cur->data(0, kOutlinerRoleIsGroup).toBool()) {
        uint64_t gid = static_cast<uint64_t>(cur->data(0, kOutlinerRoleId).toULongLong());
        moved = scene_.move_group_in_order(gid, +1, true);
        focus_group_id = gid;
    } else {
        uint64_t oid = cur ? static_cast<uint64_t>(cur->data(0, kOutlinerRoleId).toULongLong())
                           : scene_.selected_id();
        if (oid != 0) moved = scene_.move_object_in_order(oid, +1, true);
    }
    if (moved) {
        refresh_all_ui();
        if (focus_group_id != 0) {
            updating_ui_ = true;
            for (int i = 0; i < outliner_tree_->topLevelItemCount(); ++i) {
                QTreeWidgetItem* top = outliner_tree_->topLevelItem(i);
                if (top->data(0, kOutlinerRoleIsGroup).toBool() &&
                    static_cast<uint64_t>(top->data(0, kOutlinerRoleId).toULongLong()) == focus_group_id) {
                    outliner_tree_->setCurrentItem(top, 0, QItemSelectionModel::NoUpdate);
                    break;
                }
            }
            updating_ui_ = false;
        }
        statusBar()->showMessage("Moved item down in Scene Outliner.", 2000);
    }
}

void MainWindow::on_change_color() {
    auto sel = scene_.selected_objects();
    if (sel.empty()) return;
    const SceneObject* primary = scene_.selected();
    if (!primary) primary = sel[0];
    QColor cur = QColor::fromRgbF(primary->color[0], primary->color[1], primary->color[2]);
    QColor picked = QColorDialog::getColor(cur, this, "Choose Object Color");
    if (picked.isValid()) {
        for (SceneObject* o : sel) {
            o->color = {static_cast<float>(picked.redF()),
                        static_cast<float>(picked.greenF()),
                        static_cast<float>(picked.blueF())};
        }
        refresh_all_ui();
    }
}

void MainWindow::on_drop_to_plate() {
    std::vector<SceneObject*> targets;
    AABB group_wb;
    for (SceneObject* o : scene_.selected_objects()) {
        if (o && !o->locked) {
            targets.push_back(o);
            group_wb.expand(o->world_aabb());
        }
    }
    if (targets.empty() || !group_wb.valid()) return;
    scene_.push_undo_state("Drop to Plate");
    float dz = -group_wb.min_pt.z;
    for (SceneObject* o : targets) {
        o->position.z += dz;
    }
    refresh_all_ui();
}

void MainWindow::on_apply_transform() {
    std::vector<SceneObject*> targets;
    for (SceneObject* o : scene_.selected_objects()) {
        if (o && !o->locked) targets.push_back(o);
    }
    if (targets.empty()) return;
    scene_.push_undo_state("Apply Transform");
    for (SceneObject* o : targets) {
        apply_transform_to_mesh(o->mesh, o->world_matrix());
        o->position = {0, 0, 0};
        o->rotation_deg = {0, 0, 0};
        o->scale = {1, 1, 1};
    }
    refresh_all_ui();
    statusBar()->showMessage(QString("Transform baked into vertices for %1 object(s) using AVX 1.0.")
                                 .arg(targets.size()), 4000);
}

void MainWindow::on_fit_to_halot_r6() {
    std::vector<SceneObject*> targets;
    AABB group_wb;
    for (SceneObject* o : scene_.selected_objects()) {
        if (o && !o->locked && !o->mesh.empty()) {
            targets.push_back(o);
            group_wb.expand(o->world_aabb());
        }
    }
    if (targets.empty() || !group_wb.valid()) return;
    scene_.push_undo_state("Fit to Halot R6");

    if (targets.size() == 1) {
        targets[0]->fit_within_mm({HalotR6Profile::kDisplayWidthMm,
                                   HalotR6Profile::kDisplayHeightMm,
                                   HalotR6Profile::kMachineZMm}, 2.0f);
    } else {
        // Fit multi-selected assembly as a single coherent unit
        Vec3 sz = group_wb.size();
        float allow_x = HalotR6Profile::kDisplayWidthMm - 4.0f;
        float allow_y = HalotR6Profile::kDisplayHeightMm - 4.0f;
        float allow_z = HalotR6Profile::kMachineZMm - 2.0f;
        float rx = (sz.x > 1e-5f) ? (allow_x / sz.x) : 1.0f;
        float ry = (sz.y > 1e-5f) ? (allow_y / sz.y) : 1.0f;
        float rz = (sz.z > 1e-5f) ? (allow_z / sz.z) : 1.0f;
        float factor = std::min({rx, ry, rz});
        Vec3 pivot = group_wb.center();
        if (factor < 1.0f) {
            for (SceneObject* o : targets) {
                o->scale *= factor;
                o->position = pivot + (o->position - pivot) * factor;
            }
        }
        AABB nb;
        for (SceneObject* o : targets) nb.expand(o->world_aabb());
        if (nb.valid()) {
            Vec3 c = nb.center();
            for (SceneObject* o : targets) {
                o->position.x -= c.x;
                o->position.y -= c.y;
                o->position.z -= nb.min_pt.z;
            }
        }
    }

    refresh_all_ui();
    viewport_->frame_selected();
    AABB fb = scene_.selection_bounds();
    Vec3 fsz = fb.size();
    statusBar()->showMessage(
        QString("Fitted %1 object(s) to Halot R6 build volume (%2 x %3 x %4 mm).")
            .arg(targets.size())
            .arg(fsz.x, 0, 'f', 1).arg(fsz.y, 0, 'f', 1).arg(fsz.z, 0, 'f', 1), 5000);
}

namespace {
// Scales a freshly generated mesh along X/Y/Z so its bounding box matches (tx, ty, tz) in mm
void fit_new_mesh_mm(Mesh& m, float tx, float ty, float tz) {
    Vec3 cur = m.local_bounds.size();
    if (cur.x < 1e-4f || cur.y < 1e-4f || cur.z < 1e-4f) return;
    float sx = tx / cur.x;
    float sy = ty / cur.y;
    float sz = tz / cur.z;
    if (std::fabs(sx - 1.0f) > 1e-4f || std::fabs(sy - 1.0f) > 1e-4f || std::fabs(sz - 1.0f) > 1e-4f) {
        apply_transform_to_mesh(m, Mat4::scale({sx, sy, sz}));
    }
}
} // namespace

void MainWindow::on_add_box() {
    float x = static_cast<float>(new_x_mm_->value());
    float y = static_cast<float>(new_y_mm_->value());
    float z = static_cast<float>(new_z_mm_->value());
    scene_.add_object("Box", make_box(x, y, z, 2, 2, 2));
    refresh_all_ui();
}
void MainWindow::on_add_cylinder() {
    float x = static_cast<float>(new_x_mm_->value());
    float y = static_cast<float>(new_y_mm_->value());
    float z = static_cast<float>(new_z_mm_->value());
    Mesh m = make_cylinder(0.5f * std::min(x, y), z, 36);
    fit_new_mesh_mm(m, x, y, z);
    scene_.add_object("Cylinder", std::move(m));
    refresh_all_ui();
}
void MainWindow::on_add_cone() {
    float x = static_cast<float>(new_x_mm_->value());
    float y = static_cast<float>(new_y_mm_->value());
    float z = static_cast<float>(new_z_mm_->value());
    Mesh m = make_cone(0.5f * std::min(x, y), 0.0f, z, 36);
    fit_new_mesh_mm(m, x, y, z);
    scene_.add_object("Cone", std::move(m));
    refresh_all_ui();
}
void MainWindow::on_add_sphere() {
    float x = static_cast<float>(new_x_mm_->value());
    float y = static_cast<float>(new_y_mm_->value());
    float z = static_cast<float>(new_z_mm_->value());
    Mesh m = make_sphere(0.5f * std::min({x, y, z}), 20, 36);
    fit_new_mesh_mm(m, x, y, z);
    scene_.add_object("Sphere", std::move(m));
    refresh_all_ui();
}
void MainWindow::on_add_torus() {
    float x = static_cast<float>(new_x_mm_->value());
    float y = static_cast<float>(new_y_mm_->value());
    float z = static_cast<float>(new_z_mm_->value());
    float outer_r = 0.5f * std::min(x, y);
    float minor_r = std::clamp(0.5f * z, 0.25f, outer_r * 0.45f);
    float major_r = std::max(minor_r * 1.1f, outer_r - minor_r);
    Mesh m = make_torus(major_r, minor_r, 36, 20);
    fit_new_mesh_mm(m, x, y, z);
    scene_.add_object("Torus", std::move(m));
    refresh_all_ui();
}
void MainWindow::on_add_tube() {
    float x = static_cast<float>(new_x_mm_->value());
    float y = static_cast<float>(new_y_mm_->value());
    float z = static_cast<float>(new_z_mm_->value());
    float outer_r = 0.5f * std::min(x, y);
    Mesh m = make_tube(outer_r, outer_r * 0.62f, z, 36);
    fit_new_mesh_mm(m, x, y, z);
    scene_.add_object("Tube", std::move(m));
    refresh_all_ui();
}
void MainWindow::on_add_plate() {
    float x = static_cast<float>(new_x_mm_->value());
    float y = static_cast<float>(new_y_mm_->value());
    float z = static_cast<float>(new_z_mm_->value());
    float thickness = (z <= 12.0f) ? z : 3.0f;
    scene_.add_object("Plate", make_plate(x, y, thickness, 4, 4));
    refresh_all_ui();
}

void MainWindow::on_add_parametric_dialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Create Parametric Primitive (mm)");
    auto* form = new QFormLayout(&dlg);

    auto* type_cb = new QComboBox();
    type_cb->addItems({"Box", "Cylinder", "Cone / Frustum", "Sphere", "Torus", "Hollow Tube", "Base Plate"});
    auto* p1 = make_spin(0.5, 2000, 1.0, 2, " mm"); p1->setValue(new_x_mm_->value());
    auto* p2 = make_spin(0.0, 2000, 1.0, 2, " mm"); p2->setValue(new_y_mm_->value());
    auto* p3 = make_spin(0.2, 2000, 1.0, 2, " mm"); p3->setValue(new_z_mm_->value());
    auto* segs = new QSpinBox(); segs->setRange(3, 128); segs->setValue(36);

    auto* l1 = new QLabel("Width X (mm):");
    auto* l2 = new QLabel("Depth Y (mm):");
    auto* l3 = new QLabel("Height Z (mm):");
    auto* l4 = new QLabel("Segments / Subdiv:");

    form->addRow("Shape:", type_cb);
    form->addRow(l1, p1);
    form->addRow(l2, p2);
    form->addRow(l3, p3);
    form->addRow(l4, segs);

    auto update_labels = [&](int idx) {
        if (idx == 0) { l1->setText("Width X (mm):"); l2->setText("Depth Y (mm):"); l3->setText("Height Z (mm):"); p2->setEnabled(true); p3->setEnabled(true); segs->setValue(2); }
        else if (idx == 1) { l1->setText("Diameter (mm):"); p1->setValue(30); l2->setText("(Unused):"); p2->setEnabled(false); l3->setText("Height Z (mm):"); p3->setEnabled(true); segs->setValue(36); }
        else if (idx == 2) { l1->setText("Bottom Diam (mm):"); p1->setValue(30); l2->setText("Top Diam (mm):"); p2->setEnabled(true); p2->setValue(10); l3->setText("Height Z (mm):"); p3->setEnabled(true); segs->setValue(36); }
        else if (idx == 3) { l1->setText("Diameter (mm):"); p1->setValue(30); l2->setText("(Unused):"); p2->setEnabled(false); l3->setText("(Unused):"); p3->setEnabled(false); segs->setValue(36); }
        else if (idx == 4) { l1->setText("Outer Diam (mm):"); p1->setValue(40); l2->setText("Tube Diam (mm):"); p2->setEnabled(true); p2->setValue(10); l3->setText("(Unused):"); p3->setEnabled(false); segs->setValue(36); }
        else if (idx == 5) { l1->setText("Outer Diam (mm):"); p1->setValue(32); l2->setText("Inner Diam (mm):"); p2->setEnabled(true); p2->setValue(20); l3->setText("Height Z (mm):"); p3->setEnabled(true); segs->setValue(36); }
        else { l1->setText("Width X (mm):"); p1->setValue(60); l2->setText("Depth Y (mm):"); p2->setEnabled(true); p2->setValue(60); l3->setText("Thickness Z (mm):"); p3->setEnabled(true); p3->setValue(3.0); segs->setValue(4); }
    };
    connect(type_cb, QOverload<int>::of(&QComboBox::currentIndexChanged), update_labels);

    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(bb);

    if (dlg.exec() != QDialog::Accepted) return;

    int idx = type_cb->currentIndex();
    float v1 = static_cast<float>(p1->value());
    float v2 = static_cast<float>(p2->value());
    float v3 = static_cast<float>(p3->value());
    int s = segs->value();

    switch (idx) {
    case 0: scene_.add_object("Box", make_box(v1, std::max(0.5f, v2), v3, std::min(s, 32), std::min(s, 32), std::min(s, 32))); break;
    case 1: scene_.add_object("Cylinder", make_cylinder(v1 * 0.5f, v3, s)); break;
    case 2: scene_.add_object("Cone", make_cone(v1 * 0.5f, v2 * 0.5f, v3, s)); break;
    case 3: scene_.add_object("Sphere", make_sphere(v1 * 0.5f, std::max(6, s / 2), s)); break;
    case 4: {
        float minor_r = std::clamp(v2 * 0.5f, 0.25f, v1 * 0.24f);
        float major_r = std::max(minor_r * 1.1f, v1 * 0.5f - minor_r);
        scene_.add_object("Torus", make_torus(major_r, minor_r, s, std::max(6, s / 2)));
        break;
    }
    case 5: scene_.add_object("Tube", make_tube(v1 * 0.5f, std::max(0.25f, v2 * 0.5f), v3, s)); break;
    case 6: scene_.add_object("Plate", make_plate(v1, std::max(0.5f, v2), std::max(0.2f, v3), std::min(s, 32), std::min(s, 32))); break;
    }
    refresh_all_ui();
}

void MainWindow::on_add_bolt_factory() {
    open_bolt_factory_dialog(0);
}

void MainWindow::open_bolt_factory_dialog(int default_part_kind) {
    QDialog dlg(this);
    dlg.setWindowTitle("SandyR6 Bolt & Resin Thread Factory (mm)");
    auto* form = new QFormLayout(&dlg);

    auto* kind_cb = new QComboBox();
    kind_cb->addItems({
        "Male Bolt / Screw (Head + Helical Thread)",
        "Screw-Hole Thread Cutter (Subtract A-B)",
        "Threaded Hex Nut (Female Internal Thread)"
    });
    kind_cb->setCurrentIndex(std::clamp(default_part_kind, 0, 2));

    auto* preset_cb = new QComboBox();
    preset_cb->addItems({
        "M3 x 0.50 (Tiny — nut/insert recommended)",
        "M4 x 0.70 (Light duty, 0.025 mm layers)",
        "M5 x 0.80 (Light-medium, 0.030 mm layers)",
        "M6 x 1.00 (Resin Sweet Spot)",
        "M8 x 1.25 (Strong & smooth)",
        "M10 x 1.50 (Heavy / Caps)",
        "M12 x 1.75 (Coarse / Clamps)",
        "1/4\"-20 UNC (Tripod / Camera 6.35 mm)",
        "Custom"
    });
    preset_cb->setCurrentIndex(static_cast<int>(BoltPreset::M6));

    auto* fit_cb = new QComboBox();
    fit_cb->addItems({
        "Nominal CAD (0.00 mm clearance)",
        "Standard UV / 8K Resin (+0.12 mm hole / -0.06 mm bolt)",
        "Plant-Based / Bio-PLA Resin (+0.16 mm hole / -0.08 mm bolt)",
        "ABS-Like / Tough Resin (+0.10 mm hole / -0.05 mm bolt)",
        "Custom"
    });
    fit_cb->setCurrentIndex(default_part_kind == 0 ? 0 : static_cast<int>(BoltResinFit::StandardUV));

    auto* head_cb = new QComboBox();
    head_cb->addItems({"Hex Head", "Socket Cap (SHCS)", "Countersunk (90 deg)", "Pan / Dome", "None (Threaded Rod)"});

    auto* sp_major = make_spin(2.0, 100.0, 0.5, 2, " mm");
    auto* sp_pitch = make_spin(0.35, 10.0, 0.05, 2, " mm");
    auto* sp_tlen  = make_spin(2.0, 200.0, 1.0, 2, " mm");
    auto* sp_shank = make_spin(0.0, 150.0, 1.0, 2, " mm");
    auto* sp_hdiam = make_spin(0.0, 150.0, 0.5, 2, " mm");
    auto* sp_hht   = make_spin(0.0, 80.0,  0.5, 2, " mm");
    auto* sp_clear = make_spin(-0.50, 0.60, 0.01, 3, " mm");
    auto* sp_flat  = make_spin(8.0, 30.0, 1.0, 0, " %");
    auto* sp_chamf = make_spin(0.3, 6.0, 0.1, 2, " mm");
    auto* sp_segs  = new QSpinBox(); sp_segs->setRange(18, 60); sp_segs->setSingleStep(6); sp_segs->setValue(36);
    auto* chk_chamf = new QCheckBox("Add 45 deg top entry chamfer (recommended for Thread Cutter)");
    chk_chamf->setChecked(true);

    auto* info_lbl = new QLabel();
    info_lbl->setWordWrap(true);
    info_lbl->setStyleSheet("color: #cfe8ff; background: #1e2833; padding: 6px; border-radius: 4px;");

    form->addRow("Part Mode:", kind_cb);
    form->addRow("Thread Preset:", preset_cb);
    form->addRow("Resin Fit:", fit_cb);
    form->addRow("Head Style:", head_cb);
    form->addRow("Major Diam (OD):", sp_major);
    form->addRow("Thread Pitch:", sp_pitch);
    form->addRow("Thread / Nut Len:", sp_tlen);
    form->addRow("Unthreaded Shank:", sp_shank);
    form->addRow("Head / Nut AF:", sp_hdiam);
    form->addRow("Head Height:", sp_hht);
    form->addRow("Radial Clearance:", sp_clear);
    form->addRow("Crest/Root Flat:", sp_flat);
    form->addRow("Entry Chamfer:", sp_chamf);
    form->addRow("", chk_chamf);
    form->addRow("Segments / Turn:", sp_segs);
    form->addRow(info_lbl);

    bool syncing = false;
    auto read_params = [&]() -> BoltParams {
        BoltParams bp;
        bp.part_kind = static_cast<BoltPartKind>(kind_cb->currentIndex());
        bp.head_type = static_cast<BoltHeadType>(head_cb->currentIndex());
        bp.major_diameter_mm = static_cast<float>(sp_major->value());
        bp.pitch_mm = static_cast<float>(sp_pitch->value());
        bp.thread_length_mm = static_cast<float>(sp_tlen->value());
        bp.shank_length_mm = static_cast<float>(sp_shank->value());
        bp.head_diameter_mm = static_cast<float>(sp_hdiam->value());
        bp.head_height_mm = static_cast<float>(sp_hht->value());
        bp.clearance_mm = static_cast<float>(sp_clear->value());
        bp.crest_flat_ratio = static_cast<float>(sp_flat->value()) * 0.01f;
        bp.add_entry_chamfer = chk_chamf->isChecked();
        bp.entry_chamfer_mm = static_cast<float>(sp_chamf->value());
        bp.segments = sp_segs->value();
        return bp;
    };

    auto update_info = [&]() {
        BoltParams bp = read_params();
        auto rfit = static_cast<BoltResinFit>(fit_cb->currentIndex());
        float eff_maj = bp.major_diameter_mm + 2.0f * bp.clearance_mm;
        float eff_min = std::max(0.5f, eff_maj - 2.0f * 0.5413f * bp.pitch_mm);
        float min_boss = recommended_min_boss_od_mm(bp, rfit);
        QString tip;
        if (bp.part_kind == BoltPartKind::ThreadCutter) {
            tip = QString("Cutter Eff. Major=%1 mm | Minor=%2 mm | Min Boss OD>=%3 mm.\n"
                          "Place inside boss, select Boss [A] + Shift-Click Cutter [B] -> Subtract (A-B).")
                      .arg(eff_maj, 0, 'f', 2).arg(eff_min, 0, 'f', 2).arg(min_boss, 0, 'f', 1);
            if (bp.pitch_mm < 0.75f) {
                tip += "\nWarning: pitch < 0.75 mm is very fine for Standard/PLA resin; use 0.025 mm Z or captive nut.";
            }
        } else if (bp.part_kind == BoltPartKind::Nut) {
            tip = QString("Female Hex Nut Bore: Major=%1 mm | Minor=%2 mm. Print vertical at 0.030 mm Z.")
                      .arg(eff_maj, 0, 'f', 2).arg(eff_min, 0, 'f', 2);
        } else {
            tip = QString("Male Bolt: Eff. Major=%1 mm | Minor=%2 mm | Pitch=%3 mm. Print vertical for round threads.")
                      .arg(eff_maj, 0, 'f', 2).arg(eff_min, 0, 'f', 2).arg(bp.pitch_mm, 0, 'f', 2);
        }
        info_lbl->setText(tip);
    };

    auto apply_preset = [&]() {
        syncing = true;
        auto kind = static_cast<BoltPartKind>(kind_cb->currentIndex());
        auto preset = static_cast<BoltPreset>(preset_cb->currentIndex());
        auto rfit = static_cast<BoltResinFit>(fit_cb->currentIndex());
        if (preset != BoltPreset::Custom) {
            BoltParams bp = make_bolt_preset(preset, kind, rfit);
            sp_major->setValue(bp.major_diameter_mm);
            sp_pitch->setValue(bp.pitch_mm);
            sp_tlen->setValue(bp.thread_length_mm);
            sp_hdiam->setValue(bp.head_diameter_mm);
            sp_hht->setValue(bp.head_height_mm);
            sp_chamf->setValue(bp.entry_chamfer_mm);
            sp_flat->setValue(bp.crest_flat_ratio * 100.0);
            if (rfit != BoltResinFit::Custom) sp_clear->setValue(bp.clearance_mm);
        } else if (rfit != BoltResinFit::Custom) {
            sp_clear->setValue(recommended_bolt_clearance_mm(rfit, kind));
        }
        const bool is_bolt = (kind == BoltPartKind::Bolt);
        const bool is_cut  = (kind == BoltPartKind::ThreadCutter);
        head_cb->setEnabled(is_bolt);
        sp_shank->setEnabled(is_bolt);
        sp_hdiam->setEnabled(!is_cut);
        sp_hht->setEnabled(is_bolt);
        chk_chamf->setEnabled(is_cut);
        sp_chamf->setEnabled(is_cut && chk_chamf->isChecked());
        syncing = false;
        update_info();
    };

    connect(kind_cb,   QOverload<int>::of(&QComboBox::currentIndexChanged), apply_preset);
    connect(preset_cb, QOverload<int>::of(&QComboBox::currentIndexChanged), apply_preset);
    connect(fit_cb,    QOverload<int>::of(&QComboBox::currentIndexChanged), apply_preset);
    connect(chk_chamf, &QCheckBox::toggled, [&](bool on) {
        sp_chamf->setEnabled(kind_cb->currentIndex() == 1 && on);
        update_info();
    });
    for (auto* sp : {sp_major, sp_pitch, sp_tlen, sp_shank, sp_hdiam, sp_hht, sp_clear, sp_flat, sp_chamf}) {
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [&](double) {
            if (!syncing) update_info();
        });
    }
    apply_preset();

    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(bb);

    if (dlg.exec() != QDialog::Accepted) return;

    BoltParams bp = read_params();
    Mesh m = make_bolt(bp);
    std::string obj_name = format_bolt_object_name(bp);
    scene_.add_object(obj_name, std::move(m));
    refresh_all_ui();
    statusBar()->showMessage(QString("Created %1 via Bolt Factory (watertight helical mesh).")
                                 .arg(QString::fromStdString(obj_name)), 5000);
}

void MainWindow::on_mirror(int axis) {
    std::vector<SceneObject*> targets;
    for (SceneObject* o : scene_.selected_objects()) {
        if (o && !o->locked) targets.push_back(o);
    }
    if (targets.empty()) return;
    scene_.push_undo_state("Mirror");
    for (SceneObject* o : targets) mirror_mesh(o->mesh, axis);
    refresh_all_ui();
}

void MainWindow::on_flip_normals() {
    std::vector<SceneObject*> targets;
    for (SceneObject* o : scene_.selected_objects()) {
        if (o && !o->locked) targets.push_back(o);
    }
    if (targets.empty()) return;
    scene_.push_undo_state("Flip Normals");
    for (SceneObject* o : targets) flip_normals(o->mesh);
    refresh_all_ui();
}

void MainWindow::on_repair_mesh() {
    std::vector<SceneObject*> targets;
    for (SceneObject* o : scene_.selected_objects()) {
        if (o && !o->locked) targets.push_back(o);
    }
    if (targets.empty()) return;
    scene_.push_undo_state("Repair Mesh");
    OpResult last_r;
    for (SceneObject* o : targets) last_r = repair_mesh(o->mesh, 1e-4f, false);
    refresh_all_ui();
    statusBar()->showMessage(targets.size() == 1
        ? QString::fromStdString(last_r.message)
        : QString("Repaired & welded %1 selected objects.").arg(targets.size()), 5000);
}

void MainWindow::on_cap_open_holes() {
    std::vector<SceneObject*> targets;
    for (SceneObject* o : scene_.selected_objects()) {
        if (o && !o->locked) targets.push_back(o);
    }
    if (targets.empty()) return;
    scene_.push_undo_state("Cap Open Holes");
    OpResult last_r;
    for (SceneObject* o : targets) last_r = repair_mesh(o->mesh, 1e-4f, true);
    refresh_all_ui();
    statusBar()->showMessage(targets.size() == 1
        ? QString::fromStdString(last_r.message)
        : QString("Capped open holes on %1 selected objects.").arg(targets.size()), 5000);
}

void MainWindow::on_subdivide() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Subdivide");
    OpResult r = subdivide_midpoint(o->mesh);
    if (!r.ok) {
        scene_.undo();
        QMessageBox::warning(this, "Subdivide", QString::fromStdString(r.message));
        return;
    }
    refresh_all_ui();
    statusBar()->showMessage(QString::fromStdString(r.message), 5000);
}

void MainWindow::on_apply_taper() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Taper");
    taper_mesh(o->mesh, deform_axis_combo_->currentIndex(), static_cast<float>(taper_factor_spin_->value()));
    refresh_all_ui();
}

void MainWindow::on_apply_twist() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Twist");
    twist_mesh(o->mesh, deform_axis_combo_->currentIndex(), static_cast<float>(twist_angle_spin_->value()));
    refresh_all_ui();
}

void MainWindow::on_apply_bend() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Bend");
    bend_mesh(o->mesh, deform_axis_combo_->currentIndex(), static_cast<float>(bend_angle_spin_->value()));
    refresh_all_ui();
}

void MainWindow::on_apply_smooth() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Smooth");
    laplacian_smooth(o->mesh, smooth_iters_spin_->value(), static_cast<float>(smooth_lambda_spin_->value()));
    refresh_all_ui();
}

void MainWindow::on_apply_offset() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Offset Normals");
    offset_mesh_normals(o->mesh, static_cast<float>(offset_mm_spin_->value()));
    refresh_all_ui();
}

void MainWindow::on_apply_hollow() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Hollow Shell");
    OpResult r = hollow_mesh(o->mesh, static_cast<float>(hollow_wall_spin_->value()));
    if (!r.ok) {
        scene_.undo();
        QMessageBox::warning(this, "Hollow Shell", QString::fromStdString(r.message));
        return;
    }
    refresh_all_ui();
    statusBar()->showMessage(QString::fromStdString(r.message), 5000);
}

void MainWindow::on_apply_spherize() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Spherize");
    spherize_mesh(o->mesh, static_cast<float>(spherize_factor_spin_->value()));
    refresh_all_ui();
    statusBar()->showMessage("Applied AVX Spherize morph.", 3500);
}

void MainWindow::on_apply_bulge_pinch() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Bulge/Pinch");
    bulge_pinch_mesh(o->mesh, deform_axis_combo_->currentIndex(),
                     static_cast<float>(bulge_strength_spin_->value()));
    refresh_all_ui();
    statusBar()->showMessage("Applied Bulge/Pinch deformation.", 3500);
}

void MainWindow::on_apply_shear() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Shear");
    shear_mesh(o->mesh, deform_axis_combo_->currentIndex(),
               static_cast<float>(shear_amount_spin_->value()), 0.0f);
    refresh_all_ui();
    statusBar()->showMessage("Applied AVX Shear deformation.", 3500);
}

void MainWindow::on_apply_displace() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Wave/Noise Displace");
    bool organic = (disp_mode_combo_->currentIndex() == 1);
    displace_wave_noise_mesh(o->mesh,
                             static_cast<float>(disp_amp_spin_->value()),
                             static_cast<float>(disp_freq_spin_->value()),
                             organic, 42u);
    refresh_all_ui();
    statusBar()->showMessage(organic ? "Applied Organic 3D Noise displacement." : "Applied Fluted Wave displacement.", 3500);
}

void MainWindow::on_apply_radial_array() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Radial Array");
    OpResult r = radial_array_mesh(o->mesh,
                                   array_count_spin_->value(),
                                   static_cast<float>(array_radius_spin_->value()),
                                   deform_axis_combo_->currentIndex());
    if (!r.ok) {
        scene_.undo();
        QMessageBox::warning(this, "Radial Array", QString::fromStdString(r.message));
        return;
    }
    refresh_all_ui();
    statusBar()->showMessage(QString::fromStdString(r.message), 5000);
}

void MainWindow::on_apply_planar_cut() {
    auto* o = scene_.selected();
    if (!o || o->locked) return;
    scene_.push_undo_state("Planar Cut");
    // Bake transform first so cut plane position matches world mm coordinates
    apply_transform_to_mesh(o->mesh, o->world_matrix());
    o->position = {0, 0, 0};
    o->rotation_deg = {0, 0, 0};
    o->scale = {1, 1, 1};
    OpResult r = planar_cut_mesh(o->mesh, cut_axis_combo_->currentIndex(),
                                 static_cast<float>(cut_pos_spin_->value()),
                                 cut_keep_above_cb_->isChecked(),
                                 cut_cap_cb_->isChecked());
    if (!r.ok) {
        scene_.undo();
        QMessageBox::warning(this, "Planar Cut", QString::fromStdString(r.message));
        return;
    }
    refresh_all_ui();
    statusBar()->showMessage(QString::fromStdString(r.message), 5000);
}

void MainWindow::on_merge_selected() {
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    for (const SceneObject* o : scene_.selected_objects()) {
        if (o && !o->mesh.empty()) {
            meshes.push_back(&o->mesh);
            mats.push_back(o->world_matrix());
        }
    }
    if (meshes.size() < 2) {
        QMessageBox::information(this, "Merge Selected",
                                 "Select at least 2 objects (Ctrl+Click, Shift+Click, Box Select, or Outliner) to merge.");
        return;
    }
    Mesh merged;
    OpResult r = merge_meshes(meshes, mats, merged);
    if (!r.ok) {
        QMessageBox::warning(this, "Merge Selected Failed", QString::fromStdString(r.message));
        return;
    }
    scene_.add_object("Merged Selection", std::move(merged), true);
    refresh_all_ui();
    statusBar()->showMessage(QString::fromStdString(r.message), 5000);
}

void MainWindow::on_merge_all_visible() {
    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    for (const auto& o : scene_.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
        }
    }
    if (meshes.size() < 2) {
        QMessageBox::information(this, "Merge", "At least 2 visible objects are required to merge.");
        return;
    }
    Mesh merged;
    OpResult r = merge_meshes(meshes, mats, merged);
    if (!r.ok) {
        QMessageBox::warning(this, "Merge Failed", QString::fromStdString(r.message));
        return;
    }
    scene_.add_object("Merged Solid", std::move(merged), true);
    refresh_all_ui();
    statusBar()->showMessage(QString::fromStdString(r.message), 5000);
}

void MainWindow::on_csg_op(CsgOp op) {
    const SceneObject* a = scene_.selected();
    const SceneObject* b = scene_.secondary();
    if (!a || !b || a->id == b->id) {
        QMessageBox::information(
            this, "CSG Boolean",
            "Select Primary Object A (Left-Click) and Secondary Object B (Shift+Left-Click in viewport) first.");
        return;
    }

    QApplication::setOverrideCursor(Qt::WaitCursor);
    Mesh result;
    OpResult r = csg_boolean(a->mesh, a->world_matrix(), b->mesh, b->world_matrix(), op, result);
    QApplication::restoreOverrideCursor();

    if (!r.ok) {
        QMessageBox::warning(this, "CSG Boolean Failed", QString::fromStdString(r.message));
        return;
    }

    std::string prefix = (op == CsgOp::Union) ? "Union"
                       : (op == CsgOp::Subtract) ? "Diff" : "Intersect";
    uint64_t aid = a->id, bid = b->id;
    scene_.push_undo_state("CSG " + prefix);
    if (auto* oa = scene_.find(aid)) oa->visible = false;
    if (auto* ob = scene_.find(bid)) ob->visible = false;
    scene_.add_object(prefix + "(" + a->name + "," + b->name + ")", std::move(result), false);
    refresh_all_ui();
    statusBar()->showMessage(QString::fromStdString(r.message) + " (originals hidden)", 6000);
}

void MainWindow::on_swap_csg_ab() {
    uint64_t a = scene_.selected_id();
    uint64_t b = scene_.secondary_id();
    if (a == 0 || b == 0) return;
    scene_.set_selected(b);
    scene_.set_secondary(a);
    refresh_all_ui();
}

void MainWindow::refresh_all_ui() {
    updating_ui_ = true;

    // Rebuild outliner tree (Groups as expandable folders + ungrouped objects, preserving multi-selection)
    uint64_t prev_focus_group = 0;
    if (QTreeWidgetItem* cur = outliner_tree_->currentItem();
        cur && cur->data(0, kOutlinerRoleIsGroup).toBool()) {
        prev_focus_group = static_cast<uint64_t>(cur->data(0, kOutlinerRoleId).toULongLong());
    }

    outliner_tree_->clear();
    QTreeWidgetItem* primary_item = nullptr;
    QTreeWidgetItem* focus_group_item = nullptr;

    auto make_obj_item = [&](const SceneObject& obj) -> QTreeWidgetItem* {
        QString tag;
        if (obj.id == scene_.selected_id()) tag = " [A]";
        else if (obj.id == scene_.secondary_id()) tag = " [B]";
        else if (scene_.is_selected(obj.id)) tag = " [*]";

        auto* item = new QTreeWidgetItem();
        item->setText(0, QString("%1 (%2 tris)%3")
                             .arg(QString::fromStdString(obj.name))
                             .arg(obj.mesh.triangle_count())
                             .arg(tag));
        item->setData(0, kOutlinerRoleId, static_cast<qulonglong>(obj.id));
        item->setData(0, kOutlinerRoleIsGroup, false);
        // Objects can be dragged & reordered, or dropped onto a Group, but never act as containers themselves
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled);
        item->setCheckState(0, obj.visible ? Qt::Checked : Qt::Unchecked);
        return item;
    };

    // 1. Add Group folders in Scene::groups() order with their member objects in Scene::objects() order
    for (const auto& grp : scene_.groups()) {
        std::vector<const SceneObject*> members;
        for (const auto& obj : scene_.objects()) {
            if (obj.group_id == grp.id) members.push_back(&obj);
        }
        auto* gitem = new QTreeWidgetItem(outliner_tree_);
        gitem->setText(0, QString("▣ %1 (%2)")
                              .arg(QString::fromStdString(grp.name))
                              .arg(members.size()));
        QFont gf = gitem->font(0);
        gf.setBold(true);
        gitem->setFont(0, gf);
        gitem->setForeground(0, QBrush(QColor("#8ec5fc")));
        gitem->setData(0, kOutlinerRoleId, static_cast<qulonglong>(grp.id));
        gitem->setData(0, kOutlinerRoleIsGroup, true);
        gitem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable |
                        Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
        gitem->setCheckState(0, grp.visible ? Qt::Checked : Qt::Unchecked);

        bool all_members_selected = !members.empty();
        for (const SceneObject* m : members) {
            QTreeWidgetItem* oitem = make_obj_item(*m);
            gitem->addChild(oitem);
            if (scene_.is_selected(m->id)) {
                oitem->setSelected(true);
            } else {
                all_members_selected = false;
            }
            if (m->id == scene_.selected_id()) {
                primary_item = oitem;
            }
        }
        gitem->setExpanded(!grp.collapsed);
        if (grp.id == prev_focus_group && all_members_selected) {
            focus_group_item = gitem;
        }
    }

    // 2. Add ungrouped top-level objects in Scene::objects() order
    for (const auto& obj : scene_.objects()) {
        if (obj.group_id != 0 && scene_.find_group(obj.group_id) != nullptr) continue;
        QTreeWidgetItem* oitem = make_obj_item(obj);
        outliner_tree_->addTopLevelItem(oitem);
        if (scene_.is_selected(obj.id)) {
            oitem->setSelected(true);
        }
        if (obj.id == scene_.selected_id()) {
            primary_item = oitem;
        }
    }

    if (focus_group_item) {
        outliner_tree_->setCurrentItem(focus_group_item, 0, QItemSelectionModel::NoUpdate);
    } else if (primary_item) {
        outliner_tree_->setCurrentItem(primary_item, 0, QItemSelectionModel::NoUpdate);
    }

    act_undo_->setEnabled(scene_.can_undo());
    act_redo_->setEnabled(scene_.can_redo());
    act_undo_->setText(scene_.can_undo() ? QString("Undo %1").arg(QString::fromStdString(scene_.undo_label())) : "Undo");
    act_redo_->setText(scene_.can_redo() ? QString("Redo %1").arg(QString::fromStdString(scene_.redo_label())) : "Redo");
    if (act_paste_) act_paste_->setEnabled(scene_.has_clipboard());
    if (act_paste_in_place_) act_paste_in_place_->setEnabled(scene_.has_clipboard());

    // CSG labels
    const SceneObject* a = scene_.selected();
    const SceneObject* b = scene_.secondary();
    csg_a_label_->setText(QString("A (Primary): %1").arg(a ? QString::fromStdString(a->name) : "—"));
    csg_b_label_->setText(QString("B (Shift+Click): %1").arg(b ? QString::fromStdString(b->name) : "—"));

    // Status bar totals
    status_tris_label_->setText(QString("Objects: %1 (Sel: %2) | Tris: %3 | Verts: %4")
        .arg(scene_.objects().size())
        .arg(scene_.selection_count())
        .arg(scene_.total_triangles())
        .arg(scene_.total_vertices()));

    // Support pin summary for active model
    if (sup_summary_label_) {
        if (const SceneObject* target = scene_.resolve_support_target(scene_.selected_id())) {
            std::size_t n_man = 0;
            for (const auto& p : target->support_pins) {
                if (p.is_manual) ++n_man;
            }
            std::size_t n_auto = target->support_pins.size() - n_man;
            sup_summary_label_->setText(QString("Target: %1\nAuto Pins: %2 | Manual Pins: %3 | Total: %4")
                .arg(QString::fromStdString(target->name))
                .arg(n_auto).arg(n_man).arg(target->support_pins.size()));
        } else {
            sup_summary_label_->setText("Select a model to generate or manually place supports.");
        }
    }

    updating_ui_ = false;
    sync_inspector_from_selected();
    update_print_estimate();
    scene_.update_memory_accounting();
    update_hardware_monitor();
    viewport_->update();
}

void MainWindow::update_print_estimate() {
    if (!est_headline_time_) return;

    std::vector<const Mesh*> meshes;
    std::vector<Mat4> mats;
    std::vector<bool> is_sup;
    for (const auto& o : scene_.objects()) {
        if (o.visible && !o.mesh.empty()) {
            meshes.push_back(&o.mesh);
            mats.push_back(o.world_matrix());
            is_sup.push_back(o.is_support_mesh);
        }
    }

    HalotR6SliceSettings cfg = read_slicer_settings();
    float wash_pct = est_wash_loss_spin_ ? static_cast<float>(est_wash_loss_spin_->value()) : 5.0f;
    float bottle_ml = est_bottle_ml_spin_ ? static_cast<float>(est_bottle_ml_spin_->value()) : 1000.0f;

    PrintEstimate est = estimate_halot_r6_print(meshes, mats, is_sup, cfg, wash_pct, bottle_ml);

    auto fmt_duration = [](double secs) -> QString {
        uint64_t total = static_cast<uint64_t>(std::max<long long>(0LL, std::llround(secs)));
        uint64_t h = total / 3600;
        uint64_t m = (total % 3600) / 60;
        uint64_t s = total % 60;
        if (h > 0) return QString("%1h %2m %3s").arg(h).arg(m, 2, 10, QChar('0')).arg(s, 2, 10, QChar('0'));
        return QString("%1m %2s").arg(m).arg(s, 2, 10, QChar('0'));
    };

    if (!est.has_geometry) {
        est_fit_badge_->setText("NO VISIBLE MODELS");
        est_fit_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #2c3340; font-weight: bold;");
        est_headline_time_->setText("Est. Print Time: --");
        est_headline_resin_->setText("Est. Resin: --");
        est_time_breakdown_->setText("Add or unhide a 3D model to estimate print time.");
        est_resin_breakdown_->setText("Add or unhide a 3D model to estimate resin consumption.");
        est_bottle_bar_->setValue(0);
        est_bottle_bar_->setFormat("0.0% of bottle");
        update_exposure_estimate();
        return;
    }

    if (est.fits_halot_r6) {
        est_fit_badge_->setText(QString("FITS HALOT R6 (%1 x %2 x %3 mm)")
            .arg(est.size_mm.x, 0, 'f', 1).arg(est.size_mm.y, 0, 'f', 1).arg(est.print_height_mm, 0, 'f', 1));
        est_fit_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
    } else {
        est_fit_badge_->setText(QString("EXCEEDS HALOT R6 VOLUME (%1 x %2 x %3 mm)")
            .arg(est.size_mm.x, 0, 'f', 1).arg(est.size_mm.y, 0, 'f', 1).arg(est.print_height_mm, 0, 'f', 1));
        est_fit_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #6b2b2b; color: #ffcdd2; font-weight: bold;");
    }

    est_headline_time_->setText(QString("Est. Print Time: %1\n(%2 layers @ %3 mm)")
        .arg(fmt_duration(est.total_print_time_s))
        .arg(est.total_layers)
        .arg(cfg.layer_height_mm, 0, 'f', 3));

    est_headline_resin_->setText(QString("Est. Resin: %1 mL  |  %2 g\n(Est. Cost: $%3)")
        .arg(est.total_resin_ml, 0, 'f', 2)
        .arg(est.total_weight_g, 0, 'f', 1)
        .arg(est.estimated_cost, 0, 'f', 2));

    double exp_total = est.bottom_exposure_total_s + est.normal_exposure_total_s;
    est_time_breakdown_->setText(QString(
        "Bottom Exposure (%1 x %2 s): %3\n"
        "Normal Exposure (%4 x %5 s): %6\n"
        "Total UV Exposure: %7\n"
        "Light-Off Delay (%8 s/layer): %9\n"
        "Z-Axis Lift & Retract: %10\n"
        "  (Bot Lift %11mm @ %12, Lift %13mm @ %14, Retract %15 mm/min)")
        .arg(est.bottom_layers).arg(cfg.bottom_exposure_s, 0, 'f', 1).arg(fmt_duration(est.bottom_exposure_total_s))
        .arg(est.normal_layers).arg(cfg.normal_exposure_s, 0, 'f', 2).arg(fmt_duration(est.normal_exposure_total_s))
        .arg(fmt_duration(exp_total))
        .arg(cfg.light_off_delay_s, 0, 'f', 1).arg(fmt_duration(est.light_off_total_s))
        .arg(fmt_duration(est.z_motion_total_s))
        .arg(cfg.bottom_lift_height_mm, 0, 'f', 1).arg(cfg.bottom_lift_speed_mm_m, 0, 'f', 0)
        .arg(cfg.lift_height_mm, 0, 'f', 1).arg(cfg.lift_speed_mm_m, 0, 'f', 0)
        .arg(cfg.retract_speed_mm_m, 0, 'f', 0));

    double raw_ml = est.model_volume_ml + est.support_volume_ml;
    double sup_pct = (raw_ml > 1e-6) ? ((est.support_volume_ml / raw_ml) * 100.0) : 0.0;
    double prints_per_bottle = (est.total_resin_ml > 1e-4) ? (bottle_ml / est.total_resin_ml) : 0.0;

    est_resin_breakdown_->setText(QString(
        "Model Resin: %1 mL (%2 g)\n"
        "Supports Resin: %3 mL (%4 g, %5%)\n"
        "Wash / Coat Loss (+%6%): %7 mL\n"
        "Total Resin Needed: %8 mL (%9 g)\n"
        "~%10 prints per %11 mL bottle")
        .arg(est.model_volume_ml, 0, 'f', 2).arg(est.model_volume_ml * cfg.resin_density_g_ml, 0, 'f', 1)
        .arg(est.support_volume_ml, 0, 'f', 2).arg(est.support_volume_ml * cfg.resin_density_g_ml, 0, 'f', 1)
        .arg(sup_pct, 0, 'f', 1)
        .arg(wash_pct, 0, 'f', 1).arg(est.wash_loss_ml, 0, 'f', 2)
        .arg(est.total_resin_ml, 0, 'f', 2).arg(est.total_weight_g, 0, 'f', 1)
        .arg(prints_per_bottle, 0, 'f', 1).arg(bottle_ml, 0, 'f', 0));

    int permille = static_cast<int>(std::clamp(est.bottle_percent * 10.0, 0.0, 1000.0));
    est_bottle_bar_->setValue(permille);
    est_bottle_bar_->setFormat(QString("%1% of %2 mL bottle")
        .arg(est.bottle_percent, 0, 'f', 2).arg(bottle_ml, 0, 'f', 0));

    if (!last_sliced_job_.layers.empty()) {
        est_exact_slice_label_->setText(QString(
            "Last Exact Slice (%1 layers @ %2 mm):\n"
            "Voxel Resin: %3 mL (~%4 g) | Time: %5")
            .arg(last_sliced_job_.layers.size())
            .arg(last_sliced_job_.settings.layer_height_mm, 0, 'f', 3)
            .arg(last_sliced_job_.volume_ml, 0, 'f', 2)
            .arg(last_sliced_job_.weight_g, 0, 'f', 1)
            .arg(fmt_duration(last_sliced_job_.estimated_print_time_s)));
    }
    update_exposure_estimate();
    update_support_thickness_estimate();
    update_structural_estimate();
    update_post_cure_estimate();
    if (uv_overlay_cb_ && uv_overlay_cb_->isChecked()) {
        update_uv_light_simulation();
    }
}

void MainWindow::on_resin_type_changed(int idx) {
    if (!est_density_spin_) return;
    int clamped = std::clamp(idx, 0, 8);
    if (sup_resin_type_combo_ && sup_resin_type_combo_->currentIndex() != clamped) {
        sup_resin_type_combo_->blockSignals(true);
        sup_resin_type_combo_->setCurrentIndex(clamped);
        sup_resin_type_combo_->blockSignals(false);
    }
    if (str_resin_combo_ && str_resin_combo_->currentIndex() != clamped) {
        str_resin_combo_->blockSignals(true);
        str_resin_combo_->setCurrentIndex(clamped);
        str_resin_combo_->blockSignals(false);
        if (str_sf_spin_) {
            str_sf_spin_->blockSignals(true);
            str_sf_spin_->setValue(get_resin_structural_profile(static_cast<ResinType>(clamped)).recommended_sf);
            str_sf_spin_->blockSignals(false);
        }
    }
    if (cure_resin_combo_ && cure_resin_combo_->currentIndex() != clamped) {
        cure_resin_combo_->blockSignals(true);
        cure_resin_combo_->setCurrentIndex(clamped);
        cure_resin_combo_->blockSignals(false);
    }
    ResinChemistryProfile prof = get_resin_chemistry_profile(static_cast<ResinType>(clamped));
    est_density_spin_->blockSignals(true);
    est_density_spin_->setValue(prof.ref_density_g_ml);
    est_density_spin_->blockSignals(false);
    update_print_estimate();
}

void MainWindow::on_sup_resin_type_changed(int idx) {
    int clamped = std::clamp(idx, 0, 8);
    if (est_resin_type_combo_ && est_resin_type_combo_->currentIndex() != clamped) {
        est_resin_type_combo_->blockSignals(true);
        est_resin_type_combo_->setCurrentIndex(clamped);
        est_resin_type_combo_->blockSignals(false);
        ResinChemistryProfile prof = get_resin_chemistry_profile(static_cast<ResinType>(clamped));
        if (est_density_spin_) {
            est_density_spin_->blockSignals(true);
            est_density_spin_->setValue(prof.ref_density_g_ml);
            est_density_spin_->blockSignals(false);
        }
    }
    if (str_resin_combo_ && str_resin_combo_->currentIndex() != clamped) {
        str_resin_combo_->blockSignals(true);
        str_resin_combo_->setCurrentIndex(clamped);
        str_resin_combo_->blockSignals(false);
        if (str_sf_spin_) {
            str_sf_spin_->blockSignals(true);
            str_sf_spin_->setValue(get_resin_structural_profile(static_cast<ResinType>(clamped)).recommended_sf);
            str_sf_spin_->blockSignals(false);
        }
    }
    if (cure_resin_combo_ && cure_resin_combo_->currentIndex() != clamped) {
        cure_resin_combo_->blockSignals(true);
        cure_resin_combo_->setCurrentIndex(clamped);
        cure_resin_combo_->blockSignals(false);
    }
    update_print_estimate();
}

void MainWindow::on_str_resin_type_changed(int idx) {
    int clamped = std::clamp(idx, 0, 8);
    if (str_sf_spin_) {
        str_sf_spin_->blockSignals(true);
        str_sf_spin_->setValue(get_resin_structural_profile(static_cast<ResinType>(clamped)).recommended_sf);
        str_sf_spin_->blockSignals(false);
    }
    if (est_resin_type_combo_ && est_resin_type_combo_->currentIndex() != clamped) {
        est_resin_type_combo_->blockSignals(true);
        est_resin_type_combo_->setCurrentIndex(clamped);
        est_resin_type_combo_->blockSignals(false);
        if (est_density_spin_) {
            est_density_spin_->blockSignals(true);
            est_density_spin_->setValue(get_resin_chemistry_profile(static_cast<ResinType>(clamped)).ref_density_g_ml);
            est_density_spin_->blockSignals(false);
        }
    }
    if (sup_resin_type_combo_ && sup_resin_type_combo_->currentIndex() != clamped) {
        sup_resin_type_combo_->blockSignals(true);
        sup_resin_type_combo_->setCurrentIndex(clamped);
        sup_resin_type_combo_->blockSignals(false);
    }
    if (cure_resin_combo_ && cure_resin_combo_->currentIndex() != clamped) {
        cure_resin_combo_->blockSignals(true);
        cure_resin_combo_->setCurrentIndex(clamped);
        cure_resin_combo_->blockSignals(false);
    }
    update_print_estimate();
}

void MainWindow::on_cure_resin_type_changed(int idx) {
    int clamped = std::clamp(idx, 0, 8);
    for (QComboBox* cb : {est_resin_type_combo_, sup_resin_type_combo_, str_resin_combo_}) {
        if (cb && cb->currentIndex() != clamped) {
            cb->blockSignals(true);
            cb->setCurrentIndex(clamped);
            cb->blockSignals(false);
        }
    }
    if (est_density_spin_) {
        est_density_spin_->blockSignals(true);
        est_density_spin_->setValue(get_resin_chemistry_profile(static_cast<ResinType>(clamped)).ref_density_g_ml);
        est_density_spin_->blockSignals(false);
    }
    if (str_sf_spin_) {
        str_sf_spin_->blockSignals(true);
        str_sf_spin_->setValue(get_resin_structural_profile(static_cast<ResinType>(clamped)).recommended_sf);
        str_sf_spin_->blockSignals(false);
    }
    update_print_estimate();
}

void MainWindow::on_cure_station_changed(int idx) {
    auto st = static_cast<UvCureStationPreset>(std::clamp(idx, 0, 5));
    if (cure_uv_mw_spin_ && st != UvCureStationPreset::CustomIrradiance) {
        float target_uv = get_uv_station_default_irradiance_mw_cm2(st);
        if (st == UvCureStationPreset::DiyUvLampStrip &&
            uv_live_diy_sync_cb_ && uv_live_diy_sync_cb_->isChecked() && last_uv_sim_.valid) {
            target_uv = last_uv_sim_.effective_diy_uv_mw_cm2;
        }
        cure_uv_mw_spin_->blockSignals(true);
        cure_uv_mw_spin_->setValue(target_uv);
        cure_uv_mw_spin_->blockSignals(false);
    }
    update_post_cure_estimate();
}

void MainWindow::on_cure_read_from_selected() {
    if (cure_wall_spin_) {
        cure_wall_spin_->blockSignals(true);
        cure_wall_spin_->setValue(0.0); // Auto from model
        cure_wall_spin_->blockSignals(false);
    }
    if (cure_geom_combo_) {
        cure_geom_combo_->blockSignals(true);
        cure_geom_combo_->setCurrentIndex(0); // Auto from model
        cure_geom_combo_->blockSignals(false);
    }
    update_post_cure_estimate();
}

void MainWindow::update_uv_light_simulation() {
    if (!uv_detail_label_ || !uv_pos_x_spin_) return;

    const SceneObject* target = scene_.resolve_support_target(scene_.selected_id());
    if (!target || target->mesh.empty()) {
        last_uv_sim_ = UvLightSimResult{};
        if (viewport_) viewport_->set_uv_sim_visible(false);
        if (uv_status_badge_) uv_status_badge_->setText("NO 3D MODEL SELECTED");
        if (uv_headline_label_) uv_headline_label_->setText("Add or select a 3D model to simulate UV 405nm coverage.");
        uv_detail_label_->setText("Select any visible 3D mesh in the scene to trace 405 nm UV irradiance and self-shadows from (X, Y, Z).");
        return;
    }

    UvLightSimInput in;
    in.lamp_pos_mm = {
        static_cast<float>(uv_pos_x_spin_->value()),
        static_cast<float>(uv_pos_y_spin_->value()),
        static_cast<float>(uv_pos_z_spin_->value())
    };
    in.auto_aim_model      = true;
    in.lamp_optical_watts  = static_cast<float>(uv_watts_spin_->value());
    in.beam_half_angle_deg = static_cast<float>(uv_beam_deg_spin_->value());
    in.foil_bounce_pct     = static_cast<float>(uv_foil_pct_spin_->value());
    in.turntable_360       = uv_turntable_cb_ ? uv_turntable_cb_->isChecked() : false;
    in.enable_self_shadows = uv_shadows_cb_   ? uv_shadows_cb_->isChecked()   : true;

    last_uv_sim_ = simulate_uv_light_source(target->mesh, target->world_matrix(), in, target->id);
    const auto& r = last_uv_sim_;

    const bool show_overlay = uv_overlay_cb_ && uv_overlay_cb_->isChecked();
    if (viewport_) {
        viewport_->set_uv_sim_overlay(show_overlay, r);
    }

    // If Auto-Link is enabled and Post-Cure is in DIY 405nm LED Lamp mode (index 3), live-sync UV irradiance!
    if (uv_live_diy_sync_cb_ && uv_live_diy_sync_cb_->isChecked() &&
        cure_station_combo_ && cure_station_combo_->currentIndex() == static_cast<int>(UvCureStationPreset::DiyUvLampStrip) &&
        cure_uv_mw_spin_) {
        cure_uv_mw_spin_->blockSignals(true);
        cure_uv_mw_spin_->setValue(r.effective_diy_uv_mw_cm2);
        cure_uv_mw_spin_->blockSignals(false);
        update_post_cure_estimate();
    }

    // Quick DIY cure-time preview using active resin/blend + simulated effective_diy_uv_mw_cm2
    PostCureInput pc_in;
    if (cure_resin_combo_) pc_in.resin_type = static_cast<ResinType>(std::clamp(cure_resin_combo_->currentIndex(), 0, 8));
    if (cure_creality_preset_combo_) {
        pc_in.creality_preset = static_cast<CrealityResinPreset>(
            std::clamp(cure_creality_preset_combo_->currentIndex(), 0, kCrealityResinPresetCount - 1));
    }
    pc_in.resin_blend = active_resin_blend();
    if (cure_pigment_combo_) pc_in.pigment = static_cast<ResinPigment>(std::clamp(cure_pigment_combo_->currentIndex(), 0, 3));
    pc_in.uv_station = UvCureStationPreset::DiyUvLampStrip;
    pc_in.custom_uv_mw_cm2 = r.effective_diy_uv_mw_cm2;
    pc_in.cure_method = in.turntable_360 ? CureMethod::DryAirTurntable : CureMethod::ManualFlipNoTurntable;
    AABB wb = target->world_aabb();
    double det3 = std::fabs(static_cast<double>(target->world_matrix().determinant_3x3()));
    double vol_ml = (std::fabs(target->mesh.last_metrics.signed_volume_mm3) * det3) / 1000.0;
    double area_mm2 = target->mesh.last_metrics.surface_area_mm2 * std::cbrt(det3 * det3);
    if (vol_ml > 1e-4 && area_mm2 > 1.0) {
        pc_in.has_model_metrics = true;
        pc_in.model_volume_ml = static_cast<float>(vol_ml);
        pc_in.model_surface_area_mm2 = static_cast<float>(area_mm2);
        pc_in.model_size_mm = wb.size();
    }
    auto diy_cure = estimate_post_cure_time(pc_in);

    if (uv_status_badge_) {
        const bool warn_hot = (r.max_irradiance_mw_cm2 > 38.0f);
        const bool warn_shd = (r.shadowed_area_pct >= 35.0f);
        if (warn_hot) {
            uv_status_badge_->setText(QString("HOTSPOT RISK — PEAK %1 mW/cm²").arg(r.max_irradiance_mw_cm2, 0, 'f', 1));
            uv_status_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #7a1f1f; color: #ffcdd2; font-weight: bold;");
        } else if (warn_shd) {
            uv_status_badge_->setText(QString("HEAVY SHADOWING (%1% DARK — FLIP / TURNTABLE)").arg(r.shadowed_area_pct, 0, 'f', 0));
            uv_status_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #6b4b18; color: #ffe082; font-weight: bold;");
        } else {
            uv_status_badge_->setText(QString("GOOD 405nm COVERAGE — %1% UNIFORMITY").arg(r.uniformity_pct, 0, 'f', 0));
            uv_status_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
        }
    }

    if (uv_headline_label_) {
        uv_headline_label_->setText(QString(
            "Effective DIY UV: %1 mW/cm²  |  Est. DIY Cure: %2\n"
            "Mean: %3  |  Peak: %4 mW/cm²  |  Shadowed (<1 mW): %5%")
            .arg(r.effective_diy_uv_mw_cm2, 0, 'f', 1)
            .arg(QString::fromStdString(format_cure_duration(diy_cure.recommended_cure_s)))
            .arg(r.avg_irradiance_mw_cm2, 0, 'f', 1)
            .arg(r.max_irradiance_mw_cm2, 0, 'f', 1)
            .arg(r.shadowed_area_pct, 0, 'f', 0));
    }

    uv_detail_label_->setText(QString(
        "Model: %1 (%2 tris, %3 cm²)\n"
        "UV Lamp Pos: (%4, %5, %6) mm  ->  Aim Center: (%7, %8, %9) mm  (Dist: %10 mm)\n"
        "Lamp: %11 W optical @ 405nm | Beam ±%12° | Foil Bounce: %13% | Mode: %14\n"
        "Irradiance: Lit Avg %15 | Full Avg %16 | Min %17 | Peak %18 mW/cm²\n"
        "DIY Post-Cure Preview (%19): %20 (Safe: %21 – %22)\n"
        "\nNote: %23")
        .arg(QString::fromStdString(target->name))
        .arg(target->mesh.triangle_count())
        .arg(r.total_surface_area_cm2, 0, 'f', 1)
        .arg(r.lamp_pos_mm.x, 0, 'f', 1).arg(r.lamp_pos_mm.y, 0, 'f', 1).arg(r.lamp_pos_mm.z, 0, 'f', 1)
        .arg(r.aim_target_mm.x, 0, 'f', 1).arg(r.aim_target_mm.y, 0, 'f', 1).arg(r.aim_target_mm.z, 0, 'f', 1)
        .arg(r.distance_to_center_mm, 0, 'f', 1)
        .arg(in.lamp_optical_watts, 0, 'f', 1)
        .arg(in.beam_half_angle_deg, 0, 'f', 0)
        .arg(in.foil_bounce_pct, 0, 'f', 0)
        .arg(in.turntable_360 ? "360° Turntable" : "Static Lamp")
        .arg(r.lit_avg_irradiance_mw_cm2, 0, 'f', 1)
        .arg(r.avg_irradiance_mw_cm2, 0, 'f', 1)
        .arg(r.min_irradiance_mw_cm2, 0, 'f', 1)
        .arg(r.max_irradiance_mw_cm2, 0, 'f', 1)
        .arg(QString::fromStdString(diy_cure.effective_blend_summary))
        .arg(QString::fromStdString(format_cure_duration(diy_cure.recommended_cure_s)))
        .arg(QString::fromStdString(format_cure_duration(diy_cure.safe_min_s)))
        .arg(QString::fromStdString(format_cure_duration(diy_cure.safe_max_s)))
        .arg(QString::fromStdString(r.advice)));
}

void MainWindow::on_uv_sync_to_post_cure_diy() {
    if (!last_uv_sim_.valid) update_uv_light_simulation();
    if (!last_uv_sim_.valid || !cure_station_combo_ || !cure_uv_mw_spin_) return;

    cure_station_combo_->blockSignals(true);
    cure_station_combo_->setCurrentIndex(static_cast<int>(UvCureStationPreset::DiyUvLampStrip));
    cure_station_combo_->blockSignals(false);

    cure_uv_mw_spin_->blockSignals(true);
    cure_uv_mw_spin_->setValue(last_uv_sim_.effective_diy_uv_mw_cm2);
    cure_uv_mw_spin_->blockSignals(false);

    if (cure_method_combo_) {
        cure_method_combo_->blockSignals(true);
        cure_method_combo_->setCurrentIndex(
            last_uv_sim_.turntable_360
                ? static_cast<int>(CureMethod::DryAirTurntable)
                : static_cast<int>(CureMethod::ManualFlipNoTurntable));
        cure_method_combo_->blockSignals(false);
    }

    update_post_cure_estimate();
    if (eng_lab_tabs_) eng_lab_tabs_->setCurrentIndex(3); // Jump to Post-Cure tab so user sees synced DIY result!
    statusBar()->showMessage(
        QString("Synced simulated DIY 405nm UV (%1 mW/cm²) to Post-Cure tab.")
            .arg(last_uv_sim_.effective_diy_uv_mw_cm2, 0, 'f', 1), 5000);
}

void MainWindow::on_uv_push_to_exposure() {
    if (!last_uv_sim_.valid) update_uv_light_simulation();
    if (!last_uv_sim_.valid || !est_uv_mw_spin_) return;

    const float clamped_uv = std::clamp(last_uv_sim_.effective_diy_uv_mw_cm2, 1.0f, 20.0f);
    est_uv_mw_spin_->setValue(clamped_uv);
    update_exposure_estimate();
    if (eng_lab_tabs_) eng_lab_tabs_->setCurrentIndex(1); // Exposure Time tab
    statusBar()->showMessage(
        QString("Pushed simulated UV irradiance (%1 mW/cm²) to Exposure Time tab.").arg(clamped_uv, 0, 'f', 1), 5000);
}

void MainWindow::on_str_load_kg_changed(double kg) {
    if (str_target_n_spin_) {
        str_target_n_spin_->blockSignals(true);
        str_target_n_spin_->setValue(kg * StructuralCalcResult::kGravityMs2);
        str_target_n_spin_->blockSignals(false);
    }
    update_structural_estimate();
}

void MainWindow::on_str_load_n_changed(double n) {
    if (str_target_kg_spin_) {
        str_target_kg_spin_->blockSignals(true);
        str_target_kg_spin_->setValue(n / StructuralCalcResult::kGravityMs2);
        str_target_kg_spin_->blockSignals(false);
    }
    update_structural_estimate();
}

void MainWindow::on_str_read_from_selected() {
    const SceneObject* obj = scene_.selected();
    if (!obj || obj->mesh.empty()) {
        QMessageBox::information(this, "Read Dimensions", "Select a 3D object first.");
        return;
    }
    AABB wb = obj->world_aabb();
    Vec3 sz = wb.size();
    StructuralShape guessed = guess_structural_shape(obj->name, sz);

    str_shape_combo_->blockSignals(true);
    str_span_spin_->blockSignals(true);
    str_width_spin_->blockSignals(true);
    str_height_spin_->blockSignals(true);
    str_thick_spin_->blockSignals(true);

    str_shape_combo_->setCurrentIndex(static_cast<int>(guessed));
    float max_xy = std::max(sz.x, sz.y);
    float min_xy = std::min(sz.x, sz.y);

    if (guessed == StructuralShape::PlateBeam || guessed == StructuralShape::BracketCantilever) {
        str_span_spin_->setValue(std::max({sz.x, sz.y, 2.0f}));
        str_width_spin_->setValue(std::max(min_xy, 2.0f));
        str_height_spin_->setValue(std::max(sz.z, 2.0f));
        str_thick_spin_->setValue(std::clamp(std::min({sz.x, sz.y, sz.z}), 0.4f, 100.0f));
    } else if (guessed == StructuralShape::SolidCylinder) {
        str_span_spin_->setValue(std::max(sz.z, 2.0f));
        str_width_spin_->setValue(std::max(max_xy, 2.0f));
        str_height_spin_->setValue(std::max(sz.z, 2.0f));
        str_thick_spin_->setValue(std::clamp(max_xy, 0.5f, 100.0f));
    } else if (guessed == StructuralShape::HollowSphere) {
        float d = std::max({sz.x, sz.y, sz.z, 2.0f});
        str_span_spin_->setValue(d);
        str_width_spin_->setValue(d);
        str_height_spin_->setValue(d);
        str_thick_spin_->setValue(std::clamp(d * 0.08f, 1.5f, d * 0.45f));
    } else if (guessed == StructuralShape::TorusRing) {
        str_span_spin_->setValue(std::max(max_xy, 2.0f));
        str_width_spin_->setValue(std::max(max_xy, 2.0f));
        str_height_spin_->setValue(std::max(sz.z, 2.0f));
        str_thick_spin_->setValue(std::clamp(sz.z, 0.5f, max_xy * 0.45f));
    } else {
        str_span_spin_->setValue(std::max(sz.x, 2.0f));
        str_width_spin_->setValue(std::max(sz.y, 2.0f));
        str_height_spin_->setValue(std::max(sz.z, 2.0f));
        str_thick_spin_->setValue(std::clamp(std::min({sz.x, sz.y, sz.z}) * 0.12f, 1.5f, 10.0f));
    }

    str_shape_combo_->blockSignals(false);
    str_span_spin_->blockSignals(false);
    str_width_spin_->blockSignals(false);
    str_height_spin_->blockSignals(false);
    str_thick_spin_->blockSignals(false);

    update_structural_estimate();
    statusBar()->showMessage(
        QString("Loaded dimensions from '%1' as %2.")
            .arg(QString::fromStdString(obj->name))
            .arg(structural_shape_name(guessed)),
        4500);
}

void MainWindow::on_str_set_recommended_thickness() {
    update_structural_estimate();
    if (str_thick_spin_) {
        str_thick_spin_->setValue(last_struct_res_.recommended_thickness_mm);
    }
    statusBar()->showMessage(
        QString("Set thickness to recommended %1 mm.")
            .arg(last_struct_res_.recommended_thickness_mm, 0, 'f', 1),
        4000);
}

void MainWindow::on_str_apply_wall_to_hollow() {
    update_structural_estimate();
    if (hollow_wall_spin_) {
        hollow_wall_spin_->setValue(last_struct_res_.recommended_thickness_mm);
    }
    statusBar()->showMessage(
        QString("Set Modifiers -> Hollow Shell Wall to %1 mm (adequate for %2 kg / %3 N).")
            .arg(last_struct_res_.recommended_thickness_mm, 0, 'f', 1)
            .arg(last_struct_res_.target_load_kg, 0, 'f', 2)
            .arg(last_struct_res_.target_load_n, 0, 'f', 1),
        5500);
}

std::vector<ResinBlendComponent> MainWindow::active_resin_blend() const {
    std::vector<ResinBlendComponent> blend;
    if (!sup_blend_enable_cb_ || !sup_blend_enable_cb_->isChecked()) return blend;
    auto add_comp = [&](QComboBox* cb, QSpinBox* sp) {
        if (!cb || !sp || sp->value() <= 0) return;
        blend.push_back({
            static_cast<CrealityResinPreset>(std::clamp(cb->currentIndex() + 1, 1, kCrealityResinPresetCount - 1)),
            static_cast<float>(sp->value())
        });
    };
    add_comp(sup_blend1_combo_, sup_blend1_pct_);
    add_comp(sup_blend2_combo_, sup_blend2_pct_);
    add_comp(sup_blend3_combo_, sup_blend3_pct_);
    return blend;
}

void MainWindow::sync_creality_preset_across_tabs(int preset_idx) {
    const int idx = std::clamp(preset_idx, 0, kCrealityResinPresetCount - 1);
    const bool blending = (sup_blend_enable_cb_ && sup_blend_enable_cb_->isChecked());
    for (QComboBox* cb : {sup_creality_preset_combo_, est_creality_preset_combo_,
                          str_creality_preset_combo_, cure_creality_preset_combo_}) {
        if (cb && cb->currentIndex() != idx) {
            cb->blockSignals(true);
            cb->setCurrentIndex(idx);
            cb->blockSignals(false);
        }
    }
    for (QComboBox* gcb : {sup_resin_type_combo_, est_resin_type_combo_,
                           str_resin_combo_, cure_resin_combo_}) {
        if (gcb) gcb->setEnabled(!blending && idx == 0);
    }
    if (idx > 0 && !blending) {
        const auto chem = get_creality_resin_chemistry_profile(static_cast<CrealityResinPreset>(idx));
        const auto sprof = get_creality_resin_structural_profile(static_cast<CrealityResinPreset>(idx));
        if (est_density_spin_) {
            est_density_spin_->blockSignals(true);
            est_density_spin_->setValue(chem.ref_density_g_ml);
            est_density_spin_->blockSignals(false);
        }
        if (str_sf_spin_) {
            str_sf_spin_->blockSignals(true);
            str_sf_spin_->setValue(sprof.recommended_sf);
            str_sf_spin_->blockSignals(false);
        }
    }
    update_support_thickness_estimate();
    update_exposure_estimate();
    update_structural_estimate();
    update_post_cure_estimate();
}

void MainWindow::sync_blend_enabled_across_tabs(bool enabled) {
    for (QCheckBox* cb : {sup_blend_enable_cb_, est_use_blend_cb_,
                          str_use_blend_cb_, cure_use_blend_cb_}) {
        if (cb && cb->isChecked() != enabled) {
            cb->blockSignals(true);
            cb->setChecked(enabled);
            cb->blockSignals(false);
        }
    }
    if (sup_blend_container_) sup_blend_container_->setVisible(enabled);
    const int p_idx = sup_creality_preset_combo_ ? sup_creality_preset_combo_->currentIndex() : 0;
    for (QComboBox* cb : {sup_creality_preset_combo_, est_creality_preset_combo_,
                          str_creality_preset_combo_, cure_creality_preset_combo_}) {
        if (cb) cb->setEnabled(!enabled);
    }
    for (QComboBox* gcb : {sup_resin_type_combo_, est_resin_type_combo_,
                           str_resin_combo_, cure_resin_combo_}) {
        if (gcb) gcb->setEnabled(!enabled && p_idx == 0);
    }
    update_support_thickness_estimate();
    update_exposure_estimate();
    update_structural_estimate();
    update_post_cure_estimate();
}

void MainWindow::update_post_cure_estimate() {
    if (!cure_detail_label_ || !cure_resin_combo_ || !cure_station_combo_) return;

    PostCureInput in;
    in.resin_type = static_cast<ResinType>(std::clamp(cure_resin_combo_->currentIndex(), 0, 8));
    if (cure_creality_preset_combo_) {
        in.creality_preset = static_cast<CrealityResinPreset>(
            std::clamp(cure_creality_preset_combo_->currentIndex(), 0, kCrealityResinPresetCount - 1));
    }
    in.resin_blend = active_resin_blend();
    if (cure_pigment_combo_) in.pigment = static_cast<ResinPigment>(std::clamp(cure_pigment_combo_->currentIndex(), 0, 3));
    in.uv_station = static_cast<UvCureStationPreset>(std::clamp(cure_station_combo_->currentIndex(), 0, 5));
    if (cure_uv_mw_spin_) in.custom_uv_mw_cm2 = static_cast<float>(cure_uv_mw_spin_->value());
    if (cure_method_combo_) in.cure_method = static_cast<CureMethod>(std::clamp(cure_method_combo_->currentIndex(), 0, 3));
    if (cure_goal_combo_) in.target_goal = static_cast<CureTargetGoal>(std::clamp(cure_goal_combo_->currentIndex(), 0, 2));
    if (cure_geom_combo_) in.part_geometry = static_cast<CurePartGeometry>(std::clamp(cure_geom_combo_->currentIndex(), 0, 4));
    if (cure_wall_spin_) in.wall_thickness_mm = static_cast<float>(cure_wall_spin_->value());
    if (cure_temp_spin_) in.chamber_temp_c = static_cast<float>(cure_temp_spin_->value());
    if (cure_exp_margin_spin_) in.print_exposure_margin_pct = static_cast<float>(cure_exp_margin_spin_->value());

    QString model_tag = "Generic 3.0 mm Specimen (no model selected)";
    const SceneObject* target = scene_.resolve_support_target(scene_.selected_id());
    if (target && !target->mesh.empty()) {
        AABB wb = target->world_aabb();
        Vec3 sz = wb.size();
        double det3 = std::fabs(static_cast<double>(target->world_matrix().determinant_3x3()));
        double vol_ml = (std::fabs(target->mesh.last_metrics.signed_volume_mm3) * det3) / 1000.0;
        double area_mm2 = target->mesh.last_metrics.surface_area_mm2 * std::cbrt(det3 * det3);
        if (vol_ml > 1e-4 && area_mm2 > 1.0) {
            in.has_model_metrics = true;
            in.model_volume_ml = static_cast<float>(vol_ml);
            in.model_surface_area_mm2 = static_cast<float>(area_mm2);
            in.model_size_mm = sz;
            model_tag = QString("%1 (%2×%3×%4 mm | %5 mL | %6 cm²)")
                .arg(QString::fromStdString(target->name))
                .arg(sz.x, 0, 'f', 1).arg(sz.y, 0, 'f', 1).arg(sz.z, 0, 'f', 1)
                .arg(vol_ml, 0, 'f', 1).arg(area_mm2 / 100.0, 0, 'f', 1);
        }
    }

    last_cure_est_ = estimate_post_cure_time(in);
    const auto& r = last_cure_est_;

    if (cure_risk_badge_) {
        switch (r.risk_level) {
        case CureRiskLevel::Low:
            cure_risk_badge_->setText(QString("OPTIMAL CURE WINDOW — %1")
                .arg(QString::fromStdString(format_cure_duration(r.recommended_cure_s))));
            cure_risk_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
            break;
        case CureRiskLevel::Moderate:
            cure_risk_badge_->setText(QString("WATCH YELLOWING / GEOMETRY — %1")
                .arg(QString::fromStdString(format_cure_duration(r.recommended_cure_s))));
            cure_risk_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #6b4b18; color: #ffe082; font-weight: bold;");
            break;
        case CureRiskLevel::High:
            cure_risk_badge_->setText("HIGH CRACK / SOAK / OVER-CURE HAZARD — READ NOTE");
            cure_risk_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #7a1f1f; color: #ffcdd2; font-weight: bold;");
            break;
        }
    }

    if (cure_headline_label_) {
        QString cycle_str = (r.recommended_cycles > 1)
            ? QString("%1 cycles × %2 (cool 2 min between)")
                .arg(r.recommended_cycles)
                .arg(QString::fromStdString(format_cure_duration(r.recommended_flip_interval_s)))
            : QString("Flip / Rotate every %1")
                .arg(QString::fromStdString(format_cure_duration(r.recommended_flip_interval_s)));
        cure_headline_label_->setText(QString(
            "Average Cure Time: %1\n"
            "Safe Window: %2  –  %3  |  %4")
            .arg(QString::fromStdString(format_cure_duration(r.recommended_cure_s)))
            .arg(QString::fromStdString(format_cure_duration(r.safe_min_s)))
            .arg(QString::fromStdString(format_cure_duration(r.safe_max_s)))
            .arg(cycle_str));
    }

    QString water_cmp = r.water_cure_compatible
        ? QString::fromStdString(format_cure_duration(r.water_submerged_cure_s))
        : "NOT COMPATIBLE (Water-Washable cracks!)";

    cure_detail_label_->setText(QString(
        "Resin: %1\n"
        "Model: %2\n"
        "Regime: %3 | Eff. Thickness: %4 mm | Complexity Ψ: %5 (Shadow %6x)\n"
        "UV: %7 mW/cm² | Target Dose: %8 J/cm² | Eff. Dp: %9 mm | Yellowing Risk: %10%\n"
        "\nMethod Comparison:\n"
        "  Dry Air (Turntable):  %11\n"
        "  Water-Submerged:      %12\n"
        "  Heated Chamber (%13 C): %14\n"
        "\nAVX Cure Curve vs. Thickness (mm -> min):\n"
        "  1mm: %15m | 2mm: %16m | 3mm: %17m | 4mm: %18m\n"
        "  6mm: %19m | 8mm: %20m | 10mm: %21m | 15mm: %22m\n"
        "\nNote: %23")
        .arg(QString::fromStdString(r.effective_blend_summary))
        .arg(model_tag)
        .arg(QString::fromStdString(r.inferred_regime_label))
        .arg(r.effective_thickness_mm, 0, 'f', 1)
        .arg(r.surface_complexity_psi, 0, 'f', 2)
        .arg(r.geometry_shadow_factor, 0, 'f', 2)
        .arg(r.effective_uv_mw_cm2, 0, 'f', 1)
        .arg(r.effective_dose_j_cm2, 0, 'f', 2)
        .arg(r.effective_dp_mm, 0, 'f', 3)
        .arg(std::clamp(r.yellowing_risk_index * 100.0f, 0.0f, 100.0f), 0, 'f', 0)
        .arg(QString::fromStdString(format_cure_duration(r.dry_air_cure_s)))
        .arg(water_cmp)
        .arg(r.optimal_chamber_temp_c, 0, 'f', 0)
        .arg(QString::fromStdString(format_cure_duration(r.heated_chamber_cure_s)))
        .arg(r.curve_cure_s[0] / 60.0f, 0, 'f', 1)
        .arg(r.curve_cure_s[1] / 60.0f, 0, 'f', 1)
        .arg(r.curve_cure_s[2] / 60.0f, 0, 'f', 1)
        .arg(r.curve_cure_s[3] / 60.0f, 0, 'f', 1)
        .arg(r.curve_cure_s[4] / 60.0f, 0, 'f', 1)
        .arg(r.curve_cure_s[5] / 60.0f, 0, 'f', 1)
        .arg(r.curve_cure_s[6] / 60.0f, 0, 'f', 1)
        .arg(r.curve_cure_s[7] / 60.0f, 0, 'f', 1)
        .arg(QString::fromStdString(r.advice)));
}

void MainWindow::update_structural_estimate() {
    if (!str_detail_label_ || !str_resin_combo_ || !str_shape_combo_) return;

    StructuralCalcInput in;
    in.resin_type      = static_cast<ResinType>(std::clamp(str_resin_combo_->currentIndex(), 0, 8));
    if (str_creality_preset_combo_) {
        in.creality_preset = static_cast<CrealityResinPreset>(
            std::clamp(str_creality_preset_combo_->currentIndex(), 0, kCrealityResinPresetCount - 1));
    }
    in.resin_blend     = active_resin_blend();
    if (str_post_cure_combo_) in.post_cure = static_cast<PostCureState>(std::clamp(str_post_cure_combo_->currentIndex(), 0, 3));
    if (str_load_dur_combo_)  in.load_duration = static_cast<LoadDuration>(std::clamp(str_load_dur_combo_->currentIndex(), 0, 3));
    if (str_svc_temp_spin_)   in.service_temp_c = static_cast<float>(str_svc_temp_spin_->value());
    if (sup_room_temp_spin_)  in.print_temp_c = static_cast<float>(sup_room_temp_spin_->value());
    if (sup_humidity_spin_)   in.humidity_pct = static_cast<float>(sup_humidity_spin_->value());
    if (slice_lh_spin_)       in.layer_height_mm = static_cast<float>(slice_lh_spin_->value());
    in.shape          = static_cast<StructuralShape>(std::clamp(str_shape_combo_->currentIndex(), 0, 7));
    in.load_mode      = static_cast<StructuralLoadMode>(std::clamp(str_load_mode_combo_->currentIndex(), 0, 3));
    in.orientation    = static_cast<PrintOrientation>(std::clamp(str_orient_combo_->currentIndex(), 0, 2));
    in.span_mm        = static_cast<float>(str_span_spin_->value());
    in.width_mm       = static_cast<float>(str_width_spin_->value());
    in.height_mm      = static_cast<float>(str_height_spin_->value());
    in.thickness_mm   = static_cast<float>(str_thick_spin_->value());
    in.target_load_kg = static_cast<float>(str_target_kg_spin_->value());
    in.safety_factor  = static_cast<float>(str_sf_spin_->value());

    last_struct_res_ = evaluate_structural_capacity(in);
    const auto& r = last_struct_res_;

    if (str_status_badge_) {
        switch (r.status) {
        case StructuralStatus::Pass:
            str_status_badge_->setText(QString("ADEQUATE — SAFE UP TO %1 kg (%2 N)")
                .arg(r.governing_safe_kg, 0, 'f', 2).arg(r.governing_safe_n, 0, 'f', 1));
            str_status_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
            break;
        case StructuralStatus::Marginal:
            str_status_badge_->setText(QString("MARGINAL — BELOW SF %1x (Rec: %2 mm)")
                .arg(r.safety_factor_used, 0, 'f', 1).arg(r.recommended_thickness_mm, 0, 'f', 1));
            str_status_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #6b4b18; color: #ffe082; font-weight: bold;");
            break;
        case StructuralStatus::Fail:
            str_status_badge_->setText(r.exceeds_solid_limit
                ? "EXCEEDS SOLID RESIN LIMIT — ENLARGE OR CHANGE RESIN"
                : QString("UNDER-THICK / WOULD BREAK — NEED %1 mm").arg(r.recommended_thickness_mm, 0, 'f', 1));
            str_status_badge_->setStyleSheet("padding: 6px; border-radius: 4px; background: #7a1f1f; color: #ffcdd2; font-weight: bold;");
            break;
        }
    }

    if (str_headline_label_) {
        str_headline_label_->setText(QString(
            "Adequate Thickness: %1 mm  (Min Printable Wall: %2 mm)\n"
            "Handles Safely: %3 N  /  %4 kg  (Breaks @ %5 N / %6 kg)")
            .arg(r.recommended_thickness_mm, 0, 'f', 1)
            .arg(r.min_printable_wall_mm, 0, 'f', 1)
            .arg(r.governing_safe_n, 0, 'f', 1)
            .arg(r.governing_safe_kg, 0, 'f', 2)
            .arg(r.governing_ult_n, 0, 'f', 1)
            .arg(r.governing_ult_kg, 0, 'f', 2));
    }

    str_detail_label_->setText(QString(
        "Resin: %1\n"
        "Effective Props: Flex %2 MPa | Tens %3 MPa | E %4 MPa | HDT %5 C\n"
        "Print Visc: ~%6 mPa.s | Real-World Derating: %7% | Mode: %8\n"
        "Achieved SF: %9x (Target %10x)  |  Deflection: %11 mm\n"
        "\nCapacity @ %12 mm thickness (Safe / Breaking):\n"
        "  Bending:     %13 N (%14 kg)  /  %15 N (%16 kg)\n"
        "  Compression: %17 N (%18 kg)  /  %19 N (%20 kg)\n"
        "  Tension:     %21 N (%22 kg)  /  %23 N (%24 kg)\n"
        "\nAVX Thickness Curve (Safe Load):\n"
        "  %25mm: %26N (%27kg) | %28mm: %29N (%30kg)\n"
        "  %31mm: %32N (%33kg) | %34mm: %35N (%36kg)\n"
        "\nNote: %37")
        .arg(QString::fromStdString(r.effective_blend_summary))
        .arg(r.effective_flexural_mpa, 0, 'f', 1).arg(r.effective_tensile_mpa, 0, 'f', 1)
        .arg(r.effective_modulus_mpa, 0, 'f', 0).arg(r.effective_hdt_c, 0, 'f', 0)
        .arg(r.effective_viscosity_mpa_s, 0, 'f', 0)
        .arg(r.combined_derating_factor * 100.0f, 0, 'f', 0)
        .arg(QString::fromStdString(r.governing_mode_label))
        .arg(r.achieved_sf, 0, 'f', 2).arg(r.safety_factor_used, 0, 'f', 1)
        .arg(r.deflection_at_safe_mm, 0, 'f', 2)
        .arg(in.thickness_mm, 0, 'f', 1)
        .arg(r.safe_bending_n, 0, 'f', 1).arg(r.safe_bending_kg, 0, 'f', 2)
        .arg(r.ult_bending_n, 0, 'f', 1).arg(r.ult_bending_kg, 0, 'f', 2)
        .arg(r.safe_compression_n, 0, 'f', 1).arg(r.safe_compression_kg, 0, 'f', 2)
        .arg(r.ult_compression_n, 0, 'f', 1).arg(r.ult_compression_kg, 0, 'f', 2)
        .arg(r.safe_tension_n, 0, 'f', 1).arg(r.safe_tension_kg, 0, 'f', 2)
        .arg(r.ult_tension_n, 0, 'f', 1).arg(r.ult_tension_kg, 0, 'f', 2)
        .arg(r.curve_thickness_mm[0], 0, 'f', 1).arg(r.curve_safe_n[0], 0, 'f', 1).arg(r.curve_safe_kg[0], 0, 'f', 2)
        .arg(r.curve_thickness_mm[2], 0, 'f', 1).arg(r.curve_safe_n[2], 0, 'f', 1).arg(r.curve_safe_kg[2], 0, 'f', 2)
        .arg(r.curve_thickness_mm[5], 0, 'f', 1).arg(r.curve_safe_n[5], 0, 'f', 1).arg(r.curve_safe_kg[5], 0, 'f', 2)
        .arg(r.curve_thickness_mm[7], 0, 'f', 1).arg(r.curve_safe_n[7], 0, 'f', 1).arg(r.curve_safe_kg[7], 0, 'f', 2)
        .arg(QString::fromStdString(r.advice)));
}

void MainWindow::on_sup_room_temp_changed(double temp_c) {
    if (est_temp_spin_) {
        est_temp_spin_->blockSignals(true);
        est_temp_spin_->setValue(temp_c);
        est_temp_spin_->blockSignals(false);
    }
    update_exposure_estimate();
    update_support_thickness_estimate();
}

void MainWindow::update_support_thickness_estimate() {
    if (!sup_calc_result_label_ || !sup_resin_type_combo_ || !sup_room_temp_spin_) return;

    SupportThicknessInput in;
    in.resin_type = static_cast<ResinType>(std::clamp(sup_resin_type_combo_->currentIndex(), 0, 8));
    if (sup_creality_preset_combo_) {
        in.creality_preset = static_cast<CrealityResinPreset>(
            std::clamp(sup_creality_preset_combo_->currentIndex(), 0, kCrealityResinPresetCount - 1));
    }
    if (sup_blend_enable_cb_ && sup_blend_enable_cb_->isChecked()) {
        auto add_comp = [&](QComboBox* cb, QSpinBox* sp) {
            if (!cb || !sp || sp->value() <= 0) return;
            in.resin_blend.push_back({
                static_cast<CrealityResinPreset>(std::clamp(cb->currentIndex() + 1, 1, kCrealityResinPresetCount - 1)),
                static_cast<float>(sp->value())
            });
        };
        add_comp(sup_blend1_combo_, sup_blend1_pct_);
        add_comp(sup_blend2_combo_, sup_blend2_pct_);
        add_comp(sup_blend3_combo_, sup_blend3_pct_);
    }

    in.room_temp_c = static_cast<float>(sup_room_temp_spin_->value());
    if (sup_humidity_spin_) in.room_humidity_pct = static_cast<float>(sup_humidity_spin_->value());
    in.vat_film = sup_vat_film_combo_
        ? static_cast<VatFilmType>(std::clamp(sup_vat_film_combo_->currentIndex(), 0, 3))
        : VatFilmType::StandardFep;
    if (sup_fep_age_spin_)    in.fep_age_prints = sup_fep_age_spin_->value();
    if (sup_pigment_combo_)   in.pigment = static_cast<ResinPigment>(std::clamp(sup_pigment_combo_->currentIndex(), 0, 3));
    if (sup_cavity_combo_)    in.cavity_type = static_cast<ModelCavityType>(std::clamp(sup_cavity_combo_->currentIndex(), 0, 2));
    if (sup_tilt_spin_)       in.model_tilt_deg = static_cast<float>(sup_tilt_spin_->value());
    if (sup_exp_margin_spin_) in.exposure_margin_pct = static_cast<float>(sup_exp_margin_spin_->value());
    if (slice_lh_spin_)       in.layer_height_mm = static_cast<float>(slice_lh_spin_->value());
    if (slice_lift_spd_spin_) in.active_lift_speed_mm_m = static_cast<float>(slice_lift_spd_spin_->value());
    if (slice_loff_spin_)     in.active_light_off_s = static_cast<float>(slice_loff_spin_->value());
    if (est_density_spin_ && !sup_blend_enable_cb_->isChecked() &&
        (!sup_creality_preset_combo_ || sup_creality_preset_combo_->currentIndex() == 0)) {
        in.resin_density_g_ml = static_cast<float>(est_density_spin_->value());
    }

    // Auto-measure selected model (or first visible model) footprint, volume, height & existing pins
    QString model_tag = "Generic Medium Part (600 mm^2, 12 mL)";
    std::size_t current_pins = 0;
    const SceneObject* target = scene_.resolve_support_target(scene_.selected_id());
    if (target && !target->mesh.empty()) {
        AABB wb = target->world_aabb();
        Vec3 sz = wb.size();
        double det3 = std::fabs(static_cast<double>(target->world_matrix().determinant_3x3()));
        double vol_ml = (std::fabs(target->mesh.last_metrics.signed_volume_mm3) * det3) / 1000.0;
        in.model_footprint_mm2 = std::max(25.0f, sz.x * sz.y * 0.75f); // conservative peak cross-section
        in.model_volume_ml = std::max(0.5f, static_cast<float>(vol_ml));
        in.model_height_mm = std::max(5.0f, sz.z);
        current_pins = target->support_pins.size();
        model_tag = QString("%1 (%2x%3x%4 mm, %5 mL)")
            .arg(QString::fromStdString(target->name))
            .arg(sz.x, 0, 'f', 1).arg(sz.y, 0, 'f', 1).arg(sz.z, 0, 'f', 1)
            .arg(in.model_volume_ml, 0, 'f', 1);
    }

    last_sup_thick_est_ = estimate_support_thickness(in);
    const auto& e = last_sup_thick_est_;
    const auto& rs = e.recommended_settings;

    if (sup_risk_badge_) {
        switch (e.risk_level) {
        case SupportRiskLevel::Low:
            sup_risk_badge_->setText(QString("VAT-STICK RISK: LOW (%1x peel load)").arg(e.viscosity_peel_multiplier, 0, 'f', 2));
            sup_risk_badge_->setStyleSheet("padding: 4px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
            break;
        case SupportRiskLevel::Moderate:
            sup_risk_badge_->setText(QString("VAT-STICK RISK: MODERATE (%1x peel load)").arg(e.viscosity_peel_multiplier, 0, 'f', 2));
            sup_risk_badge_->setStyleSheet("padding: 4px; border-radius: 4px; background: #5c4b18; color: #ffe082; font-weight: bold;");
            break;
        case SupportRiskLevel::High:
            sup_risk_badge_->setText(QString("VAT-STICK RISK: HIGH SNAP RISK (%1x peel)").arg(e.viscosity_peel_multiplier, 0, 'f', 2));
            sup_risk_badge_->setStyleSheet("padding: 4px; border-radius: 4px; background: #7a3b14; color: #ffcc80; font-weight: bold;");
            break;
        case SupportRiskLevel::Critical:
            sup_risk_badge_->setText(QString("VAT-STICK RISK: CRITICAL (%1x peel!)").arg(e.viscosity_peel_multiplier, 0, 'f', 2));
            sup_risk_badge_->setStyleSheet("padding: 4px; border-radius: 4px; background: #7a1f1f; color: #ffcdd2; font-weight: bold;");
            break;
        }
    }

    QString pin_line = (current_pins > 0)
        ? QString("Pins: %1 placed (rec >= %2 for %3x SF | tip %4 N vs ~%5 N peel)")
              .arg(current_pins).arg(e.min_recommended_pins).arg(e.target_safety_factor, 0, 'f', 1)
              .arg(e.single_tip_capacity_n, 0, 'f', 1).arg(e.estimated_peel_force_n, 0, 'f', 1)
        : QString("Rec. Min Pins: >= %1 (%2x SF | tip %3 N vs ~%4 N peel)")
              .arg(e.min_recommended_pins).arg(e.target_safety_factor, 0, 'f', 1)
              .arg(e.single_tip_capacity_n, 0, 'f', 1).arg(e.estimated_peel_force_n, 0, 'f', 1);

    sup_calc_result_label_->setText(QString(
        "Resin: %1\n"
        "State @ %2 C: ~%3 mPa.s | Green %4 MPa | Density %5 g/mL\n"
        "Top Risk Driver: %6 | Model: %7\n"
        "Top Tip: %8 mm (Depth %9 mm) | Mid Shaft: %10 mm\n"
        "Foot: %11 mm | Brace: %12 mm | Density: %13% (Space %14 mm)\n"
        "Structure: %15%16\n"
        "%17\n"
        "Safe Lift: %18 mm @ %19 mm/min | Light-Off: %20 s\n"
        "AVX Temp Curve [14/18/22/26 C]: %21 / %22 / %23 / %24 mm\n"
        "Tip: %25")
        .arg(QString::fromStdString(e.effective_blend_summary))
        .arg(in.room_temp_c, 0, 'f', 0)
        .arg(e.effective_viscosity_mpa_s, 0, 'f', 0)
        .arg(e.effective_green_mpa, 0, 'f', 1)
        .arg(e.effective_density_g_ml, 0, 'f', 2)
        .arg(QString::fromStdString(e.dominant_risk_factor))
        .arg(model_tag)
        .arg(rs.top_diameter_mm, 0, 'f', 2)
        .arg(rs.contact_depth_mm, 0, 'f', 2)
        .arg(rs.mid_diameter_mm, 0, 'f', 2)
        .arg(rs.bottom_diameter_mm, 0, 'f', 2)
        .arg(rs.brace_diameter_mm, 0, 'f', 2)
        .arg(rs.density_percent, 0, 'f', 0)
        .arg(rs.min_spacing_mm, 0, 'f', 1)
        .arg(rs.cross_bracing ? "Cross-Bracing ON" : "Bracing optional")
        .arg(rs.add_raft ? " + Skate Raft ON" : "")
        .arg(pin_line)
        .arg(e.recommended_lift_height_mm, 0, 'f', 1)
        .arg(e.recommended_lift_speed_mm_m, 0, 'f', 0)
        .arg(e.recommended_light_off_s, 0, 'f', 1)
        .arg(e.curve_tip_diam_mm[0], 0, 'f', 2)
        .arg(e.curve_tip_diam_mm[2], 0, 'f', 2)
        .arg(e.curve_tip_diam_mm[4], 0, 'f', 2)
        .arg(e.curve_tip_diam_mm[6], 0, 'f', 2)
        .arg(QString::fromStdString(e.advice)));
}

void MainWindow::on_apply_support_thickness() {
    update_support_thickness_estimate();
    SupportSettings cur = read_support_settings();
    SupportSettings rec = last_sup_thick_est_.recommended_settings;
    // Preserve user's overhang angle & buildplate-only preference
    rec.overhang_angle_deg = cur.overhang_angle_deg;
    rec.touch_buildplate_only = cur.touch_buildplate_only;
    apply_support_settings_to_ui(rec);

    // If any selected model already has support pins, thicken them & rebuild immediately with Undo!
    std::vector<uint64_t> target_ids;
    for (uint64_t id : scene_.selected_ids()) {
        if (SceneObject* t = scene_.resolve_support_target(id)) {
            if (!t->support_pins.empty() &&
                std::find(target_ids.begin(), target_ids.end(), t->id) == target_ids.end()) {
                target_ids.push_back(t->id);
            }
        }
    }
    if (!target_ids.empty()) {
        scene_.push_undo_state("Apply Anti-Snap Support Thickness");
        std::size_t updated_pins = 0;
        for (uint64_t tid : target_ids) {
            if (auto* t = scene_.find(tid)) {
                apply_thickness_to_pins(t->support_pins, rec);
                updated_pins += t->support_pins.size();
                scene_.sync_support_mesh_for(tid, rec);
            }
        }
        refresh_all_ui();
        statusBar()->showMessage(
            QString("Applied anti-snap support thickness (tip %1 mm, shaft %2 mm) & rebuilt %3 existing pins.")
                .arg(rec.top_diameter_mm, 0, 'f', 2)
                .arg(rec.mid_diameter_mm, 0, 'f', 2)
                .arg(updated_pins),
            5500);
    } else {
        statusBar()->showMessage(
            QString("Applied anti-snap support thickness (tip %1 mm, shaft %2 mm, density %3%) — click '+ All (Auto Supports)' to generate.")
                .arg(rec.top_diameter_mm, 0, 'f', 2)
                .arg(rec.mid_diameter_mm, 0, 'f', 2)
                .arg(rec.density_percent, 0, 'f', 0),
            5500);
    }
}

void MainWindow::on_apply_support_safe_lift() {
    update_support_thickness_estimate();
    const auto& e = last_sup_thick_est_;
    if (slice_lift_h_spin_)       slice_lift_h_spin_->setValue(e.recommended_lift_height_mm);
    if (slice_bot_lift_h_spin_)   slice_bot_lift_h_spin_->setValue(std::min(14.0f, e.recommended_lift_height_mm + 1.0f));
    if (slice_lift_spd_spin_)     slice_lift_spd_spin_->setValue(e.recommended_lift_speed_mm_m);
    if (slice_bot_lift_spd_spin_) slice_bot_lift_spd_spin_->setValue(e.recommended_bot_lift_speed_m);
    if (slice_loff_spin_)         slice_loff_spin_->setValue(e.recommended_light_off_s);
    update_print_estimate();
    statusBar()->showMessage(
        QString("Applied anti-snap Halot R6 motion: Lift %1 mm @ %2 mm/min, Light-Off %3 s.")
            .arg(e.recommended_lift_height_mm, 0, 'f', 1)
            .arg(e.recommended_lift_speed_mm_m, 0, 'f', 0)
            .arg(e.recommended_light_off_s, 0, 'f', 1),
        5500);
}

void MainWindow::update_exposure_estimate() {
    if (!est_exposure_result_label_ || !est_resin_type_combo_) return;

    ResinExposureInput in;
    in.resin_type          = static_cast<ResinType>(std::clamp(est_resin_type_combo_->currentIndex(), 0, 8));
    if (est_creality_preset_combo_) {
        in.creality_preset = static_cast<CrealityResinPreset>(
            std::clamp(est_creality_preset_combo_->currentIndex(), 0, kCrealityResinPresetCount - 1));
    }
    in.resin_blend         = active_resin_blend();
    in.pigment             = static_cast<ResinPigment>(std::clamp(est_pigment_combo_->currentIndex(), 0, 3));
    if (in.resin_blend.empty() && in.creality_preset == CrealityResinPreset::GenericFromResinType) {
        in.resin_density_g_ml = static_cast<float>(est_density_spin_->value());
    }
    in.layer_height_mm     = slice_lh_spin_ ? static_cast<float>(slice_lh_spin_->value()) : 0.05f;
    in.ambient_temp_c      = static_cast<float>(est_temp_spin_->value());
    if (sup_humidity_spin_)   in.room_humidity_pct = static_cast<float>(sup_humidity_spin_->value());
    in.uv_intensity_mw_cm2 = static_cast<float>(est_uv_mw_spin_->value());
    if (sup_vat_film_combo_)  in.vat_film = static_cast<VatFilmType>(std::clamp(sup_vat_film_combo_->currentIndex(), 0, 3));
    if (sup_fep_age_spin_)    in.fep_age_prints = sup_fep_age_spin_->value();
    if (est_lcd_age_spin_)    in.lcd_age_hours = est_lcd_age_spin_->value();

    AABB sb = scene_.scene_bounds();
    if (sb.valid()) {
        Vec3 sz = sb.size();
        in.model_footprint_mm2 = sz.x * sz.y;
    }

    last_exposure_est_ = estimate_resin_exposure(in);
    const auto& e = last_exposure_est_;

    est_exposure_result_label_->setText(QString(
        "Resin: %1\n"
        "Fluid @ %2 C: ~%3 mPa.s | Density %4 g/mL | Eff UV %5 mW/cm^2\n"
        "Recommended @ %6 mm layer:\n"
        "  Normal Exposure: %7 s  |  Bottom: %8 s (%9 layers)\n"
        "  Light-Off Delay: %10 s  |  Lift: %11 mm @ %12 mm/min\n"
        "Jacobs Curve (AVX): Ec=%13 mJ/cm^2, Dp=%14 mm, Cd=%15 mm\n"
        "Curve [0.02/0.03/0.05/0.08/0.10mm]: %16 / %17 / %18 / %19 / %20 s\n"
        "Note: %21")
        .arg(QString::fromStdString(e.effective_blend_summary))
        .arg(in.ambient_temp_c, 0, 'f', 0)
        .arg(e.effective_viscosity_mpa_s, 0, 'f', 0)
        .arg(e.effective_density_g_ml, 0, 'f', 2)
        .arg(e.effective_uv_mw_cm2, 0, 'f', 2)
        .arg(in.layer_height_mm, 0, 'f', 3)
        .arg(e.recommended_normal_exposure_s, 0, 'f', 1)
        .arg(e.recommended_bottom_exposure_s, 0, 'f', 1)
        .arg(e.recommended_bottom_layers)
        .arg(e.recommended_light_off_s, 0, 'f', 1)
        .arg(e.recommended_lift_height_mm, 0, 'f', 1)
        .arg(e.recommended_lift_speed_mm_m, 0, 'f', 0)
        .arg(e.effective_ec_mj_cm2, 0, 'f', 2)
        .arg(e.effective_dp_mm, 0, 'f', 3)
        .arg(e.target_cure_depth_mm, 0, 'f', 3)
        .arg(e.curve_exposures_s[0], 0, 'f', 1)
        .arg(e.curve_exposures_s[1], 0, 'f', 1)
        .arg(e.curve_exposures_s[3], 0, 'f', 1)
        .arg(e.curve_exposures_s[6], 0, 'f', 1)
        .arg(e.curve_exposures_s[7], 0, 'f', 1)
        .arg(QString::fromStdString(e.advice)));
}

void MainWindow::on_apply_estimated_exposure() {
    update_exposure_estimate();
    const auto& e = last_exposure_est_;
    if (slice_exp_spin_)           slice_exp_spin_->setValue(e.recommended_normal_exposure_s);
    if (slice_bot_exp_spin_)       slice_bot_exp_spin_->setValue(e.recommended_bottom_exposure_s);
    if (slice_bot_layers_spin_)    slice_bot_layers_spin_->setValue(static_cast<int>(e.recommended_bottom_layers));
    if (slice_loff_spin_)          slice_loff_spin_->setValue(e.recommended_light_off_s);
    if (slice_lift_h_spin_)        slice_lift_h_spin_->setValue(e.recommended_lift_height_mm);
    if (slice_bot_lift_h_spin_)    slice_bot_lift_h_spin_->setValue(e.recommended_bot_lift_height_mm);
    if (slice_lift_spd_spin_)      slice_lift_spd_spin_->setValue(e.recommended_lift_speed_mm_m);
    if (slice_bot_lift_spd_spin_)  slice_bot_lift_spd_spin_->setValue(e.recommended_bot_lift_speed_m);
    if (slice_retract_spd_spin_)   slice_retract_spd_spin_->setValue(e.recommended_retract_speed_mm_m);
    update_print_estimate();
    statusBar()->showMessage(
        QString("Applied AVX resin exposure profile (%1 s normal, %2 s bottom, %3 s light-off) to Halot R6 slicer.")
            .arg(e.recommended_normal_exposure_s, 0, 'f', 1)
            .arg(e.recommended_bottom_exposure_s, 0, 'f', 1)
            .arg(e.recommended_light_off_s, 0, 'f', 1),
        5500);
}

void MainWindow::sync_inspector_from_selected() {
    updating_ui_ = true;
    auto sel = scene_.selected_objects();
    const SceneObject* obj = scene_.selected();
    if (!obj && !sel.empty()) obj = sel[0];
    bool has = (obj != nullptr);
    for (auto* sp : {pos_x_, pos_y_, pos_z_, rot_x_, rot_y_, rot_z_,
                     scl_x_, scl_y_, scl_z_, size_x_, size_y_, size_z_}) {
        sp->setEnabled(has);
    }
    lock_cb_->setEnabled(has);
    color_btn_->setEnabled(has);

    if (obj) {
        if (sel.size() > 1) {
            sel_name_label_->setText(QString("%1 objects selected (Primary: %2)")
                .arg(sel.size())
                .arg(QString::fromStdString(obj->name)));
        } else {
            sel_name_label_->setText(QString::fromStdString(obj->name));
        }

        pos_x_->setValue(obj->position.x);
        pos_y_->setValue(obj->position.y);
        pos_z_->setValue(obj->position.z);
        rot_x_->setValue(obj->rotation_deg.x);
        rot_y_->setValue(obj->rotation_deg.y);
        rot_z_->setValue(obj->rotation_deg.z);
        scl_x_->setValue(obj->scale.x);
        scl_y_->setValue(obj->scale.y);
        scl_z_->setValue(obj->scale.z);

        AABB wb = (sel.size() > 1) ? scene_.selection_bounds() : obj->world_aabb();
        Vec3 sz = wb.size();
        size_x_->setValue(sz.x);
        size_y_->setValue(sz.y);
        size_z_->setValue(sz.z);

        bool all_locked = true;
        for (const SceneObject* s : sel) {
            if (s && !s->locked) { all_locked = false; break; }
        }
        lock_cb_->setChecked(all_locked);

        QColor col = QColor::fromRgbF(obj->color[0], obj->color[1], obj->color[2]);
        color_btn_->setStyleSheet(QString("background-color: %1; color: #111; font-weight: bold;").arg(col.name()));

        if (sel.size() == 1) {
            // Update 3D print diagnostics for single selected object
            MeshDiagnostics d = obj->mesh.compute_diagnostics();
            double scale_vol_mul = std::fabs(static_cast<double>(obj->scale.x * obj->scale.y * obj->scale.z));
            double world_vol_cm3 = d.volume_cm3 * scale_vol_mul;
            double pla_g = world_vol_cm3 * 1.24;

            if (d.is_watertight && !d.inverted_winding) {
                diag_badge_label_->setText("WATERTIGHT / PRINTABLE");
                diag_badge_label_->setStyleSheet("padding: 5px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
            } else {
                diag_badge_label_->setText(d.inverted_winding ? "INVERTED NORMALS - USE REPAIR" : "NON-WATERTIGHT / OPEN EDGES");
                diag_badge_label_->setStyleSheet("padding: 5px; border-radius: 4px; background: #6b2b2b; color: #ffcdd2; font-weight: bold;");
            }

            diag_summary_label_->setText(QString(
                "Vertices: %1  |  Triangles: %2\n"
                "Dimensions: %3 x %4 x %5 mm\n"
                "Surface Area: %6 cm^2\n"
                "Volume: %7 cm^3  (~%8 g PLA @ 100%)\n"
                "Open Boundary Edges: %9\n"
                "Non-Manifold Edges: %10\n"
                "Degenerate Triangles: %11\n"
                "Mesh RAM: %12")
                .arg(d.vertex_count)
                .arg(d.triangle_count)
                .arg(sz.x, 0, 'f', 2).arg(sz.y, 0, 'f', 2).arg(sz.z, 0, 'f', 2)
                .arg(d.surface_area_mm2 / 100.0, 0, 'f', 2)
                .arg(world_vol_cm3, 0, 'f', 2)
                .arg(pla_g, 0, 'f', 1)
                .arg(d.open_boundary_edges)
                .arg(d.non_manifold_edges)
                .arg(d.degenerate_triangles)
                .arg(QString::fromStdString(MemoryBudget::format_bytes(obj->mesh.memory_bytes()))));
        } else {
            // Combined diagnostics for multi-selection
            std::size_t tot_v = 0, tot_t = 0;
            uint64_t tot_ram = 0;
            double tot_vol_cm3 = 0.0;
            bool all_ok = true;
            for (const SceneObject* s : sel) {
                if (!s) continue;
                MeshDiagnostics d = s->mesh.compute_diagnostics();
                tot_v += d.vertex_count;
                tot_t += d.triangle_count;
                tot_ram += s->mesh.memory_bytes();
                double mul = std::fabs(static_cast<double>(s->scale.x * s->scale.y * s->scale.z));
                tot_vol_cm3 += d.volume_cm3 * mul;
                if (!d.is_watertight || d.inverted_winding) all_ok = false;
            }
            diag_badge_label_->setText(all_ok
                ? QString("MULTI-SELECT (%1 WATERTIGHT)").arg(sel.size())
                : QString("MULTI-SELECT (%1 OBJECTS, CHECK MESHES)").arg(sel.size()));
            diag_badge_label_->setStyleSheet(all_ok
                ? "padding: 5px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;"
                : "padding: 5px; border-radius: 4px; background: #6b4b20; color: #ffe0b2; font-weight: bold;");
            diag_summary_label_->setText(QString(
                "Selected Objects: %1\n"
                "Total Vertices: %2  |  Triangles: %3\n"
                "Combined Bounds: %4 x %5 x %6 mm\n"
                "Combined Volume: %7 cm^3  (~%8 g PLA)\n"
                "Combined Mesh RAM: %9")
                .arg(sel.size())
                .arg(tot_v).arg(tot_t)
                .arg(sz.x, 0, 'f', 2).arg(sz.y, 0, 'f', 2).arg(sz.z, 0, 'f', 2)
                .arg(tot_vol_cm3, 0, 'f', 2).arg(tot_vol_cm3 * 1.24, 0, 'f', 1)
                .arg(QString::fromStdString(MemoryBudget::format_bytes(tot_ram))));
        }
    } else {
        sel_name_label_->setText("No selection");
        color_btn_->setStyleSheet("");
        diag_badge_label_->setText("No Object Selected");
        diag_badge_label_->setStyleSheet("padding: 5px; border-radius: 4px; background: #2c3340; font-weight: bold;");
        diag_summary_label_->setText("Select an object to inspect dimensions, volume, and watertightness.");
    }
    updating_ui_ = false;
    update_support_thickness_estimate();
}

void MainWindow::on_transform_spin_edited() {
    if (updating_ui_) return;
    SceneObject* primary = scene_.selected();
    if (!primary || primary->locked) return;

    std::vector<SceneObject*> targets;
    for (SceneObject* o : scene_.selected_objects()) {
        if (o && !o->locked) targets.push_back(o);
    }
    if (targets.empty()) return;

    Vec3 new_pos{static_cast<float>(pos_x_->value()),
                 static_cast<float>(pos_y_->value()),
                 static_cast<float>(pos_z_->value())};
    Vec3 new_rot{static_cast<float>(rot_x_->value()),
                 static_cast<float>(rot_y_->value()),
                 static_cast<float>(rot_z_->value())};
    Vec3 new_scl{static_cast<float>(scl_x_->value()),
                 static_cast<float>(scl_y_->value()),
                 static_cast<float>(scl_z_->value())};

    if (uniform_scale_cb_->isChecked()) {
        auto* src = qobject_cast<QDoubleSpinBox*>(sender());
        if (src == scl_x_ || src == scl_y_ || src == scl_z_) {
            float v = static_cast<float>(src->value());
            new_scl = {v, v, v};
            updating_ui_ = true;
            if (src != scl_x_) scl_x_->setValue(v);
            if (src != scl_y_) scl_y_->setValue(v);
            if (src != scl_z_) scl_z_->setValue(v);
            updating_ui_ = false;
        }
    }

    Vec3 d_pos = new_pos - primary->position;
    Vec3 d_rot = new_rot - primary->rotation_deg;
    Vec3 r_scl{
        (std::fabs(primary->scale.x) > 1e-5f) ? (new_scl.x / primary->scale.x) : 1.0f,
        (std::fabs(primary->scale.y) > 1e-5f) ? (new_scl.y / primary->scale.y) : 1.0f,
        (std::fabs(primary->scale.z) > 1e-5f) ? (new_scl.z / primary->scale.z) : 1.0f
    };

    // Coalesce rapid live-typing transform spinbox edits within 800 ms into a single Undo entry
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    const std::string undo_lbl = (targets.size() == 1)
        ? ("Transform " + primary->name)
        : ("Transform " + std::to_string(targets.size()) + " objects");
    if (!scene_.can_undo() || scene_.undo_label() != undo_lbl || (now_ms - last_transform_undo_ms_) > 800) {
        scene_.push_undo_state(undo_lbl);
        last_transform_undo_ms_ = now_ms;
    }

    if (targets.size() == 1) {
        primary->position = new_pos;
        primary->rotation_deg = new_rot;
        primary->scale = new_scl;
        if (std::fabs(d_pos.x) > 1e-5f || std::fabs(d_pos.y) > 1e-5f) {
            scene_.translate_supports_xy(primary->id, d_pos.x, d_pos.y);
        }
    } else {
        for (SceneObject* o : targets) {
            o->position += d_pos;
            o->rotation_deg += d_rot;
            o->scale.x = std::clamp(o->scale.x * r_scl.x, 0.0001f, 10000.0f);
            o->scale.y = std::clamp(o->scale.y * r_scl.y, 0.0001f, 10000.0f);
            o->scale.z = std::clamp(o->scale.z * r_scl.z, 0.0001f, 10000.0f);
            if (std::fabs(d_pos.x) > 1e-5f || std::fabs(d_pos.y) > 1e-5f) {
                scene_.translate_supports_xy(o->id, d_pos.x, d_pos.y);
            }
        }
    }

    // Refresh Size (mm) spinboxes without clobbering cursor in the active Pos/Rot/Scale spinbox
    updating_ui_ = true;
    AABB wb = (scene_.selection_count() > 1) ? scene_.selection_bounds() : primary->world_aabb();
    if (wb.valid()) {
        Vec3 sz = wb.size();
        size_x_->setValue(sz.x);
        size_y_->setValue(sz.y);
        size_z_->setValue(sz.z);
    }
    updating_ui_ = false;

    update_print_estimate();
    viewport_->update();
}

void MainWindow::on_size_mm_spin_edited() {
    if (updating_ui_) return;
    std::vector<SceneObject*> targets;
    AABB group_wb;
    for (SceneObject* o : scene_.selected_objects()) {
        if (o && !o->locked && !o->mesh.empty()) {
            targets.push_back(o);
            group_wb.expand(o->world_aabb());
        }
    }
    if (targets.empty() || !group_wb.valid()) return;

    auto* src = qobject_cast<QDoubleSpinBox*>(sender());
    int axis = (src == size_x_) ? 0 : ((src == size_y_) ? 1 : 2);
    float target_mm = static_cast<float>(src->value());
    bool uniform = uniform_scale_cb_->isChecked();

    if (targets.size() == 1) {
        scene_.push_undo_state("Resize " + targets[0]->name + " (mm)");
        if (targets[0]->scale_to_size_mm(axis, target_mm, uniform)) {
            sync_inspector_from_selected();
            update_print_estimate();
            viewport_->update();
        }
        return;
    }

    Vec3 cur = group_wb.size();
    float cur_axis = (axis == 0) ? cur.x : (axis == 1 ? cur.y : cur.z);
    if (cur_axis < 1e-5f || target_mm < 0.05f) return;
    float ratio = target_mm / cur_axis;
    Vec3 pivot = group_wb.center();

    scene_.push_undo_state("Resize " + std::to_string(targets.size()) + " objects (mm)");
    for (SceneObject* o : targets) {
        Vec3 rel = o->position - pivot;
        if (uniform) {
            o->scale.x = std::clamp(o->scale.x * ratio, 0.0001f, 10000.0f);
            o->scale.y = std::clamp(o->scale.y * ratio, 0.0001f, 10000.0f);
            o->scale.z = std::clamp(o->scale.z * ratio, 0.0001f, 10000.0f);
            o->position = pivot + rel * ratio;
        } else {
            if (axis == 0) { o->scale.x = std::clamp(o->scale.x * ratio, 0.0001f, 10000.0f); rel.x *= ratio; }
            else if (axis == 1) { o->scale.y = std::clamp(o->scale.y * ratio, 0.0001f, 10000.0f); rel.y *= ratio; }
            else { o->scale.z = std::clamp(o->scale.z * ratio, 0.0001f, 10000.0f); rel.z *= ratio; }
            o->position = pivot + rel;
        }
    }
    sync_inspector_from_selected();
    update_print_estimate();
    viewport_->update();
}

void MainWindow::on_outliner_selection_changed() {
    if (updating_ui_ || !outliner_tree_) return;
    auto items = outliner_tree_->selectedItems();
    std::vector<uint64_t> ids;
    ids.reserve(static_cast<std::size_t>(items.size()) * 2);

    auto append_unique = [&](uint64_t oid) {
        if (oid != 0 && std::find(ids.begin(), ids.end(), oid) == ids.end()) {
            ids.push_back(oid);
        }
    };

    for (QTreeWidgetItem* it : items) {
        uint64_t raw_id = static_cast<uint64_t>(it->data(0, kOutlinerRoleId).toULongLong());
        if (it->data(0, kOutlinerRoleIsGroup).toBool()) {
            for (uint64_t mid : scene_.group_member_ids(raw_id)) {
                append_unique(mid);
            }
        } else {
            append_unique(raw_id);
        }
    }

    uint64_t primary_id = 0;
    if (QTreeWidgetItem* cur = outliner_tree_->currentItem(); cur && cur->isSelected()) {
        uint64_t raw_id = static_cast<uint64_t>(cur->data(0, kOutlinerRoleId).toULongLong());
        if (cur->data(0, kOutlinerRoleIsGroup).toBool()) {
            auto mems = scene_.group_member_ids(raw_id);
            if (!mems.empty()) primary_id = mems.front();
        } else {
            primary_id = raw_id;
        }
    }
    scene_.set_selected_ids(ids, primary_id);

    // Update Outliner labels in-place (preserves Shift+Click anchor, scroll offset & focus)
    updating_ui_ = true;
    auto refresh_obj_label = [&](QTreeWidgetItem* it) {
        if (!it || it->data(0, kOutlinerRoleIsGroup).toBool()) return;
        uint64_t oid = static_cast<uint64_t>(it->data(0, kOutlinerRoleId).toULongLong());
        if (const SceneObject* obj = scene_.find(oid)) {
            QString tag;
            if (obj->id == scene_.selected_id()) tag = " [A]";
            else if (obj->id == scene_.secondary_id()) tag = " [B]";
            else if (scene_.is_selected(obj->id)) tag = " [*]";
            it->setText(0, QString("%1 (%2 tris)%3")
                               .arg(QString::fromStdString(obj->name))
                               .arg(obj->mesh.triangle_count())
                               .arg(tag));
        }
    };
    for (int i = 0; i < outliner_tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* top = outliner_tree_->topLevelItem(i);
        if (top->data(0, kOutlinerRoleIsGroup).toBool()) {
            for (int c = 0; c < top->childCount(); ++c) {
                refresh_obj_label(top->child(c));
            }
        } else {
            refresh_obj_label(top);
        }
    }
    const SceneObject* a = scene_.selected();
    const SceneObject* b = scene_.secondary();
    csg_a_label_->setText(QString("A (Primary): %1").arg(a ? QString::fromStdString(a->name) : "—"));
    csg_b_label_->setText(QString("B (Shift+Click): %1").arg(b ? QString::fromStdString(b->name) : "—"));
    status_tris_label_->setText(QString("Objects: %1 (Sel: %2) | Tris: %3 | Verts: %4")
        .arg(scene_.objects().size())
        .arg(scene_.selection_count())
        .arg(scene_.total_triangles())
        .arg(scene_.total_vertices()));
    updating_ui_ = false;

    sync_inspector_from_selected();
    viewport_->update();
}

void MainWindow::on_outliner_item_changed(QTreeWidgetItem* item, int column) {
    if (updating_ui_ || !item || column != 0) return;
    uint64_t id = static_cast<uint64_t>(item->data(0, kOutlinerRoleId).toULongLong());
    bool vis = (item->checkState(0) == Qt::Checked);

    if (item->data(0, kOutlinerRoleIsGroup).toBool()) {
        if (scene_.set_group_visible(id, vis, false)) {
            updating_ui_ = true;
            for (int c = 0; c < item->childCount(); ++c) {
                item->child(c)->setCheckState(0, vis ? Qt::Checked : Qt::Unchecked);
            }
            updating_ui_ = false;
            update_print_estimate();
            viewport_->update();
        }
        return;
    }

    if (auto* obj = scene_.find(id)) {
        obj->visible = vis;
        if (QTreeWidgetItem* parent = item->parent();
            parent && parent->data(0, kOutlinerRoleIsGroup).toBool()) {
            uint64_t gid = static_cast<uint64_t>(parent->data(0, kOutlinerRoleId).toULongLong());
            bool any_vis = false;
            for (int c = 0; c < parent->childCount(); ++c) {
                if (parent->child(c)->checkState(0) == Qt::Checked) { any_vis = true; break; }
            }
            if (SceneGroup* g = scene_.find_group(gid)) g->visible = any_vis;
            updating_ui_ = true;
            parent->setCheckState(0, any_vis ? Qt::Checked : Qt::Unchecked);
            updating_ui_ = false;
        }
        update_print_estimate();
        viewport_->update();
    }
}

void MainWindow::on_outliner_reordered() {
    if (updating_ui_ || !outliner_tree_) return;

    std::vector<uint64_t> ordered_group_ids;
    std::vector<uint64_t> ordered_object_ids;
    std::vector<std::pair<uint64_t, uint64_t>> assignments;

    // Walk the tree after Qt's InternalMove drop, flattening any accidentally nested groups
    std::function<void(QTreeWidgetItem*, uint64_t)> collect_item = [&](QTreeWidgetItem* item, uint64_t active_gid) {
        if (!item) return;
        uint64_t raw_id = static_cast<uint64_t>(item->data(0, kOutlinerRoleId).toULongLong());
        if (item->data(0, kOutlinerRoleIsGroup).toBool()) {
            ordered_group_ids.push_back(raw_id);
            for (int c = 0; c < item->childCount(); ++c) {
                collect_item(item->child(c), raw_id);
            }
        } else {
            ordered_object_ids.push_back(raw_id);
            assignments.emplace_back(raw_id, active_gid);
            // In case an object somehow gained children, recover them at the same group level
            for (int c = 0; c < item->childCount(); ++c) {
                collect_item(item->child(c), active_gid);
            }
        }
    };

    for (int i = 0; i < outliner_tree_->topLevelItemCount(); ++i) {
        collect_item(outliner_tree_->topLevelItem(i), 0);
    }

    if (scene_.reorder_from_outliner(ordered_object_ids, assignments, ordered_group_ids, true)) {
        statusBar()->showMessage("Updated Scene Outliner order & grouping.", 2500);
    }
    refresh_all_ui();
}

void MainWindow::on_outliner_context_menu(const QPoint& pos) {
    if (!outliner_tree_) return;
    QTreeWidgetItem* item = outliner_tree_->itemAt(pos);
    QMenu menu(this);

    if (item && item->data(0, kOutlinerRoleIsGroup).toBool()) {
        uint64_t gid = static_cast<uint64_t>(item->data(0, kOutlinerRoleId).toULongLong());
        menu.addAction("Select All Group Members", this, [this, gid]() {
            scene_.select_group(gid, false);
            refresh_all_ui();
        });
        menu.addAction("Save Group As (.stl / .obj)...", this, [this, gid]() {
            scene_.select_group(gid, false);
            refresh_all_ui();
            on_save_selected_as();
        });
        menu.addAction("Rename Group...", this, [this, gid]() {
            const SceneGroup* g = scene_.find_group(gid);
            if (!g) return;
            bool ok = false;
            QString next = QInputDialog::getText(this, "Rename Group", "Group Name:", QLineEdit::Normal,
                                                 QString::fromStdString(g->name), &ok);
            if (ok && !next.trimmed().isEmpty()) {
                scene_.rename_group(gid, next.trimmed().toStdString(), true);
                refresh_all_ui();
            }
        });
        menu.addAction("Ungroup", this, [this, gid]() {
            if (scene_.ungroup(gid, true)) {
                refresh_all_ui();
                statusBar()->showMessage("Ungrouped items.", 3000);
            }
        });
        menu.addSeparator();
        menu.addAction("Move Group Up", this, [this, gid]() {
            if (scene_.move_group_in_order(gid, -1, true)) refresh_all_ui();
        });
        menu.addAction("Move Group Down", this, [this, gid]() {
            if (scene_.move_group_in_order(gid, +1, true)) refresh_all_ui();
        });
    } else if (item) {
        uint64_t oid = static_cast<uint64_t>(item->data(0, kOutlinerRoleId).toULongLong());
        const SceneObject* obj = scene_.find(oid);
        menu.addAction("Group Selected (Ctrl+G)", this, &MainWindow::on_group_selected);
        if (obj && obj->group_id != 0) {
            menu.addAction("Remove from Group", this, [this, oid]() {
                if (scene_.assign_object_to_group(oid, 0, true)) {
                    refresh_all_ui();
                    statusBar()->showMessage("Removed item from group.", 3000);
                }
            });
            uint64_t gid = obj->group_id;
            menu.addAction("Select Whole Group", this, [this, gid]() {
                scene_.select_group(gid, false);
                refresh_all_ui();
            });
        }
        if (!scene_.groups().empty()) {
            QMenu* move_to = menu.addMenu("Move to Group");
            for (const auto& grp : scene_.groups()) {
                uint64_t target_gid = grp.id;
                move_to->addAction(QString::fromStdString(grp.name), this, [this, oid, target_gid]() {
                    if (scene_.assign_object_to_group(oid, target_gid, true)) {
                        refresh_all_ui();
                    }
                });
            }
        }
        menu.addSeparator();
        menu.addAction("Move Up", this, [this, oid]() {
            if (scene_.move_object_in_order(oid, -1, true)) refresh_all_ui();
        });
        menu.addAction("Move Down", this, [this, oid]() {
            if (scene_.move_object_in_order(oid, +1, true)) refresh_all_ui();
        });
        menu.addSeparator();
        menu.addAction("Save Selected As (.stl / .obj)...", this, [this, oid]() {
            if (!scene_.is_selected(oid)) {
                scene_.set_selected(oid);
                refresh_all_ui();
            }
            on_save_selected_as();
        });
        menu.addAction("Rename...", this, &MainWindow::on_rename_selected);
        menu.addAction("Duplicate", this, &MainWindow::on_duplicate);
        menu.addAction("Delete", this, &MainWindow::on_delete);
    } else {
        menu.addAction("Group Selected (Ctrl+G)", this, &MainWindow::on_group_selected);
        menu.addAction("Ungroup Selected (Ctrl+Shift+G)", this, &MainWindow::on_ungroup_selected);
        menu.addAction("Select All", this, &MainWindow::on_select_all);
    }

    menu.exec(outliner_tree_->viewport()->mapToGlobal(pos));
}

void MainWindow::on_outliner_item_expanded(QTreeWidgetItem* item) {
    if (updating_ui_ || !item || !item->data(0, kOutlinerRoleIsGroup).toBool()) return;
    uint64_t gid = static_cast<uint64_t>(item->data(0, kOutlinerRoleId).toULongLong());
    if (SceneGroup* g = scene_.find_group(gid)) g->collapsed = false;
}

void MainWindow::on_outliner_item_collapsed(QTreeWidgetItem* item) {
    if (updating_ui_ || !item || !item->data(0, kOutlinerRoleIsGroup).toBool()) return;
    uint64_t gid = static_cast<uint64_t>(item->data(0, kOutlinerRoleId).toULongLong());
    if (SceneGroup* g = scene_.find_group(gid)) g->collapsed = true;
}

void MainWindow::update_hardware_monitor() {
    const auto& mb = MemoryBudget::instance();
    SystemMemSnapshot sys = MemoryBudget::query_system_memory();

    const GpuDeviceInfo vk_gpu = GpuComputeEngine::instance().device_info();
    hw_cpu_label_->setText(QString("CPU: %1 (%2 threads)\nActive ISA: %3 | AVX2=%4 FMA=%5 AVX1=%6 SSE4.2=%7")
        .arg(QString::fromStdString(cpu_info_.brand))
        .arg(cpu_info_.logical_cores)
        .arg(QString::fromUtf8(isa_level_name(active_isa_level())))
        .arg(cpu_info_.has_avx2 ? "ON" : "OFF")
        .arg(cpu_info_.has_fma ? "ON" : "OFF")
        .arg(cpu_info_.has_avx ? "ON" : "OFF")
        .arg(cpu_info_.has_sse42 ? "ON" : "OFF"));

    hw_gpu_label_->setText(QString("GL: %1\nCompute: %2 (%3 VRAM)")
        .arg(viewport_->gl_renderer_info())
        .arg(QString::fromStdString(vk_gpu.name))
        .arg(QString::fromStdString(MemoryBudget::format_bytes(vk_gpu.vram_bytes))));
    hw_wayland_label_->setText(QString("Platform: %1 (Wayland)")
        .arg(QGuiApplication::platformName()));

    uint64_t tracked = mb.total_tracked_bytes();
    uint64_t ceiling = mb.app_ceiling_bytes();
    int permille = ceiling > 0 ? static_cast<int>(std::min<uint64_t>(1000, (tracked * 1000ULL) / ceiling)) : 0;
    ram_bar_->setValue(permille);
    ram_bar_->setFormat(QString("App Budget: %1 / %2 (%3%)")
        .arg(QString::fromStdString(MemoryBudget::format_bytes(tracked)))
        .arg(QString::fromStdString(MemoryBudget::format_bytes(ceiling)))
        .arg(permille / 10.0, 0, 'f', 1));

    hw_ram_label_->setText(QString(
        "Meshes: %1 | Est. GPU VBO: %2 | Undo Stack: %3\n"
        "Process RSS: %4 | Host RAM Avail: %5 / %6")
        .arg(QString::fromStdString(MemoryBudget::format_bytes(mb.mesh_bytes())))
        .arg(QString::fromStdString(MemoryBudget::format_bytes(mb.gpu_bytes())))
        .arg(QString::fromStdString(MemoryBudget::format_bytes(mb.undo_bytes())))
        .arg(QString::fromStdString(MemoryBudget::format_bytes(sys.process_rss_bytes)))
        .arg(QString::fromStdString(MemoryBudget::format_bytes(sys.available_ram_bytes)))
        .arg(QString::fromStdString(MemoryBudget::format_bytes(sys.total_ram_bytes))));

    status_ram_label_->setText(QString("RAM: %1 RSS | Avail %2")
        .arg(QString::fromStdString(MemoryBudget::format_bytes(sys.process_rss_bytes)))
        .arg(QString::fromStdString(MemoryBudget::format_bytes(sys.available_ram_bytes))));
}

} // namespace sandyr6
