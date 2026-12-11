#include "companion_window.hpp"
#include "core/memory_budget.hpp"

#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPixmap>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace halot {

namespace {
QString fmt_duration(uint32_t sec) {
    const uint32_t h = sec / 3600;
    const uint32_t m = (sec % 3600) / 60;
    const uint32_t s = sec % 60;
    if (h > 0) return QString("%1h %2m %3s").arg(h).arg(m, 2, 10, QChar('0')).arg(s, 2, 10, QChar('0'));
    return QString("%1m %2s").arg(m).arg(s, 2, 10, QChar('0'));
}

QImage rgb565_to_qimage(const std::vector<uint16_t>& rgb565, int w, int h) {
    if (w <= 0 || h <= 0 || rgb565.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h)) {
        return {};
    }
    QImage img(w, h, QImage::Format_RGB888);
    for (int y = 0; y < h; ++y) {
        uchar* row = img.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const uint16_t c = rgb565[static_cast<std::size_t>(y) * w + x];
            row[x * 3 + 0] = static_cast<uchar>(((c >> 11) & 0x1Fu) * 255u / 31u);
            row[x * 3 + 1] = static_cast<uchar>(((c >> 5) & 0x3Fu) * 255u / 63u);
            row[x * 3 + 2] = static_cast<uchar>((c & 0x1Fu) * 255u / 31u);
        }
    }
    return img;
}

QDoubleSpinBox* make_dspin(double lo, double hi, double step, int dec, const QString& suf) {
    auto* sp = new QDoubleSpinBox();
    sp->setRange(lo, hi);
    sp->setSingleStep(step);
    sp->setDecimals(dec);
    sp->setSuffix(suf);
    return sp;
}
} // namespace

CompanionWindow::CompanionWindow(QWidget* parent)
    : QMainWindow(parent)
{
    setWindowTitle("Halot R6 Offline WiFi Companion — STL-CLO v0.4-r1 (.cxdlpv4 Viewer & Local Control)");
    resize(1340, 840);
    setAcceptDrops(true);
    setup_dark_theme();

    wifi_ = new HalotWifiClient(this);
    simulator_ = new HalotR6SimulatorServer(this);
    play_timer_ = new QTimer(this);
    play_timer_->setInterval(90);

    connect(play_timer_, &QTimer::timeout, this, &CompanionWindow::on_play_tick);
    connect(wifi_, &HalotWifiClient::connection_changed, this, &CompanionWindow::on_connection_changed);
    connect(wifi_, &HalotWifiClient::status_updated, this, &CompanionWindow::on_status_updated);
    connect(wifi_, &HalotWifiClient::file_list_updated, this, &CompanionWindow::on_file_list_updated);
    connect(wifi_, &HalotWifiClient::printer_discovered, this, &CompanionWindow::on_printer_discovered);
    connect(wifi_, &HalotWifiClient::discovery_finished, this, &CompanionWindow::on_discovery_finished);
    connect(wifi_, &HalotWifiClient::upload_progress, this, &CompanionWindow::on_upload_progress);
    connect(wifi_, &HalotWifiClient::upload_finished, this, &CompanionWindow::on_upload_finished);
    connect(wifi_, &HalotWifiClient::protocol_log, this, &CompanionWindow::on_protocol_log);
    connect(wifi_, &HalotWifiClient::error_message, this, [this](const QString& m) {
        statusBar()->showMessage("Error: " + m, 6000);
    });
    connect(simulator_, &HalotR6SimulatorServer::log_message, this, [this](const QString& m) {
        on_protocol_log("SIM", m);
    });

    setup_menus();
    setup_ui();
    load_settings();
    update_control_enabled_states(false);

    statusBar()->showMessage("Ready — 100% Offline Local WiFi Mode (Zero Cloud). Drop or Open any .cxdlpv4 file.");
}

void CompanionWindow::setup_dark_theme() {
    setStyleSheet(R"(
        QMainWindow, QWidget { background-color: #191d24; color: #dde4ef; font-size: 12px; }
        QGroupBox {
            border: 1px solid #303846; border-radius: 5px; margin-top: 8px;
            padding-top: 10px; font-weight: bold; color: #9ec4f0;
        }
        QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; }
        QPushButton {
            background-color: #293240; border: 1px solid #3c485a; border-radius: 4px;
            padding: 5px 10px; color: #e6edf7;
        }
        QPushButton:hover { background-color: #344154; border-color: #5c7fa8; }
        QPushButton:disabled { background-color: #20252e; color: #677282; border-color: #282f3a; }
        QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit, QTableWidget {
            background-color: #12161c; border: 1px solid #303846; border-radius: 3px;
            padding: 3px 6px; color: #e6edf7;
        }
        QTabWidget::pane { border: 1px solid #303846; border-radius: 4px; }
        QTabBar::tab {
            background: #232a35; color: #b5c2d6; padding: 6px 12px; border-top-left-radius: 4px;
            border-top-right-radius: 4px; margin-right: 2px;
        }
        QTabBar::tab:selected { background: #2f3b4d; color: #ffffff; font-weight: bold; }
        QProgressBar {
            border: 1px solid #303846; border-radius: 4px; text-align: center; background: #12161c;
        }
        QProgressBar::chunk { background-color: #2e8b57; border-radius: 3px; }
    )");
}

void CompanionWindow::setup_menus() {
    auto* fm = menuBar()->addMenu("&File");
    auto* act_open = fm->addAction("Open .cxdlpv4 File...", QKeySequence::Open);
    connect(act_open, &QAction::triggered, this, &CompanionWindow::on_open_cxdlpv4);
    auto* act_patch = fm->addAction("Save Patched .cxdlpv4...", QKeySequence::SaveAs);
    connect(act_patch, &QAction::triggered, this, &CompanionWindow::on_save_patched_cxdlpv4);
    fm->addSeparator();
    auto* act_quit = fm->addAction("Quit", QKeySequence::Quit);
    connect(act_quit, &QAction::triggered, this, &QWidget::close);

    auto* pm = menuBar()->addMenu("&Printer (Local WiFi)");
    auto* act_scan = pm->addAction("Scan Local WiFi LAN (:18188)");
    connect(act_scan, &QAction::triggered, this, &CompanionWindow::on_scan_wifi);
    auto* act_conn = pm->addAction("Connect / Disconnect");
    connect(act_conn, &QAction::triggered, this, &CompanionWindow::on_connect_toggle);
}

void CompanionWindow::setup_ui() {
    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setSpacing(8);

    // 1. Top Local WiFi Connection Bar
    auto* conn_box = new QGroupBox("Offline Local WiFi Connection — Creality Halot R6 (ws://<LAN-IP>:18188)");
    auto* conn_lay = new QHBoxLayout(conn_box);

    offline_badge_ = new QLabel("100% OFFLINE LAN");
    offline_badge_->setStyleSheet("padding: 4px 8px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");

    strict_lan_cb_ = new QCheckBox("Strict LAN-Only");
    strict_lan_cb_->setChecked(true);
    strict_lan_cb_->setToolTip("Blocks any non-RFC1918 / public internet host so zero traffic can ever leave your local WiFi");
    connect(strict_lan_cb_, &QCheckBox::toggled, this, [this](bool on) {
        wifi_->set_strict_offline_lan_only(on);
    });

    scan_btn_ = new QPushButton("Scan WiFi");
    scan_btn_->setStyleSheet("background-color: #2c5b7c; font-weight: bold;");
    connect(scan_btn_, &QPushButton::clicked, this, &CompanionWindow::on_scan_wifi);

    discovered_combo_ = new QComboBox();
    discovered_combo_->setMinimumWidth(160);
    discovered_combo_->addItem("Discovered Printers...");
    connect(discovered_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &CompanionWindow::on_discovered_combo_changed);

    ip_edit_ = new QLineEdit("192.168.1.100");
    ip_edit_->setMaximumWidth(135);
    ip_edit_->setPlaceholderText("192.168.x.x");

    port_spin_ = new QSpinBox();
    port_spin_->setRange(1, 65535);
    port_spin_->setValue(18188);
    port_spin_->setMaximumWidth(75);

    pass_edit_ = new QLineEdit();
    pass_edit_->setEchoMode(QLineEdit::Password);
    pass_edit_->setPlaceholderText("PIN / Password (optional)");
    pass_edit_->setMaximumWidth(145);

    connect_btn_ = new QPushButton("Connect");
    connect_btn_->setStyleSheet("background-color: #2b7a4b; font-weight: bold; padding: 5px 14px;");
    connect(connect_btn_, &QPushButton::clicked, this, &CompanionWindow::on_connect_toggle);

    sim_btn_ = new QPushButton("Virtual Sim");
    sim_btn_->setCheckable(true);
    sim_btn_->setToolTip("Start built-in 127.0.0.1 virtual Halot R6 simulator to test controls & uploads 100% offline");
    sim_btn_->setStyleSheet("QPushButton:checked { background-color: #5c4b7a; border-color: #b79ced; font-weight: bold; }");
    connect(sim_btn_, &QPushButton::toggled, this, &CompanionWindow::on_simulator_toggle);

    conn_lay->addWidget(offline_badge_);
    conn_lay->addWidget(strict_lan_cb_);
    conn_lay->addWidget(scan_btn_);
    conn_lay->addWidget(discovered_combo_);
    conn_lay->addWidget(new QLabel("IP:"));
    conn_lay->addWidget(ip_edit_);
    conn_lay->addWidget(new QLabel("Port:"));
    conn_lay->addWidget(port_spin_);
    conn_lay->addWidget(pass_edit_);
    conn_lay->addWidget(connect_btn_);
    conn_lay->addWidget(sim_btn_);
    root->addWidget(conn_box);

    // 2. Main Split Workspace: Left (.cxdlpv4 Viewer & Patcher) | Right (WiFi Control & Files)
    auto* splitter = new QSplitter(Qt::Horizontal);

    // --- LEFT PANEL: .cxdlpv4 File Opener, Layer Scrubber & Patcher ---
    auto* left_w = new QWidget();
    auto* left_lay = new QVBoxLayout(left_w);
    left_lay->setContentsMargins(0, 0, 4, 0);

    auto* doc_head_row = new QHBoxLayout();
    auto* b_open = new QPushButton("Open .cxdlpv4 File...");
    b_open->setStyleSheet("background-color: #2c6aa0; font-weight: bold; padding: 6px 12px;");
    connect(b_open, &QPushButton::clicked, this, &CompanionWindow::on_open_cxdlpv4);
    file_title_label_ = new QLabel("No .cxdlpv4 loaded (drag & drop or click Open)");
    file_title_label_->setStyleSheet("font-weight: bold; color: #cfe2fa;");
    crc_badge_ = new QLabel("NO FILE");
    crc_badge_->setStyleSheet("padding: 3px 8px; border-radius: 4px; background: #2c3340; font-weight: bold;");
    doc_head_row->addWidget(b_open);
    doc_head_row->addWidget(file_title_label_, 1);
    doc_head_row->addWidget(crc_badge_);
    left_lay->addLayout(doc_head_row);

    // Metadata + Thumbnail row
    auto* meta_box = new QGroupBox(".cxdlpv4 Slice Summary & Embedded Touchscreen Preview");
    auto* meta_row = new QHBoxLayout(meta_box);
    thumb_label_ = new QLabel("Preview\n300x300");
    thumb_label_->setFixedSize(128, 128);
    thumb_label_->setAlignment(Qt::AlignCenter);
    thumb_label_->setStyleSheet("background: #0d1015; border: 1px solid #303846; border-radius: 4px;");
    file_meta_label_ = new QLabel("Open any Creality Halot R6 .cxdlpv4 file to inspect layers, verify CRC-32/IEEE0,\n"
                                  "scan peak vat-peel area, tweak exposures offline, or send directly over WiFi.");
    file_meta_label_->setWordWrap(true);
    meta_row->addWidget(thumb_label_);
    meta_row->addWidget(file_meta_label_, 1);
    left_lay->addWidget(meta_box);

    // Interactive Layer Preview Canvas + Scrubber
    auto* layer_box = new QGroupBox("UV Layer Mask Inspector (1620 x 2560 Monochrome LCD)");
    auto* layer_v = new QVBoxLayout(layer_box);

    layer_canvas_ = new QLabel("UV Layer Preview");
    layer_canvas_->setMinimumHeight(240);
    layer_canvas_->setAlignment(Qt::AlignCenter);
    layer_canvas_->setStyleSheet("background: #080a0e; border: 1px solid #303846; border-radius: 4px;");
    layer_v->addWidget(layer_canvas_, 1);

    auto* scrub_row = new QHBoxLayout();
    layer_slider_ = new QSlider(Qt::Horizontal);
    layer_slider_->setEnabled(false);
    layer_spin_ = new QSpinBox();
    layer_spin_->setPrefix("L ");
    layer_spin_->setEnabled(false);
    play_btn_ = new QPushButton("Play");
    play_btn_->setEnabled(false);
    peak_btn_ = new QPushButton("Find Peak Peel Layer");
    peak_btn_->setEnabled(false);
    peak_btn_->setToolTip("Scans every RLE layer offline to find the largest FEP suction cross-section");
    connect(layer_slider_, &QSlider::valueChanged, this, &CompanionWindow::on_layer_changed);
    connect(layer_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
        if (layer_slider_->value() != v - 1) layer_slider_->setValue(v - 1);
    });
    connect(play_btn_, &QPushButton::clicked, this, &CompanionWindow::on_toggle_play_layers);
    connect(peak_btn_, &QPushButton::clicked, this, &CompanionWindow::on_scan_peak_peel);
    scrub_row->addWidget(layer_slider_, 1);
    scrub_row->addWidget(layer_spin_);
    scrub_row->addWidget(play_btn_);
    scrub_row->addWidget(peak_btn_);
    layer_v->addLayout(scrub_row);

    layer_info_label_ = new QLabel("Layer info: --");
    layer_info_label_->setStyleSheet("color: #aebcd0;");
    layer_v->addWidget(layer_info_label_);
    left_lay->addWidget(layer_box, 1);

    // Offline Parameter Patcher + WiFi Upload Controls
    auto* patch_box = new QGroupBox("Offline .cxdlpv4 Exposure Patcher & Direct Local WiFi Send");
    auto* patch_grid = new QGridLayout(patch_box);

    patch_exp_spin_      = make_dspin(0.3, 30.0, 0.1, 2, " s");
    patch_bot_exp_spin_  = make_dspin(5.0, 120.0, 1.0, 1, " s");
    patch_loff_spin_     = make_dspin(0.5, 20.0, 0.5, 1, " s");
    patch_lift_h_spin_   = make_dspin(2.0, 20.0, 0.5, 1, " mm");
    patch_lift_spd_spin_ = make_dspin(20.0, 300.0, 5.0, 0, " mm/m");
    patch_ret_spd_spin_  = make_dspin(20.0, 300.0, 5.0, 0, " mm/m");

    patch_grid->addWidget(new QLabel("Normal Exp:"), 0, 0);
    patch_grid->addWidget(patch_exp_spin_, 0, 1);
    patch_grid->addWidget(new QLabel("Bottom Exp:"), 0, 2);
    patch_grid->addWidget(patch_bot_exp_spin_, 0, 3);
    patch_grid->addWidget(new QLabel("Light-Off:"), 0, 4);
    patch_grid->addWidget(patch_loff_spin_, 0, 5);

    patch_grid->addWidget(new QLabel("Lift Height:"), 1, 0);
    patch_grid->addWidget(patch_lift_h_spin_, 1, 1);
    patch_grid->addWidget(new QLabel("Lift Speed:"), 1, 2);
    patch_grid->addWidget(patch_lift_spd_spin_, 1, 3);
    patch_grid->addWidget(new QLabel("Retract:"), 1, 4);
    patch_grid->addWidget(patch_ret_spd_spin_, 1, 5);

    upload_transport_combo_ = new QComboBox();
    upload_transport_combo_->addItems({"WS Chunked (:18188)", "HTTP POST /upload"});

    save_patch_btn_ = new QPushButton("Save Patched .cxdlpv4...");
    save_patch_btn_->setEnabled(false);
    connect(save_patch_btn_, &QPushButton::clicked, this, &CompanionWindow::on_save_patched_cxdlpv4);

    send_btn_ = new QPushButton("Send to Halot R6");
    send_btn_->setStyleSheet("background-color: #2f5d8c; font-weight: bold;");
    send_btn_->setEnabled(false);
    connect(send_btn_, &QPushButton::clicked, this, [this]() { on_send_to_printer(false); });

    send_print_btn_ = new QPushButton("Send & Start Print");
    send_print_btn_->setStyleSheet("background-color: #2b7a4b; font-weight: bold;");
    send_print_btn_->setEnabled(false);
    connect(send_print_btn_, &QPushButton::clicked, this, [this]() { on_send_to_printer(true); });

    cancel_upload_btn_ = new QPushButton("Cancel");
    cancel_upload_btn_->setEnabled(false);
    connect(cancel_upload_btn_, &QPushButton::clicked, wifi_, &HalotWifiClient::cancel_upload);

    auto* act_row = new QHBoxLayout();
    act_row->addWidget(save_patch_btn_);
    act_row->addWidget(upload_transport_combo_);
    act_row->addWidget(send_btn_);
    act_row->addWidget(send_print_btn_);
    act_row->addWidget(cancel_upload_btn_);
    patch_grid->addLayout(act_row, 2, 0, 1, 6);

    upload_bar_ = new QProgressBar();
    upload_bar_->setRange(0, 100);
    upload_bar_->setValue(0);
    upload_bar_->setFormat("Idle — ready for offline LAN transfer");
    patch_grid->addWidget(upload_bar_, 3, 0, 1, 6);

    left_lay->addWidget(patch_box);
    splitter->addWidget(left_w);

    // --- RIGHT PANEL: Printer Control, On-Printer Files & Raw JSON Console ---
    auto* right_tabs = new QTabWidget();

    // Tab 1: Control & Live Telemetry
    auto* tab_ctrl = new QWidget();
    auto* ctrl_lay = new QVBoxLayout(tab_ctrl);

    printer_state_badge_ = new QLabel("DISCONNECTED");
    printer_state_badge_->setAlignment(Qt::AlignCenter);
    printer_state_badge_->setStyleSheet("padding: 8px; border-radius: 5px; background: #2c3340; font-size: 14px; font-weight: bold;");
    ctrl_lay->addWidget(printer_state_badge_);

    auto* tel_box = new QGroupBox("Live Halot R6 Telemetry");
    auto* tel_v = new QVBoxLayout(tel_box);
    print_prog_bar_ = new QProgressBar();
    print_prog_bar_->setRange(0, 1000);
    print_prog_bar_->setValue(0);
    print_prog_bar_->setFormat("0.0%");
    telemetry_label_ = new QLabel("Not connected.\nConnect to your Halot R6 local WiFi IP (port 18188) or enable Virtual Sim.");
    telemetry_label_->setWordWrap(true);
    telemetry_label_->setStyleSheet("background: #12161c; padding: 8px; border-radius: 4px; color: #cde2f7;");
    tel_v->addWidget(print_prog_bar_);
    tel_v->addWidget(telemetry_label_);
    ctrl_lay->addWidget(tel_box);

    // Job Controls
    auto* job_box = new QGroupBox("Active Print Job Control");
    auto* job_row = new QHBoxLayout(job_box);
    btn_pause_   = new QPushButton("Pause");
    btn_resume_  = new QPushButton("Resume");
    btn_stop_    = new QPushButton("Stop Print");
    btn_stop_->setStyleSheet("background-color: #8a2c2c; font-weight: bold;");
    btn_refresh_ = new QPushButton("Refresh");
    connect(btn_pause_,   &QPushButton::clicked, wifi_, &HalotWifiClient::pause_print);
    connect(btn_resume_,  &QPushButton::clicked, wifi_, &HalotWifiClient::resume_print);
    connect(btn_stop_,    &QPushButton::clicked, this,  &CompanionWindow::on_stop_print_clicked);
    connect(btn_refresh_, &QPushButton::clicked, wifi_, &HalotWifiClient::request_status);
    job_row->addWidget(btn_pause_);
    job_row->addWidget(btn_resume_);
    job_row->addWidget(btn_stop_);
    job_row->addWidget(btn_refresh_);
    ctrl_lay->addWidget(job_box);

    // Z-Axis Manual Motion
    auto* z_box = new QGroupBox("Z-Axis Build Plate Control (mm)");
    auto* z_grid = new QGridLayout(z_box);
    auto add_jog = [&](const QString& lbl, int r, int c, double delta, bool is_home = false, bool is_stop = false) {
        auto* b = new QPushButton(lbl);
        if (is_home) {
            b->setStyleSheet("background-color: #2f5d8c; font-weight: bold;");
            connect(b, &QPushButton::clicked, wifi_, &HalotWifiClient::home_z);
        } else if (is_stop) {
            b->setStyleSheet("background-color: #8a2c2c; font-weight: bold;");
            connect(b, &QPushButton::clicked, wifi_, &HalotWifiClient::stop_motor);
        } else {
            connect(b, &QPushButton::clicked, this, [this, delta]() { wifi_->move_z(delta); });
        }
        jog_buttons_.append(b);
        z_grid->addWidget(b, r, c);
    };
    add_jog("Z +0.1",  0, 0,  0.1);
    add_jog("Z +1.0",  0, 1,  1.0);
    add_jog("Z +10",   0, 2, 10.0);
    add_jog("Z +50",   0, 3, 50.0);
    add_jog("Z -0.1",  1, 0, -0.1);
    add_jog("Z -1.0",  1, 1, -1.0);
    add_jog("Z -10",   1, 2, -10.0);
    add_jog("Home Z",  1, 3,  0.0, true, false);
    add_jog("Stop Z Motor", 2, 0, 0.0, false, true);
    ctrl_lay->addWidget(z_box);

    // Vat Clean & UV LCD Maintenance
    auto* uv_box = new QGroupBox("Vat Clean & 405 nm UV LCD Maintenance");
    auto* uv_grid = new QGridLayout(uv_box);
    vat_clean_spin_ = new QSpinBox();
    vat_clean_spin_->setRange(5, 60);
    vat_clean_spin_->setValue(15);
    vat_clean_spin_->setSuffix(" s");
    btn_vat_clean_ = new QPushButton("Run Vat Clean");
    btn_vat_clean_->setStyleSheet("background-color: #5c4b7a; font-weight: bold;");
    connect(btn_vat_clean_, &QPushButton::clicked, this, [this]() {
        wifi_->start_vat_clean(vat_clean_spin_->value());
    });

    uv_test_spin_ = new QSpinBox();
    uv_test_spin_->setRange(5, 30);
    uv_test_spin_->setValue(10);
    uv_test_spin_->setSuffix(" s");
    btn_uv_test_ = new QPushButton("UV Screen Test");
    connect(btn_uv_test_, &QPushButton::clicked, this, [this]() {
        wifi_->test_uv_screen(uv_test_spin_->value());
    });

    btn_uv_off_ = new QPushButton("UV OFF");
    btn_uv_off_->setStyleSheet("background-color: #7a3b14; font-weight: bold;");
    connect(btn_uv_off_, &QPushButton::clicked, wifi_, &HalotWifiClient::turn_off_uv);

    uv_grid->addWidget(new QLabel("Vat Clean Time:"), 0, 0);
    uv_grid->addWidget(vat_clean_spin_, 0, 1);
    uv_grid->addWidget(btn_vat_clean_, 0, 2);
    uv_grid->addWidget(new QLabel("UV Test Time:"), 1, 0);
    uv_grid->addWidget(uv_test_spin_, 1, 1);
    uv_grid->addWidget(btn_uv_test_, 1, 2);
    uv_grid->addWidget(btn_uv_off_, 2, 0, 1, 3);
    ctrl_lay->addWidget(uv_box);
    ctrl_lay->addStretch();

    // Tab 2: On-Printer Storage Files (/mnt/UDISK/)
    auto* tab_files = new QWidget();
    auto* files_lay = new QVBoxLayout(tab_files);
    files_table_ = new QTableWidget(0, 3);
    files_table_->setHorizontalHeaderLabels({"Filename", "Size", "Layers"});
    files_table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    files_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    files_table_->setSelectionMode(QAbstractItemView::SingleSelection);
    files_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);

    auto* fbtn_row = new QHBoxLayout();
    btn_files_refresh_ = new QPushButton("Refresh Files");
    btn_files_print_   = new QPushButton("Start Print Selected");
    btn_files_print_->setStyleSheet("background-color: #2b7a4b; font-weight: bold;");
    btn_files_delete_  = new QPushButton("Delete Selected");
    btn_files_delete_->setStyleSheet("background-color: #8a2c2c;");
    connect(btn_files_refresh_, &QPushButton::clicked, wifi_, &HalotWifiClient::request_file_list);
    connect(btn_files_print_,   &QPushButton::clicked, this,  &CompanionWindow::on_start_selected_remote_file);
    connect(btn_files_delete_,  &QPushButton::clicked, this,  &CompanionWindow::on_delete_selected_remote_file);
    fbtn_row->addWidget(btn_files_refresh_);
    fbtn_row->addWidget(btn_files_print_);
    fbtn_row->addWidget(btn_files_delete_);
    files_lay->addWidget(files_table_, 1);
    files_lay->addLayout(fbtn_row);

    // Tab 3: Raw WebSocket JSON Protocol Console
    auto* tab_console = new QWidget();
    auto* con_lay = new QVBoxLayout(tab_console);
    console_log_ = new QPlainTextEdit();
    console_log_->setReadOnly(true);
    console_log_->setMaximumBlockCount(400);
    auto* raw_row = new QHBoxLayout();
    raw_json_edit_ = new QLineEdit(R"({"cmd":"CMD_GET_STATUS"})");
    raw_send_btn_ = new QPushButton("Send JSON");
    connect(raw_send_btn_, &QPushButton::clicked, this, &CompanionWindow::on_send_raw_json);
    connect(raw_json_edit_, &QLineEdit::returnPressed, this, &CompanionWindow::on_send_raw_json);
    raw_row->addWidget(raw_json_edit_, 1);
    raw_row->addWidget(raw_send_btn_);
    con_lay->addWidget(console_log_, 1);
    con_lay->addLayout(raw_row);

    right_tabs->addTab(tab_ctrl, "Printer Control");
    right_tabs->addTab(tab_files, "Printer Files");
    right_tabs->addTab(tab_console, "WiFi JSON Log");
    splitter->addWidget(right_tabs);
    splitter->setStretchFactor(0, 6);
    splitter->setStretchFactor(1, 5);

    root->addWidget(splitter, 1);
    setCentralWidget(central);
}

void CompanionWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        for (const QUrl& u : event->mimeData()->urls()) {
            if (u.toLocalFile().endsWith(".cxdlpv4", Qt::CaseInsensitive)) {
                event->acceptProposedAction();
                return;
            }
        }
    }
}

void CompanionWindow::dropEvent(QDropEvent* event) {
    for (const QUrl& u : event->mimeData()->urls()) {
        const QString p = u.toLocalFile();
        if (p.endsWith(".cxdlpv4", Qt::CaseInsensitive)) {
            open_cxdlpv4_path(p);
            return;
        }
    }
}

void CompanionWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    update_layer_pixmap();
}

void CompanionWindow::on_open_cxdlpv4() {
    const QString path = QFileDialog::getOpenFileName(
        this, "Open Creality Halot R6 .cxdlpv4 File", last_dir_,
        "Creality Halot R6 (*.cxdlpv4);;All Files (*)");
    if (!path.isEmpty()) open_cxdlpv4_path(path);
}

void CompanionWindow::open_cxdlpv4_path(const QString& path) {
    play_timer_->stop();
    play_btn_->setText("Play");
    last_dir_ = QFileInfo(path).absolutePath();
    save_settings();

    std::string err;
    if (!doc_.load_from_file(path.toStdString(), &err)) {
        QMessageBox::warning(this, "Failed to Open .cxdlpv4", QString::fromStdString(err));
        return;
    }

    refresh_document_ui();
    if (!doc_.layers().empty()) {
        layer_slider_->setValue(0);
        render_layer(0);
    }
    statusBar()->showMessage(
        QString("Opened '%1' (%2 layers, %3, CRC-32 %4)")
            .arg(QString::fromStdString(doc_.file_name()))
            .arg(doc_.info().layer_count)
            .arg(QString::fromStdString(stlclo::MemoryBudget::format_bytes(doc_.file_size_bytes())))
            .arg(doc_.info().checksum_valid ? "VALID" : "MISMATCH"),
        6000);
}

void CompanionWindow::refresh_document_ui() {
    const bool ok = doc_.is_loaded();
    const auto& inf = doc_.info();
    const auto& prm = doc_.current_params();

    save_patch_btn_->setEnabled(ok);
    send_btn_->setEnabled(ok && wifi_->is_connected());
    send_print_btn_->setEnabled(ok && wifi_->is_connected());
    play_btn_->setEnabled(ok && !doc_.layers().empty());
    peak_btn_->setEnabled(ok && !doc_.layers().empty());

    if (!ok) {
        file_title_label_->setText("No .cxdlpv4 loaded");
        crc_badge_->setText("NO FILE");
        return;
    }

    file_title_label_->setText(QString::fromStdString(doc_.file_name()));
    if (inf.checksum_valid) {
        crc_badge_->setText(QString("CRC32 OK (0x%1)").arg(inf.stored_crc32, 8, 16, QChar('0')));
        crc_badge_->setStyleSheet("padding: 3px 8px; border-radius: 4px; background: #1e5631; color: #b9f6ca; font-weight: bold;");
    } else {
        crc_badge_->setText("CRC32 MISMATCH!");
        crc_badge_->setStyleSheet("padding: 3px 8px; border-radius: 4px; background: #7a1f1f; color: #ffcdd2; font-weight: bold;");
    }

    file_meta_label_->setText(QString(
        "Machine: %1  |  Format: %2 v%3  |  File Size: %4\n"
        "LCD: %5 x %6 px (%7 x %8 x %9 mm)\n"
        "Layers: %10 (Bottom: %11)  |  Layer Height: %12 mm  |  Print Z: %13 mm\n"
        "Exposure: %14 s (Bottom: %15 s)  |  Est. Time: %16\n"
        "Resin: %17 mL (~%18 g)")
        .arg(QString::fromStdString(inf.machine_name))
        .arg(QString::fromStdString(inf.magic)).arg(inf.version)
        .arg(QString::fromStdString(stlclo::MemoryBudget::format_bytes(doc_.file_size_bytes())))
        .arg(inf.res_x).arg(inf.res_y)
        .arg(inf.display_width_mm, 0, 'f', 2).arg(inf.display_height_mm, 0, 'f', 2).arg(inf.machine_z_mm, 0, 'f', 1)
        .arg(inf.layer_count).arg(inf.bottom_layer_count)
        .arg(inf.layer_height_mm, 0, 'f', 3).arg(inf.total_height_mm, 0, 'f', 2)
        .arg(inf.exposure_s, 0, 'f', 2).arg(inf.bottom_exposure_s, 0, 'f', 1)
        .arg(fmt_duration(inf.print_time_s))
        .arg(inf.volume_ml, 0, 'f', 2).arg(inf.weight_g, 0, 'f', 1));

    QImage thumb = rgb565_to_qimage(doc_.preview_large_rgb565(),
                                    static_cast<int>(inf.preview_large_w),
                                    static_cast<int>(inf.preview_large_h));
    if (thumb.isNull()) {
        thumb = rgb565_to_qimage(doc_.preview_small_rgb565(),
                                 static_cast<int>(inf.preview_small_w),
                                 static_cast<int>(inf.preview_small_h));
    }
    if (!thumb.isNull()) {
        thumb_label_->setPixmap(QPixmap::fromImage(thumb).scaled(124, 124, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        thumb_label_->setText("No Preview");
    }

    // Populate patcher spinboxes with file's current settings
    patch_exp_spin_->setValue(prm.normal_exposure_s > 0.0f ? prm.normal_exposure_s : 2.0f);
    patch_bot_exp_spin_->setValue(prm.bottom_exposure_s > 0.0f ? prm.bottom_exposure_s : 25.0f);
    patch_loff_spin_->setValue(prm.light_off_s > 0.0f ? prm.light_off_s : 1.5f);
    patch_lift_h_spin_->setValue(prm.lift_height_mm > 0.0f ? prm.lift_height_mm : 5.0f);
    patch_lift_spd_spin_->setValue(prm.lift_speed_mm_m > 0.0f ? prm.lift_speed_mm_m : 120.0f);
    patch_ret_spd_spin_->setValue(prm.retract_speed_mm_m > 0.0f ? prm.retract_speed_mm_m : 120.0f);

    const int n = static_cast<int>(doc_.layers().size());
    layer_slider_->blockSignals(true);
    layer_spin_->blockSignals(true);
    layer_slider_->setEnabled(n > 0);
    layer_spin_->setEnabled(n > 0);
    layer_slider_->setRange(0, std::max(0, n - 1));
    layer_spin_->setRange(1, std::max(1, n));
    layer_slider_->setValue(0);
    layer_spin_->setValue(1);
    layer_slider_->blockSignals(false);
    layer_spin_->blockSignals(false);
}

void CompanionWindow::on_layer_changed(int idx) {
    if (!doc_.is_loaded() || idx < 0 || idx >= static_cast<int>(doc_.layers().size())) return;
    layer_spin_->blockSignals(true);
    layer_spin_->setValue(idx + 1);
    layer_spin_->blockSignals(false);
    render_layer(static_cast<uint32_t>(idx));
}

void CompanionWindow::render_layer(uint32_t idx) {
    std::vector<uint8_t> gray7;
    uint64_t cured_px = 0;
    double area_mm2 = 0.0;
    if (!doc_.decode_layer(idx, gray7, &cured_px, &area_mm2)) {
        layer_info_label_->setText("Layer decode failed.");
        return;
    }

    const int w = doc_.info().res_x;
    const int h = doc_.info().res_y;
    // Downsample 2x for super-fast responsive display on Intel HD 3000 while keeping sharp UV mask clarity
    const int step = (w > 1000 || h > 1000) ? 2 : 1;
    const int dw = std::max(1, w / step);
    const int dh = std::max(1, h / step);
    QImage img(dw, dh, QImage::Format_RGB888);
    for (int y = 0; y < dh; ++y) {
        uchar* row = img.scanLine(y);
        const int sy = (dh - 1 - y) * step;
        for (int x = 0; x < dw; ++x) {
            const uint8_t g = gray7[static_cast<std::size_t>(sy) * w + x * step];
            if (g == 0) {
                row[x * 3 + 0] = 8;
                row[x * 3 + 1] = 10;
                row[x * 3 + 2] = 16;
            } else {
                const int lum = std::min(255, static_cast<int>(g) * 2);
                row[x * 3 + 0] = static_cast<uchar>(lum * 72 / 100);
                row[x * 3 + 1] = static_cast<uchar>(lum * 90 / 100);
                row[x * 3 + 2] = static_cast<uchar>(lum);
            }
        }
    }
    current_layer_img_ = img;
    update_layer_pixmap();

    const auto& le = doc_.layers()[idx];
    const bool is_bot = (idx < doc_.info().bottom_layer_count);
    layer_info_label_->setText(QString(
        "Layer %1 / %2 (Z = %3 mm, %4)  |  Exp: %5 s, Light-Off: %6 s, Lift: %7 mm @ %8 mm/m\n"
        "UV Cured Area: %9 mm^2 (%10 px)  |  RLE: %11")
        .arg(idx + 1).arg(doc_.layers().size())
        .arg(le.z_mm, 0, 'f', 3)
        .arg(is_bot ? "Bottom Burn-In" : "Normal")
        .arg(le.exposure_s, 0, 'f', 2).arg(le.light_off_s, 0, 'f', 1)
        .arg(le.lift_height_mm, 0, 'f', 1).arg(le.lift_speed_mm_m, 0, 'f', 0)
        .arg(area_mm2, 0, 'f', 2).arg(cured_px)
        .arg(QString::fromStdString(stlclo::MemoryBudget::format_bytes(le.rle_length))));
}

void CompanionWindow::update_layer_pixmap() {
    if (current_layer_img_.isNull() || !layer_canvas_) return;
    const QSize sz = layer_canvas_->size() - QSize(8, 8);
    if (sz.width() > 16 && sz.height() > 16) {
        layer_canvas_->setPixmap(QPixmap::fromImage(current_layer_img_).scaled(sz, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
}

void CompanionWindow::on_toggle_play_layers() {
    if (play_timer_->isActive()) {
        play_timer_->stop();
        play_btn_->setText("Play");
    } else if (doc_.is_loaded() && !doc_.layers().empty()) {
        play_timer_->start();
        play_btn_->setText("Pause");
    }
}

void CompanionWindow::on_play_tick() {
    if (!doc_.is_loaded() || doc_.layers().empty()) {
        play_timer_->stop();
        play_btn_->setText("Play");
        return;
    }
    int next = layer_slider_->value() + 1;
    if (next >= static_cast<int>(doc_.layers().size())) next = 0;
    layer_slider_->setValue(next);
}

void CompanionWindow::on_scan_peak_peel() {
    if (!doc_.is_loaded()) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const PeakPeelScanResult r = doc_.scan_peak_peel_area();
    QApplication::restoreOverrideCursor();
    if (!r.ok) return;

    layer_slider_->setValue(static_cast<int>(r.peak_layer_index));
    QMessageBox::information(
        this, "Peak FEP Peel Suction Analysis",
        QString("Peak UV Cross-Section Found at Layer %1 (Z = %2 mm):\n\n"
                "  Peak Cured Area: %3 mm^2 (%4% of Halot R6 LCD)\n"
                "  Exact Voxel Resin Volume: %5 mL\n\n"
                "Jumped the layer viewer to Layer %1 so you can inspect support contact and suction cups.")
            .arg(r.peak_layer_index + 1)
            .arg(r.peak_z_mm, 0, 'f', 3)
            .arg(r.peak_area_mm2, 0, 'f', 2)
            .arg(r.peak_lcd_percent, 0, 'f', 2)
            .arg(r.total_voxel_volume_ml, 0, 'f', 2));
}

void CompanionWindow::on_save_patched_cxdlpv4() {
    if (!doc_.is_loaded()) return;
    const QFileInfo fi(QString::fromStdString(doc_.file_path()));
    const QString suggested = fi.absolutePath() + "/" + fi.completeBaseName() + "_patched.cxdlpv4";
    const QString out = QFileDialog::getSaveFileName(
        this, "Save Patched .cxdlpv4 (Recomputes CRC-32/IEEE0)", suggested,
        "Creality Halot R6 (*.cxdlpv4)");
    if (out.isEmpty()) return;

    CxdlpPatchParams np = doc_.current_params();
    np.normal_exposure_s      = static_cast<float>(patch_exp_spin_->value());
    np.bottom_exposure_s      = static_cast<float>(patch_bot_exp_spin_->value());
    np.light_off_s            = static_cast<float>(patch_loff_spin_->value());
    np.bottom_light_off_s     = std::max(np.light_off_s, np.bottom_light_off_s);
    np.lift_height_mm         = static_cast<float>(patch_lift_h_spin_->value());
    np.bottom_lift_height_mm  = std::max(np.lift_height_mm + 1.0f, np.bottom_lift_height_mm);
    np.lift_speed_mm_m        = static_cast<float>(patch_lift_spd_spin_->value());
    np.bottom_lift_speed_mm_m = std::min(np.lift_speed_mm_m, std::max(30.0f, np.bottom_lift_speed_mm_m));
    np.retract_speed_mm_m     = static_cast<float>(patch_ret_spd_spin_->value());

    std::string err;
    if (!doc_.save_patched(out.toStdString(), np, &err)) {
        QMessageBox::warning(this, "Patch Failed", QString::fromStdString(err));
        return;
    }
    open_cxdlpv4_path(out);
    statusBar()->showMessage("Saved patched .cxdlpv4 with fresh CRC-32/IEEE0 -> " + out, 6000);
}

void CompanionWindow::on_scan_wifi() {
    discovered_combo_->blockSignals(true);
    discovered_combo_->clear();
    discovered_combo_->addItem("Scanning local WiFi...");
    discovered_combo_->blockSignals(false);
    scan_btn_->setEnabled(false);
    wifi_->discover_printers(static_cast<quint16>(port_spin_->value()));
}

void CompanionWindow::on_printer_discovered(const DiscoveredPrinter& p) {
    if (discovered_combo_->count() == 1 && discovered_combo_->itemText(0).startsWith("Scanning")) {
        discovered_combo_->clear();
    }
    discovered_combo_->addItem(QString("%1 (%2:%3 — %4)").arg(p.name, p.ip).arg(p.port).arg(p.source),
                               QString("%1|%2").arg(p.ip).arg(p.port));
}

void CompanionWindow::on_discovery_finished(int count) {
    scan_btn_->setEnabled(true);
    if (count == 0) {
        discovered_combo_->blockSignals(true);
        discovered_combo_->clear();
        discovered_combo_->addItem("No Halot R6 found (enter IP)");
        discovered_combo_->blockSignals(false);
        statusBar()->showMessage("LAN scan finished: no Halot R6 replied on port " + QString::number(port_spin_->value()), 5000);
    } else {
        statusBar()->showMessage(QString("LAN scan found %1 Halot printer(s) on local WiFi.").arg(count), 5000);
    }
}

void CompanionWindow::on_discovered_combo_changed(int idx) {
    const QString data = discovered_combo_->itemData(idx).toString();
    if (data.isEmpty()) return;
    const QStringList parts = data.split('|');
    if (parts.size() == 2) {
        ip_edit_->setText(parts[0]);
        port_spin_->setValue(parts[1].toInt());
    }
}

void CompanionWindow::on_connect_toggle() {
    if (wifi_->is_connected()) {
        wifi_->disconnect_printer();
        return;
    }
    save_settings();
    wifi_->connect_to_printer(ip_edit_->text().trimmed(),
                              static_cast<quint16>(port_spin_->value()),
                              pass_edit_->text());
}

void CompanionWindow::on_simulator_toggle(bool checked) {
    if (checked) {
        const quint16 p = static_cast<quint16>(port_spin_->value());
        if (!simulator_->start(p, pass_edit_->text())) {
            sim_btn_->setChecked(false);
            return;
        }
        ip_edit_->setText("127.0.0.1");
        port_spin_->setValue(simulator_->listening_port());
        wifi_->connect_to_printer("127.0.0.1", simulator_->listening_port(), pass_edit_->text());
    } else {
        wifi_->disconnect_printer();
        simulator_->stop();
    }
}

void CompanionWindow::on_send_to_printer(bool start_immediately) {
    if (!doc_.is_loaded()) {
        QMessageBox::information(this, "Send to Halot R6", "Open a .cxdlpv4 file first.");
        return;
    }
    const auto transport = (upload_transport_combo_->currentIndex() == 1)
        ? UploadTransport::HttpMultipart : UploadTransport::WebSocketChunked;
    if (wifi_->upload_cxdlpv4_file(QString::fromStdString(doc_.file_path()), transport, start_immediately)) {
        cancel_upload_btn_->setEnabled(true);
        send_btn_->setEnabled(false);
        send_print_btn_->setEnabled(false);
    }
}

void CompanionWindow::on_start_selected_remote_file() {
    const int row = files_table_->currentRow();
    if (row < 0 || row >= wifi_->remote_files().size()) return;
    wifi_->start_print(wifi_->remote_files()[row].full_path);
}

void CompanionWindow::on_delete_selected_remote_file() {
    const int row = files_table_->currentRow();
    if (row < 0 || row >= wifi_->remote_files().size()) return;
    const auto& f = wifi_->remote_files()[row];
    if (QMessageBox::question(this, "Delete Printer File",
            "Delete '" + f.name + "' from Halot R6 storage?") == QMessageBox::Yes) {
        wifi_->delete_file(f.full_path);
    }
}

void CompanionWindow::on_stop_print_clicked() {
    if (QMessageBox::question(this, "Stop Active Print",
            "Cancel the current print job on your Creality Halot R6?") == QMessageBox::Yes) {
        wifi_->stop_print();
    }
}

void CompanionWindow::on_send_raw_json() {
    const QString txt = raw_json_edit_->text().trimmed();
    if (!txt.isEmpty()) wifi_->send_raw_json(txt);
}

void CompanionWindow::on_connection_changed(bool connected, const QString& msg) {
    connect_btn_->setText(connected ? "Disconnect" : "Connect");
    connect_btn_->setStyleSheet(connected
        ? "background-color: #8a2c2c; font-weight: bold; padding: 5px 14px;"
        : "background-color: #2b7a4b; font-weight: bold; padding: 5px 14px;");
    update_control_enabled_states(connected);
    statusBar()->showMessage(msg, 5000);
}

void CompanionWindow::update_control_enabled_states(bool connected) {
    send_btn_->setEnabled(connected && doc_.is_loaded());
    send_print_btn_->setEnabled(connected && doc_.is_loaded());
    btn_pause_->setEnabled(connected);
    btn_resume_->setEnabled(connected);
    btn_stop_->setEnabled(connected);
    btn_refresh_->setEnabled(connected);
    btn_vat_clean_->setEnabled(connected);
    btn_uv_test_->setEnabled(connected);
    btn_uv_off_->setEnabled(connected);
    btn_files_refresh_->setEnabled(connected);
    btn_files_print_->setEnabled(connected);
    btn_files_delete_->setEnabled(connected);
    raw_send_btn_->setEnabled(connected);
    for (auto* b : jog_buttons_) b->setEnabled(connected);
}

void CompanionWindow::on_status_updated(const HalotPrinterStatus& st) {
    const QString upper = st.state.toUpper();
    printer_state_badge_->setText(st.connected ? (st.machine_name + " — " + upper) : upper);

    QString bg = "#2c3340", fg = "#dde4ef";
    if (st.state == "Printing") { bg = "#1e5631"; fg = "#b9f6ca"; }
    else if (st.state == "Paused" || st.state == "VatClean" || st.state == "UvTest") { bg = "#6b4b18"; fg = "#ffe082"; }
    else if (st.state == "Error") { bg = "#7a1f1f"; fg = "#ffcdd2"; }
    else if (st.connected) { bg = "#1e4466"; fg = "#c4e2ff"; }
    printer_state_badge_->setStyleSheet(
        QString("padding: 8px; border-radius: 5px; background: %1; color: %2; font-size: 13px; font-weight: bold;")
            .arg(bg, fg));

    print_prog_bar_->setValue(static_cast<int>(std::clamp(st.progress_percent * 10.0, 0.0, 1000.0)));
    print_prog_bar_->setFormat(QString("%1%  (Layer %2 / %3)")
        .arg(st.progress_percent, 0, 'f', 1).arg(st.current_layer).arg(st.total_layers));

    telemetry_label_->setText(QString(
        "Printer: %1  (Firmware: %2)\n"
        "Active File: %3\n"
        "Layer Progress: %4 / %5 (%6%)\n"
        "Elapsed: %7  |  Remaining: %8\n"
        "Z Position: %9 mm  |  LED Temp: %10 C  |  UV Light: %11")
        .arg(st.machine_name, st.firmware, st.active_file.isEmpty() ? "--" : st.active_file)
        .arg(st.current_layer).arg(st.total_layers).arg(st.progress_percent, 0, 'f', 1)
        .arg(fmt_duration(st.elapsed_s), fmt_duration(st.remaining_s))
        .arg(st.z_pos_mm, 0, 'f', 2)
        .arg(st.led_temp_c, 0, 'f', 1)
        .arg(st.uv_light_on ? "ON (405 nm)" : "OFF"));
}

void CompanionWindow::on_file_list_updated(const QVector<PrinterFileEntry>& files) {
    files_table_->setRowCount(files.size());
    for (int i = 0; i < files.size(); ++i) {
        files_table_->setItem(i, 0, new QTableWidgetItem(files[i].name));
        files_table_->setItem(i, 1, new QTableWidgetItem(
            QString::fromStdString(stlclo::MemoryBudget::format_bytes(files[i].size_bytes))));
        files_table_->setItem(i, 2, new QTableWidgetItem(QString::number(files[i].layer_count)));
    }
}

void CompanionWindow::on_upload_progress(quint64 sent, quint64 total, const QString& text) {
    const int pct = (total > 0) ? static_cast<int>((sent * 100) / total) : 0;
    upload_bar_->setValue(pct);
    upload_bar_->setFormat(text);
}

void CompanionWindow::on_upload_finished(bool ok, const QString& msg) {
    cancel_upload_btn_->setEnabled(false);
    send_btn_->setEnabled(wifi_->is_connected() && doc_.is_loaded());
    send_print_btn_->setEnabled(wifi_->is_connected() && doc_.is_loaded());
    upload_bar_->setValue(ok ? 100 : 0);
    upload_bar_->setFormat(msg);
    statusBar()->showMessage(msg, 6000);
}

void CompanionWindow::on_protocol_log(const QString& dir, const QString& payload) {
    const QString ts = QDateTime::currentDateTime().toString("HH:mm:ss");
    console_log_->appendPlainText(QString("[%1] [%2] %3").arg(ts, dir, payload));
}

void CompanionWindow::load_settings() {
    QSettings s("stl-clo", "halot-r6-companion");
    ip_edit_->setText(s.value("wifi/ip", "192.168.1.100").toString());
    port_spin_->setValue(s.value("wifi/port", 18188).toInt());
    last_dir_ = s.value("ui/last_dir", "").toString();
}

void CompanionWindow::save_settings() const {
    QSettings s("stl-clo", "halot-r6-companion");
    s.setValue("wifi/ip", ip_edit_->text().trimmed());
    s.setValue("wifi/port", port_spin_->value());
    s.setValue("ui/last_dir", last_dir_);
}

} // namespace halot
