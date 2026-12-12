#include "companion_window.hpp"
#include "core/memory_budget.hpp"

#include <QAction>
#include <QApplication>
#include <QClipboard>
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
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScrollArea>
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

TelemetryGraphWidget::TelemetryGraphWidget(QWidget* parent)
    : QWidget(parent)
{
    setMinimumHeight(88);
    setMaximumHeight(110);
}

void TelemetryGraphWidget::set_samples(const QVector<TelemetrySample>& samples) {
    samples_ = samples;
    update();
}

void TelemetryGraphWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRect r = rect().adjusted(1, 1, -1, -1);
    p.fillRect(r, QColor(12, 16, 22));
    p.setPen(QColor(48, 56, 70));
    p.drawRect(r);

    // Subtle horizontal grid lines
    p.setPen(QPen(QColor(30, 38, 48), 1, Qt::DotLine));
    for (int i = 1; i <= 3; ++i) {
        const int y = r.top() + (r.height() * i) / 4;
        p.drawLine(r.left() + 4, y, r.right() - 4, y);
    }

    bool any_temp = false;
    bool any_z = false;
    for (const auto& s : samples_) {
        if (s.has_led_temp) any_temp = true;
        if (s.has_z_pos) any_z = true;
    }

    // Legend (adapts cleanly to real Halot R6 firmware which reports Progress + RTT vs sensors)
    QFont f = p.font();
    f.setPointSize(8);
    p.setFont(f);
    p.setPen(QColor(98, 217, 137)); p.drawText(r.left() + 8, r.top() + 13, "WiFi RTT (ms)");
    if (any_z) {
        p.setPen(QColor(77, 219, 214)); p.drawText(r.left() + 94, r.top() + 13, "Z-Pos (mm)");
    } else {
        p.setPen(QColor(77, 219, 214)); p.drawText(r.left() + 94, r.top() + 13, "Progress (%)");
    }
    if (any_temp) {
        p.setPen(QColor(245, 166, 35)); p.drawText(r.left() + 178, r.top() + 13, "LED Temp (C)");
    }

    if (samples_.size() < 2) {
        p.setPen(QColor(130, 145, 165));
        p.drawText(r, Qt::AlignCenter, "Waiting for live bidirectional telemetry samples...");
        return;
    }

    const QRect plot = r.adjusted(6, 18, -6, -6);
    const int n = samples_.size();

    auto draw_series = [&](auto getter, double min_v, double max_v, const QColor& col) {
        if (max_v - min_v < 1e-3) max_v = min_v + 1.0;
        QPainterPath path;
        for (int i = 0; i < n; ++i) {
            const double x = plot.left() + (static_cast<double>(i) / (n - 1)) * plot.width();
            const double v = std::clamp(getter(samples_[i]), min_v, max_v);
            const double ny = (v - min_v) / (max_v - min_v);
            const double y = plot.bottom() - ny * plot.height();
            if (i == 0) path.moveTo(x, y);
            else        path.lineTo(x, y);
        }
        p.setPen(QPen(col, 1.8));
        p.drawPath(path);
    };

    double max_z = 5.0;
    double max_rtt = 25.0;
    for (const auto& s : samples_) {
        max_z = std::max(max_z, s.z_pos_mm);
        max_rtt = std::max(max_rtt, s.rtt_ms);
    }

    if (any_temp) {
        draw_series([](const TelemetrySample& s) { return s.led_temp_c; }, 15.0, 60.0, QColor(245, 166, 35));
    }
    if (any_z) {
        draw_series([](const TelemetrySample& s) { return s.z_pos_mm; }, 0.0, max_z, QColor(77, 219, 214));
    } else {
        draw_series([](const TelemetrySample& s) { return s.progress_percent; }, 0.0, 100.0, QColor(77, 219, 214));
    }
    draw_series([](const TelemetrySample& s) { return s.rtt_ms; }, 0.0, max_rtt, QColor(98, 217, 137));
}

CompanionWindow::CompanionWindow(QWidget* parent)
    : QMainWindow(parent)
{
    setWindowTitle("Halot R6 Offline WiFi Companion — STL-CLO v0.6rc (.cxdlpv4 Viewer & Local Control)");
    resize(1340, 840);
    setAcceptDrops(true);
    setup_dark_theme();

    wifi_ = new HalotWifiClient(this);
    simulator_ = new HalotR6SimulatorServer(this);
    play_timer_ = new QTimer(this);
    play_timer_->setInterval(90);

    elapsed_tick_timer_ = new QTimer(this);
    elapsed_tick_timer_->setInterval(1000);
    connect(elapsed_tick_timer_, &QTimer::timeout, this, &CompanionWindow::refresh_elapsed_hud);

    connect(play_timer_, &QTimer::timeout, this, &CompanionWindow::on_play_tick);
    connect(wifi_, &HalotWifiClient::connection_changed, this, &CompanionWindow::on_connection_changed);
    connect(wifi_, &HalotWifiClient::token_error_received, this, &CompanionWindow::on_token_error);
    connect(wifi_, &HalotWifiClient::status_updated, this, &CompanionWindow::on_status_updated);
    connect(wifi_, &HalotWifiClient::telemetry_sample_recorded, this, [this](const TelemetrySample&) {
        if (telemetry_graph_) telemetry_graph_->set_samples(wifi_->telemetry_history());
    });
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
    pass_edit_->setPlaceholderText("Halot Box PIN (1-8 chars)");
    pass_edit_->setToolTip(
        "Enter the 1-8 character Password from your Halot R6 touchscreen:\n"
        "Settings -> Print Settings -> HALOT BOX -> Password\n"
        "(Creality firmware always returns TOKEN_ERROR if password > 8 chars or does not match.)");
    pass_edit_->setMaximumWidth(155);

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

    // Tab 1: Control & Live Bidirectional Telemetry (scrollable for laptop displays)
    auto* ctrl_scroll = new QScrollArea();
    ctrl_scroll->setWidgetResizable(true);
    auto* tab_ctrl = new QWidget();
    auto* ctrl_lay = new QVBoxLayout(tab_ctrl);

    printer_state_badge_ = new QLabel("DISCONNECTED");
    printer_state_badge_->setAlignment(Qt::AlignCenter);
    printer_state_badge_->setStyleSheet("padding: 8px; border-radius: 5px; background: #2c3340; font-size: 14px; font-weight: bold;");
    ctrl_lay->addWidget(printer_state_badge_);

    token_error_banner_ = new QLabel();
    token_error_banner_->setWordWrap(true);
    token_error_banner_->setStyleSheet(
        "padding: 8px; border-radius: 5px; background: #6b1d1d; border: 1px solid #e55353; "
        "color: #ffd6d6; font-weight: bold;");
    token_error_banner_->setVisible(false);
    ctrl_lay->addWidget(token_error_banner_);

    auto* tel_box = new QGroupBox("Live Back-and-Forth Telemetry (No Upload Needed)");
    auto* tel_v = new QVBoxLayout(tel_box);

    auto* tel_ctrl_row = new QHBoxLayout();
    live_telemetry_cb_ = new QCheckBox("Live Sync");
    live_telemetry_cb_->setChecked(true);
    live_telemetry_cb_->setToolTip("Continuously exchange bidirectional heartbeats & printer status over local WiFi");
    connect(live_telemetry_cb_, &QCheckBox::toggled, wifi_, &HalotWifiClient::set_telemetry_enabled);

    auto_reconnect_cb_ = new QCheckBox("Auto-Reconnect");
    auto_reconnect_cb_->setChecked(true);
    wifi_->set_auto_reconnect(true);
    connect(auto_reconnect_cb_, &QCheckBox::toggled, wifi_, &HalotWifiClient::set_auto_reconnect);

    telemetry_rate_combo_ = new QComboBox();
    telemetry_rate_combo_->addItem("0.5 s", 500);
    telemetry_rate_combo_->addItem("1.0 s", 1000);
    telemetry_rate_combo_->addItem("2.0 s", 2000);
    telemetry_rate_combo_->addItem("2.5 s", 2500);
    telemetry_rate_combo_->addItem("5.0 s", 5000);
    telemetry_rate_combo_->setCurrentIndex(3);
    wifi_->set_telemetry_interval_ms(2500);
    connect(telemetry_rate_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        wifi_->set_telemetry_interval_ms(telemetry_rate_combo_->itemData(idx).toInt());
    });

    dialect_combo_ = new QComboBox();
    dialect_combo_->addItem("Auto (Halot+Sync)", static_cast<int>(HalotProtocolDialect::Auto));
    dialect_combo_->addItem("Halot Box Native",  static_cast<int>(HalotProtocolDialect::HalotBoxNative));
    dialect_combo_->addItem("Extended Sync",     static_cast<int>(HalotProtocolDialect::ExtendedSync));
    dialect_combo_->setToolTip("Auto sends native Creality Halot Box GET_PRINT_STATUS (+ DES token) & extended CMD_TELEMETRY_SYNC");
    connect(dialect_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        wifi_->set_protocol_dialect(static_cast<HalotProtocolDialect>(dialect_combo_->itemData(idx).toInt()));
        if (wifi_->is_connected()) wifi_->send_telemetry_heartbeat();
    });

    btn_ping_now_ = new QPushButton("Ping / Sync");
    connect(btn_ping_now_, &QPushButton::clicked, wifi_, &HalotWifiClient::send_telemetry_heartbeat);

    tel_ctrl_row->addWidget(live_telemetry_cb_);
    tel_ctrl_row->addWidget(auto_reconnect_cb_);
    tel_ctrl_row->addWidget(telemetry_rate_combo_);
    tel_ctrl_row->addWidget(dialect_combo_);
    tel_ctrl_row->addWidget(btn_ping_now_);
    tel_v->addLayout(tel_ctrl_row);

    link_telemetry_badge_ = new QLabel("Link: Offline | TX: 0  RX: 0  RTT: -- ms  RSSI: -- dBm");
    link_telemetry_badge_->setStyleSheet("background: #171d26; color: #9ec4f0; padding: 4px 6px; border-radius: 3px; font-weight: bold;");
    tel_v->addWidget(link_telemetry_badge_);

    // Hero Print HUD: Highlighted Remaining Time, Current Layer & Pause-Synced Elapsed Timer
    auto make_hud_tile = [](const QString& title, const QString& val_color, const QString& border_color,
                            QLabel*& out_val, QLabel*& out_sub) -> QFrame* {
        auto* card = new QFrame();
        card->setStyleSheet(QString(
            "QFrame { background: #10151d; border: 1px solid %1; border-radius: 6px; }").arg(border_color));
        auto* vl = new QVBoxLayout(card);
        vl->setContentsMargins(8, 6, 8, 6);
        vl->setSpacing(2);
        auto* tl = new QLabel(title);
        tl->setStyleSheet("border: none; color: #8fa4bd; font-size: 10px; font-weight: bold; letter-spacing: 0.6px;");
        tl->setAlignment(Qt::AlignCenter);
        out_val = new QLabel("--");
        out_val->setStyleSheet(QString("border: none; color: %1; font-size: 20px; font-weight: bold;").arg(val_color));
        out_val->setAlignment(Qt::AlignCenter);
        out_sub = new QLabel("Idle");
        out_sub->setStyleSheet("border: none; color: #9bb0c9; font-size: 10px;");
        out_sub->setAlignment(Qt::AlignCenter);
        vl->addWidget(tl);
        vl->addWidget(out_val);
        vl->addWidget(out_sub);
        return card;
    };

    auto* hud_row = new QHBoxLayout();
    hud_row->setSpacing(6);
    hud_row->addWidget(make_hud_tile("REMAINING TIME", "#66d9ef", "#2b5266", hud_remaining_val_, hud_remaining_sub_), 1);
    hud_row->addWidget(make_hud_tile("CURRENT LAYER",  "#8ef0b4", "#265c3f", hud_layer_val_,     hud_layer_sub_),     1);
    hud_row->addWidget(make_hud_tile("ELAPSED (PRINT)", "#ffd180", "#664d24", hud_elapsed_val_,   hud_elapsed_sub_),   1);
    hud_remaining_val_->setText("--:--:--");
    hud_layer_val_->setText("0 / 0");
    hud_elapsed_val_->setText("00:00:00");
    hud_elapsed_sub_->setText("IDLE");
    tel_v->addLayout(hud_row);

    print_prog_bar_ = new QProgressBar();
    print_prog_bar_->setRange(0, 1000);
    print_prog_bar_->setValue(0);
    print_prog_bar_->setFormat("0.0%");
    tel_v->addWidget(print_prog_bar_);

    // Live Print Preview Strip: Enlarged 3D Model Miniature + Currently Printing Layer Slice
    auto* prev_frame = new QFrame();
    prev_frame->setStyleSheet("QFrame { background: #10151d; border: 1px solid #2b3545; border-radius: 6px; }");
    auto* prev_outer_v = new QVBoxLayout(prev_frame);
    prev_outer_v->setContentsMargins(8, 8, 8, 8);
    prev_outer_v->setSpacing(6);

    auto* prev_imgs_row = new QHBoxLayout();
    prev_imgs_row->setSpacing(10);

    auto make_preview_slot = [](const QString& title, QLabel*& out_img) -> QVBoxLayout* {
        auto* vl = new QVBoxLayout();
        vl->setSpacing(3);
        auto* tl = new QLabel(title);
        tl->setAlignment(Qt::AlignCenter);
        tl->setStyleSheet("border: none; color: #9ec4f0; font-size: 11px; font-weight: bold;");
        out_img = new QLabel("No Preview");
        out_img->setFixedSize(196, 196);
        out_img->setAlignment(Qt::AlignCenter);
        out_img->setStyleSheet("background: #080b10; border: 1px solid #303c4e; border-radius: 5px; color: #67778c; font-size: 11px;");
        vl->addWidget(tl);
        vl->addWidget(out_img, 0, Qt::AlignCenter);
        return vl;
    };
    prev_imgs_row->addLayout(make_preview_slot("3D Model Miniature", live_thumb_label_), 1);
    prev_imgs_row->addLayout(make_preview_slot("Current Layer Slice", live_slice_label_), 1);
    prev_outer_v->addLayout(prev_imgs_row);

    auto* prev_info_row = new QHBoxLayout();
    prev_info_row->setSpacing(8);
    live_preview_caption_ = new QLabel(
        "Live 3D Miniature & Current Layer Slice — Open or upload the .cxdlpv4 file being printed to view real-time UV slices.\n"
        "(Halot R6 WiFi protocol :18188 does not stream thumbnails back from printer flash.)");
    live_preview_caption_->setWordWrap(true);
    live_preview_caption_->setStyleSheet("border: none; color: #b5c6dc; font-size: 11px;");
    btn_load_matching_ = new QPushButton("Open Matching .cxdlpv4...");
    btn_load_matching_->setStyleSheet("background-color: #2c6aa0; font-weight: bold; padding: 6px 10px;");
    connect(btn_load_matching_, &QPushButton::clicked, this, &CompanionWindow::on_open_cxdlpv4);
    prev_info_row->addWidget(live_preview_caption_, 1);
    prev_info_row->addWidget(btn_load_matching_);
    prev_outer_v->addLayout(prev_info_row);
    tel_v->addWidget(prev_frame);

    telemetry_graph_ = new TelemetryGraphWidget();
    tel_v->addWidget(telemetry_graph_);

    telemetry_label_ = new QLabel("Not connected.\nConnect to your Halot R6 local WiFi IP (port 18188) or enable Virtual Sim.\nLive telemetry streams immediately without starting any file upload.");
    telemetry_label_->setWordWrap(true);
    telemetry_label_->setStyleSheet("background: #12161c; padding: 8px; border-radius: 4px; color: #cde2f7;");
    tel_v->addWidget(telemetry_label_);
    ctrl_lay->addWidget(tel_box);

    // Live Bidirectional Print Parameter Tuning (Host <-> Printer, zero upload needed!)
    auto* live_param_box = new QGroupBox("Live Printer Parameter Sync (No Upload Required)");
    auto* lp_grid = new QGridLayout(live_param_box);
    live_exp_spin_      = make_dspin(0.3, 30.0, 0.1, 2, " s"); live_exp_spin_->setValue(2.2);
    live_bot_exp_spin_  = make_dspin(5.0, 120.0, 1.0, 1, " s"); live_bot_exp_spin_->setValue(26.0);
    live_loff_spin_     = make_dspin(0.5, 20.0, 0.5, 1, " s"); live_loff_spin_->setValue(1.5);
    live_lift_h_spin_   = make_dspin(2.0, 20.0, 0.5, 1, " mm"); live_lift_h_spin_->setValue(5.5);
    live_lift_spd_spin_ = make_dspin(20.0, 600.0, 10.0, 0, " mm/m"); live_lift_spd_spin_->setValue(120.0);
    live_bot_layers_spin_ = new QSpinBox(); live_bot_layers_spin_->setRange(1, 20); live_bot_layers_spin_->setValue(4);
    live_pwm_spin_      = new QSpinBox(); live_pwm_spin_->setRange(0, 255); live_pwm_spin_->setValue(255);

    lp_grid->addWidget(new QLabel("Normal Exp:"), 0, 0); lp_grid->addWidget(live_exp_spin_, 0, 1);
    lp_grid->addWidget(new QLabel("Bottom Exp:"), 0, 2); lp_grid->addWidget(live_bot_exp_spin_, 0, 3);
    lp_grid->addWidget(new QLabel("Light-Off:"),  1, 0); lp_grid->addWidget(live_loff_spin_, 1, 1);
    lp_grid->addWidget(new QLabel("Lift Height:"),1, 2); lp_grid->addWidget(live_lift_h_spin_, 1, 3);
    lp_grid->addWidget(new QLabel("Lift Speed:"), 2, 0); lp_grid->addWidget(live_lift_spd_spin_, 2, 1);
    lp_grid->addWidget(new QLabel("Bot Layers:"), 2, 2); lp_grid->addWidget(live_bot_layers_spin_, 2, 3);
    lp_grid->addWidget(new QLabel("UV PWM:"),     3, 0); lp_grid->addWidget(live_pwm_spin_, 3, 1);

    btn_live_read_ = new QPushButton("Read From Printer");
    btn_live_push_ = new QPushButton("Push Live to Printer");
    btn_live_push_->setStyleSheet("background-color: #2f5d8c; font-weight: bold;");
    connect(btn_live_read_, &QPushButton::clicked, this, &CompanionWindow::on_sync_live_params_from_printer);
    connect(btn_live_push_, &QPushButton::clicked, this, &CompanionWindow::on_push_live_params_to_printer);
    lp_grid->addWidget(btn_live_read_, 4, 0, 1, 2);
    lp_grid->addWidget(btn_live_push_, 4, 2, 1, 2);
    ctrl_lay->addWidget(live_param_box);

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
    ctrl_scroll->setWidget(tab_ctrl);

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
    raw_json_edit_ = new QLineEdit(R"({"cmd":"VERSION_CHECK"})");
    raw_send_btn_ = new QPushButton("Send JSON");
    auto* copy_log_btn = new QPushButton("Copy Log");
    auto* clear_log_btn = new QPushButton("Clear");
    connect(raw_send_btn_, &QPushButton::clicked, this, &CompanionWindow::on_send_raw_json);
    connect(raw_json_edit_, &QLineEdit::returnPressed, this, &CompanionWindow::on_send_raw_json);
    connect(copy_log_btn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(console_log_->toPlainText());
        statusBar()->showMessage("Copied WiFi JSON Log to clipboard.", 3000);
    });
    connect(clear_log_btn, &QPushButton::clicked, console_log_, &QPlainTextEdit::clear);
    raw_row->addWidget(raw_json_edit_, 1);
    raw_row->addWidget(raw_send_btn_);
    raw_row->addWidget(copy_log_btn);
    raw_row->addWidget(clear_log_btn);
    con_lay->addWidget(console_log_, 1);
    con_lay->addLayout(raw_row);

    right_tabs->addTab(ctrl_scroll, "Printer Control");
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
        crc_badge_->setText(QString("CRC32 MISMATCH (0x%1 != 0x%2)")
            .arg(inf.stored_crc32, 8, 16, QChar('0'))
            .arg(inf.computed_crc32, 8, 16, QChar('0')));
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
        doc_thumb_img_ = thumb;
        thumb_label_->setPixmap(QPixmap::fromImage(thumb).scaled(124, 124, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        doc_thumb_img_ = QImage();
        thumb_label_->setText("No Preview");
    }
    last_live_preview_layer_ = -1;
    refresh_live_print_preview(last_status_, true);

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
    const QString pw = pass_edit_->text();
    if (pw.size() > 8) {
        statusBar()->showMessage(
            "Warning: Creality Halot firmware returns TOKEN_ERROR for passwords longer than 8 characters!", 7000);
    }
    token_error_banner_->setVisible(false);
    pass_edit_->setStyleSheet("");
    save_settings();
    wifi_->connect_to_printer(ip_edit_->text().trimmed(),
                              static_cast<quint16>(port_spin_->value()),
                              pw);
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

void CompanionWindow::on_sync_live_params_from_printer() {
    const auto& st = wifi_->status();
    if (st.current_exposure_s > 0.0) live_exp_spin_->setValue(st.current_exposure_s);
    if (st.bottom_exposure_s > 0.0)  live_bot_exp_spin_->setValue(st.bottom_exposure_s);
    if (st.light_off_s > 0.0)        live_loff_spin_->setValue(st.light_off_s);
    if (st.lift_height_mm > 0.0)     live_lift_h_spin_->setValue(st.lift_height_mm);
    if (st.lift_speed_mm_m > 0.0)    live_lift_spd_spin_->setValue(st.lift_speed_mm_m);
    if (st.bottom_layers > 0)        live_bot_layers_spin_->setValue(static_cast<int>(st.bottom_layers));
    live_pwm_spin_->setValue(static_cast<int>(st.uv_pwm));
    statusBar()->showMessage("Synced live print parameters from Halot R6 telemetry.", 4000);
}

void CompanionWindow::on_push_live_params_to_printer() {
    LivePrintParams p;
    p.normal_exposure_s = live_exp_spin_->value();
    p.bottom_exposure_s = live_bot_exp_spin_->value();
    p.light_off_s       = live_loff_spin_->value();
    p.lift_height_mm    = live_lift_h_spin_->value();
    p.lift_speed_mm_m   = live_lift_spd_spin_->value();
    p.bottom_layers     = static_cast<uint32_t>(live_bot_layers_spin_->value());
    p.uv_pwm            = static_cast<uint32_t>(live_pwm_spin_->value());
    wifi_->push_live_print_params(p);
    statusBar()->showMessage(
        QString("Pushed live params to Halot R6 (Exp %1 s, Bot %2 s x%3, Lift %4 mm @ %5 mm/m).")
            .arg(p.normal_exposure_s, 0, 'f', 2)
            .arg(p.bottom_exposure_s, 0, 'f', 1)
            .arg(p.bottom_layers)
            .arg(p.lift_height_mm, 0, 'f', 1)
            .arg(p.lift_speed_mm_m, 0, 'f', 0),
        4500);
}

void CompanionWindow::on_token_error(const QString& detail) {
    token_error_banner_->setText("TOKEN ERROR: " + detail);
    token_error_banner_->setVisible(true);
    pass_edit_->setStyleSheet("background-color: #2b1414; border: 2px solid #e55353; color: #ffd6d6;");
    statusBar()->showMessage("Halot R6 TOKEN_ERROR — check your 1-8 char HALOT BOX Password on the printer.", 8000);
}

void CompanionWindow::on_connection_changed(bool connected, const QString& msg) {
    if (!connected) {
        live_params_synced_once_ = false;
        if (elapsed_running_) {
            elapsed_accum_ms_ += elapsed_seg_clock_.elapsed();
            elapsed_running_ = false;
        }
        elapsed_tick_timer_->stop();
        elapsed_state_tag_ = "OFFLINE";
        refresh_elapsed_hud();
    }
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
    btn_ping_now_->setEnabled(connected);
    btn_live_read_->setEnabled(connected);
    btn_live_push_->setEnabled(connected);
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
    last_status_ = st;
    update_elapsed_timer_from_status(st);

    const QString upper = st.state.toUpper();
    printer_state_badge_->setText(st.connected ? (st.machine_name + " — " + upper) : upper);

    QString bg = "#2c3340", fg = "#dde4ef";
    if (st.token_error || st.state == "TOKEN_ERROR" || st.state == "Error") { bg = "#7a1f1f"; fg = "#ffcdd2"; }
    else if (st.state == "Printing") { bg = "#1e5631"; fg = "#b9f6ca"; }
    else if (st.state == "Paused" || st.state == "VatClean" || st.state == "UvTest") { bg = "#6b4b18"; fg = "#ffe082"; }
    else if (st.connected) { bg = "#1e4466"; fg = "#c4e2ff"; }
    printer_state_badge_->setStyleSheet(
        QString("padding: 8px; border-radius: 5px; background: %1; color: %2; font-size: 13px; font-weight: bold;")
            .arg(bg, fg));

    if (st.connected && !st.token_error && st.authenticated && st.rx_packets > 0 && token_error_banner_->isVisible()) {
        token_error_banner_->setVisible(false);
        pass_edit_->setStyleSheet("");
    }

    if (link_telemetry_badge_) {
        const QString rtt_str = (st.rtt_ms >= 0.0) ? QString("%1 ms").arg(st.rtt_ms, 0, 'f', 1) : "-- ms";
        const QString rssi_str = (st.wifi_rssi_dbm != 0) ? QString("%1 dBm").arg(st.wifi_rssi_dbm) : "N/A";
        const QString health = !st.connected ? "OFFLINE"
                             : st.token_error ? "TOKEN_ERROR"
                             : (st.rx_packets == 0 && st.tx_packets > 0) ? "NO REPLY YET"
                             : st.link_stale ? "STALE"
                             : (st.rtt_ms >= 0.0 && st.rtt_ms > 150.0) ? "SLOW" : "LIVE";
        link_telemetry_badge_->setText(
            QString("Link: %1  |  TX: %2  RX: %3  |  RTT: %4  |  WiFi: %5  |  Seq #%6")
                .arg(health).arg(st.tx_packets).arg(st.rx_packets).arg(rtt_str, rssi_str).arg(st.heartbeat_seq));
        link_telemetry_badge_->setStyleSheet(
            (!st.connected || st.link_stale || st.token_error || (st.rx_packets == 0 && st.tx_packets >= 2))
                ? "background: #3d2222; color: #ffcdd2; padding: 4px 6px; border-radius: 3px; font-weight: bold;"
                : "background: #172b22; color: #8ef0b4; padding: 4px 6px; border-radius: 3px; font-weight: bold;");
    }

    if (st.connected && !st.token_error && !live_params_synced_once_ && st.current_exposure_s > 0.0) {
        live_params_synced_once_ = true;
        live_exp_spin_->setValue(st.current_exposure_s);
        if (st.bottom_exposure_s > 0.0) live_bot_exp_spin_->setValue(st.bottom_exposure_s);
        if (st.light_off_s > 0.0)       live_loff_spin_->setValue(st.light_off_s);
        if (st.lift_height_mm > 0.0)    live_lift_h_spin_->setValue(st.lift_height_mm);
        if (st.lift_speed_mm_m > 0.0)   live_lift_spd_spin_->setValue(st.lift_speed_mm_m);
        if (st.bottom_layers > 0)       live_bot_layers_spin_->setValue(static_cast<int>(st.bottom_layers));
        live_pwm_spin_->setValue(static_cast<int>(st.uv_pwm));
    }

    print_prog_bar_->setValue(static_cast<int>(std::clamp(st.progress_percent * 10.0, 0.0, 1000.0)));
    print_prog_bar_->setFormat(QString("%1%  (Layer %2 / %3)")
        .arg(st.progress_percent, 0, 'f', 1).arg(st.current_layer).arg(st.total_layers));

    // Update Hero Print HUD tiles
    if (hud_remaining_val_) {
        const bool active = (st.state == "Printing" || st.state == "Paused");
        hud_remaining_val_->setText((active || st.remaining_s > 0) ? fmt_duration(st.remaining_s) : "--:--:--");
        hud_remaining_sub_->setText(active
            ? (st.state == "Paused" ? "Paused" : (st.active_file.isEmpty() ? "Printing" : QFileInfo(st.active_file).fileName()))
            : st.state);
    }
    if (hud_layer_val_) {
        hud_layer_val_->setText(QString("%1 / %2").arg(st.current_layer).arg(st.total_layers));
        const double z_cur = (st.has_z_pos && st.z_pos_mm > 0.0)
            ? st.z_pos_mm
            : (st.layer_thickness_mm > 0.0 ? st.current_layer * st.layer_thickness_mm : 0.0);
        hud_layer_sub_->setText(z_cur > 0.0
            ? QString("%1%  •  Z %2 mm").arg(st.progress_percent, 0, 'f', 1).arg(z_cur, 0, 'f', 2)
            : QString("%1%").arg(st.progress_percent, 0, 'f', 1));
    }
    refresh_elapsed_hud();
    refresh_live_print_preview(st, false);

    const QString z_str    = st.has_z_pos    ? QString("%1 mm").arg(st.z_pos_mm, 0, 'f', 2) : "N/A";
    const QString led_str  = st.has_led_temp ? QString("%1 C").arg(st.led_temp_c, 0, 'f', 1) : "N/A";
    const QString vat_str  = st.has_vat_temp ? QString("%1 C").arg(st.vat_temp_c, 0, 'f', 1) : "N/A";
    const QString uv_str   = st.has_uv_status ? QString("%1 (PWM %2/255)").arg(st.uv_light_on ? "ON (405 nm)" : "OFF").arg(st.uv_pwm) : "N/A";
    const QString fan_str  = st.has_fan_rpm  ? QString("%1 RPM").arg(st.fan_rpm) : "N/A";
    const QString stor_str = st.has_storage  ? QString("%1 / %2 MB").arg(st.storage_free_mb, 0, 'f', 0).arg(st.storage_total_mb, 0, 'f', 0) : "N/A";
    const QString lh_str   = (st.layer_thickness_mm > 0.0) ? QString("%1 mm").arg(st.layer_thickness_mm, 0, 'f', 3) : "--";
    const QString cam_str  = (st.camera_state >= 0) ? (st.camera_state > 0 ? "Ready (1)" : "Off (0)") : "N/A";
    const QString mode_str = (st.print_mode >= 0) ? (st.print_mode == 0 ? "Standard (0)" : QString("Fast (%1)").arg(st.print_mode)) : "N/A";
    const QString exp_str  = st.has_print_params
        ? QString("%1 s (Bot %2 s x%3, Light-Off %4 s, Lift %5 mm @ %6 mm/m)")
              .arg(st.current_exposure_s, 0, 'f', 2).arg(st.bottom_exposure_s, 0, 'f', 1)
              .arg(st.bottom_layers).arg(st.light_off_s, 0, 'f', 1)
              .arg(st.lift_height_mm, 0, 'f', 1).arg(st.lift_speed_mm_m, 0, 'f', 0)
        : (st.connected && st.rx_packets > 0 && st.state == "Idle")
            ? "Idle (Halot R6 populates exposure/layer telemetry once printing starts)"
            : "Waiting for printer telemetry...";

    telemetry_label_->setText(QString(
        "Printer: %1  (Firmware: %2)  |  Camera: %3  |  Mode: %4  |  Resin: %5\n"
        "Active File: %6  |  Layer Height: %7\n"
        "Layer Progress: %8 / %9 (%10%)  |  Elapsed: %11  |  Rem: %12\n"
        "Live Print Params: %13\n"
        "Sensors (if supported): Z: %14 | LED: %15 | Vat: %16 | UV: %17 | Fan: %18 | Storage: %19\n"
        "Last RX: %20")
        .arg(st.machine_name, st.firmware, cam_str, mode_str, st.resin_name.isEmpty() ? "--" : st.resin_name)
        .arg(st.active_file.isEmpty() ? "--" : st.active_file)
        .arg(lh_str)
        .arg(st.current_layer).arg(st.total_layers).arg(st.progress_percent, 0, 'f', 1)
        .arg(fmt_duration(current_elapsed_seconds()), fmt_duration(st.remaining_s))
        .arg(exp_str)
        .arg(z_str, led_str, vat_str, uv_str, fan_str, stor_str)
        .arg(st.last_rx_preview.isEmpty() ? "--" : st.last_rx_preview));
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

uint64_t CompanionWindow::current_elapsed_seconds() const {
    qint64 total_ms = elapsed_accum_ms_;
    if (elapsed_running_) {
        const qint64 seg_ms = elapsed_seg_clock_.elapsed();
        total_ms += has_printing_remain_ref_ ? std::min<qint64>(seg_ms, 65000) : seg_ms;
    }
    return static_cast<uint64_t>(std::max<qint64>(0, total_ms / 1000));
}

void CompanionWindow::update_elapsed_timer_from_status(const HalotPrinterStatus& st) {
    if (!st.connected) {
        if (elapsed_running_) {
            elapsed_accum_ms_ = static_cast<qint64>(current_elapsed_seconds()) * 1000;
            elapsed_running_ = false;
        }
        elapsed_tick_timer_->stop();
        elapsed_state_tag_ = "OFFLINE";
        return;
    }

    const QString printer_base = QFileInfo(st.active_file).fileName();
    const QString job_key = printer_base.toLower() + "#" + QString::number(st.total_layers);
    const bool matched_doc = doc_.is_loaded() && !printer_base.isEmpty() &&
                             (printer_base.compare(QString::fromStdString(doc_.file_name()), Qt::CaseInsensitive) == 0);
    const uint32_t doc_total_s = matched_doc ? doc_.info().print_time_s : 0;

    if (st.state == "Printing") {
        const bool is_new_job = (elapsed_state_tag_ == "IDLE" || elapsed_state_tag_ == "DONE" ||
                                 elapsed_state_tag_ == "STOPPED") ||
                                (!st.active_file.isEmpty() && !elapsed_job_key_.isEmpty() &&
                                 job_key != elapsed_job_key_);
        const bool was_paused_or_offline = (!elapsed_running_ && !is_new_job);

        if (is_new_job) {
            elapsed_job_key_ = job_key;
            elapsed_total_ref_s_ = 0;
            has_printing_remain_ref_ = false;
            last_printing_remain_s_ = st.remaining_s;

            if (st.remaining_s > 0) {
                if (doc_total_s > st.remaining_s) {
                    elapsed_total_ref_s_ = doc_total_s;
                } else if (st.current_layer > 1 && st.total_layers > st.current_layer) {
                    const double frac = std::clamp(
                        static_cast<double>(st.current_layer) / static_cast<double>(st.total_layers),
                        0.0, 0.98);
                    elapsed_total_ref_s_ = static_cast<uint32_t>(
                        std::llround(static_cast<double>(st.remaining_s) / std::max(0.02, 1.0 - frac)));
                } else {
                    elapsed_total_ref_s_ = st.remaining_s;
                }
                const uint32_t ref_elapsed_s = (elapsed_total_ref_s_ > st.remaining_s)
                    ? (elapsed_total_ref_s_ - st.remaining_s) : 0;
                elapsed_accum_ms_ = static_cast<qint64>(std::max(ref_elapsed_s, st.elapsed_s)) * 1000;
                has_printing_remain_ref_ = true;
            } else {
                elapsed_accum_ms_ = (st.elapsed_s > 0) ? static_cast<qint64>(st.elapsed_s) * 1000 : 0;
            }
            elapsed_seg_clock_.start();
            elapsed_running_ = true;
            elapsed_tick_timer_->start();
        } else {
            const uint64_t cur_el_s = current_elapsed_seconds();
            if (st.remaining_s > 0) {
                if (was_paused_or_offline) {
                    last_printing_remain_s_ = st.remaining_s;
                    elapsed_total_ref_s_ = static_cast<uint32_t>(cur_el_s) + st.remaining_s;
                    has_printing_remain_ref_ = true;
                    elapsed_seg_clock_.start();
                    elapsed_running_ = true;
                    elapsed_tick_timer_->start();
                } else if (!has_printing_remain_ref_) {
                    elapsed_total_ref_s_ = (doc_total_s > st.remaining_s)
                        ? doc_total_s
                        : (static_cast<uint32_t>(cur_el_s) + st.remaining_s);
                    last_printing_remain_s_ = st.remaining_s;
                    has_printing_remain_ref_ = true;
                    if (elapsed_total_ref_s_ > st.remaining_s) {
                        const qint64 ref_ms = static_cast<qint64>(elapsed_total_ref_s_ - st.remaining_s) * 1000;
                        if (ref_ms > elapsed_accum_ms_) {
                            elapsed_accum_ms_ = ref_ms;
                            elapsed_seg_clock_.start();
                        }
                    }
                } else if (st.remaining_s < last_printing_remain_s_) {
                    const uint32_t delta_rem = last_printing_remain_s_ - st.remaining_s;
                    const qint64 by_delta_ms = elapsed_accum_ms_ + static_cast<qint64>(delta_rem) * 1000;
                    const qint64 by_total_ms = (elapsed_total_ref_s_ > st.remaining_s)
                        ? static_cast<qint64>(elapsed_total_ref_s_ - st.remaining_s) * 1000 : 0;
                    elapsed_accum_ms_ = std::max(by_delta_ms, by_total_ms);
                    last_printing_remain_s_ = st.remaining_s;
                    elapsed_seg_clock_.start();
                } else if (st.remaining_s > last_printing_remain_s_) {
                    elapsed_accum_ms_ = static_cast<qint64>(cur_el_s) * 1000;
                    elapsed_total_ref_s_ = static_cast<uint32_t>(cur_el_s) + st.remaining_s;
                    last_printing_remain_s_ = st.remaining_s;
                    elapsed_seg_clock_.start();
                }
            }
            if (!elapsed_running_) {
                elapsed_seg_clock_.start();
                elapsed_running_ = true;
                elapsed_tick_timer_->start();
            }
        }
        elapsed_state_tag_ = has_printing_remain_ref_ ? "PRINTING (REF REM)" : "PRINTING";
    } else if (st.state == "Paused") {
        if (elapsed_running_) {
            elapsed_accum_ms_ = static_cast<qint64>(current_elapsed_seconds()) * 1000;
            elapsed_running_ = false;
        }
        elapsed_tick_timer_->stop();
        elapsed_state_tag_ = "PAUSED";
    } else if (st.state == "Finished" || st.state == "Completed") {
        if (elapsed_running_) {
            elapsed_accum_ms_ = static_cast<qint64>(current_elapsed_seconds()) * 1000;
            elapsed_running_ = false;
        }
        if (has_printing_remain_ref_ && elapsed_total_ref_s_ > 0 && st.remaining_s == 0) {
            elapsed_accum_ms_ = std::max(elapsed_accum_ms_, static_cast<qint64>(elapsed_total_ref_s_) * 1000);
        }
        elapsed_tick_timer_->stop();
        elapsed_state_tag_ = "DONE";
    } else if (st.state == "Stopped" || st.state == "Error") {
        if (elapsed_running_) {
            elapsed_accum_ms_ = static_cast<qint64>(current_elapsed_seconds()) * 1000;
            elapsed_running_ = false;
        }
        elapsed_tick_timer_->stop();
        elapsed_state_tag_ = st.state.toUpper();
    } else {
        // Idle
        if (elapsed_running_) {
            elapsed_accum_ms_ = static_cast<qint64>(current_elapsed_seconds()) * 1000;
            elapsed_running_ = false;
        }
        elapsed_tick_timer_->stop();
        if (st.active_file.isEmpty()) {
            elapsed_accum_ms_ = 0;
            elapsed_total_ref_s_ = 0;
            last_printing_remain_s_ = 0;
            has_printing_remain_ref_ = false;
            elapsed_job_key_.clear();
        }
        elapsed_state_tag_ = "IDLE";
    }
}

void CompanionWindow::refresh_elapsed_hud() {
    if (!hud_elapsed_val_ || !hud_elapsed_sub_) return;
    hud_elapsed_val_->setText(fmt_duration(current_elapsed_seconds()));
    hud_elapsed_sub_->setText(elapsed_state_tag_);
    const QString col = elapsed_state_tag_.startsWith("PRINTING") ? "#8ef0b4"
                      : (elapsed_state_tag_ == "PAUSED")  ? "#ffe082"
                      : "#9bb0c9";
    hud_elapsed_sub_->setStyleSheet(QString("border: none; color: %1; font-size: 10px; font-weight: bold;").arg(col));
}

void CompanionWindow::refresh_live_print_preview(const HalotPrinterStatus& st, bool force) {
    if (!live_thumb_label_ || !live_slice_label_ || !live_preview_caption_) return;

    const bool active = (st.state == "Printing" || st.state == "Paused");
    const QString printer_base = QFileInfo(st.active_file).fileName();
    const QString doc_base = doc_.is_loaded() ? QString::fromStdString(doc_.file_name()) : QString();
    const bool matched = doc_.is_loaded() && active && !printer_base.isEmpty() &&
                         (printer_base.compare(doc_base, Qt::CaseInsensitive) == 0);

    if (active && !matched) {
        live_thumb_label_->setPixmap(QPixmap());
        live_thumb_label_->setText("Not Loaded");
        live_slice_label_->setPixmap(QPixmap());
        live_slice_label_->setText("Layer " + QString::number(st.current_layer));
        live_preview_caption_->setText(QString(
            "Printing: %1 (Layer %2 / %3)\n"
            "Open the matching local .cxdlpv4 file to display its 3D miniature and live UV layer slice.\n"
            "(Halot R6 WiFi :18188 does not transfer thumbnails/layers back from printer flash.)")
            .arg(printer_base.isEmpty() ? "(unknown)" : printer_base)
            .arg(st.current_layer).arg(st.total_layers));
        btn_load_matching_->setVisible(true);
        last_live_preview_layer_ = -1;
        return;
    }

    if (!doc_.is_loaded()) {
        live_thumb_label_->setPixmap(QPixmap());
        live_thumb_label_->setText("No Preview");
        live_slice_label_->setPixmap(QPixmap());
        live_slice_label_->setText("No Slice");
        live_preview_caption_->setText(
            "No .cxdlpv4 file loaded.\n"
            "Open or drop a .cxdlpv4 file to preview the 3D model miniature and track the active UV layer slice.");
        btn_load_matching_->setVisible(true);
        last_live_preview_layer_ = -1;
        return;
    }

    // Show enlarged 3D miniature from loaded doc_
    if (!doc_thumb_img_.isNull()) {
        live_thumb_label_->setPixmap(
            QPixmap::fromImage(doc_thumb_img_).scaled(190, 190, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        live_thumb_label_->setText("No Thumb");
    }

    const int n_layers = static_cast<int>(doc_.layers().size());
    int target_idx = 0;
    if (matched && n_layers > 0) {
        // Halot R6 curSliceLayer is 1-based during printing; clamp safely to [0, n_layers - 1]
        target_idx = std::clamp(static_cast<int>(st.current_layer > 0 ? st.current_layer - 1 : 0), 0, n_layers - 1);
    }

    if (force || last_live_preview_file_ != doc_base || last_live_preview_layer_ != target_idx) {
        last_live_preview_file_ = doc_base;
        last_live_preview_layer_ = target_idx;
        if (n_layers > 0) {
            std::vector<uint8_t> gray7;
            uint64_t cured_px = 0;
            double area_mm2 = 0.0;
            if (doc_.decode_layer(static_cast<uint32_t>(target_idx), gray7, &cured_px, &area_mm2)) {
                const int w = doc_.info().res_x;
                const int h = doc_.info().res_y;
                const int step = std::max(1, std::max(w, h) / 320);
                const int dw = std::max(1, w / step);
                const int dh = std::max(1, h / step);
                QImage img(dw, dh, QImage::Format_RGB888);
                for (int y = 0; y < dh; ++y) {
                    uchar* row = img.scanLine(y);
                    const int sy = (dh - 1 - y) * step;
                    for (int x = 0; x < dw; ++x) {
                        const uint8_t g = gray7[static_cast<std::size_t>(sy) * w + x * step];
                        if (g == 0) {
                            row[x * 3 + 0] = 8; row[x * 3 + 1] = 10; row[x * 3 + 2] = 16;
                        } else {
                            const int lum = std::min(255, static_cast<int>(g) * 2);
                            row[x * 3 + 0] = static_cast<uchar>(lum * 72 / 100);
                            row[x * 3 + 1] = static_cast<uchar>(lum * 90 / 100);
                            row[x * 3 + 2] = static_cast<uchar>(lum);
                        }
                    }
                }
                live_slice_label_->setPixmap(
                    QPixmap::fromImage(img).scaled(190, 190, Qt::KeepAspectRatio, Qt::SmoothTransformation));

                const auto& le = doc_.layers()[static_cast<std::size_t>(target_idx)];
                if (matched) {
                    live_preview_caption_->setText(QString(
                        "LIVE SYNCED: %1\n"
                        "Active Slice: Layer %2 / %3 (Z = %4 mm)\n"
                        "UV Area: %5 mm^2  |  Exp: %6 s")
                        .arg(doc_base).arg(target_idx + 1).arg(n_layers)
                        .arg(le.z_mm, 0, 'f', 2).arg(area_mm2, 0, 'f', 1).arg(le.exposure_s, 0, 'f', 2));
                } else {
                    live_preview_caption_->setText(QString(
                        "Loaded Locally (Idle): %1\n"
                        "Layer 1 / %2 preview ready (Z = %3 mm, Area %4 mm^2).\n"
                        "Starts live-tracking layers automatically when printed.")
                        .arg(doc_base).arg(n_layers).arg(le.z_mm, 0, 'f', 2).arg(area_mm2, 0, 'f', 1));
                }
            }
        }
    }
    btn_load_matching_->setVisible(!matched);
}

void CompanionWindow::load_settings() {
    QSettings s("stl-clo", "halot-r6-companion");
    ip_edit_->setText(s.value("wifi/ip", "192.168.1.100").toString());
    port_spin_->setValue(s.value("wifi/port", 18188).toInt());
    pass_edit_->setText(s.value("wifi/password", "").toString());
    last_dir_ = s.value("ui/last_dir", "").toString();
}

void CompanionWindow::save_settings() const {
    QSettings s("stl-clo", "halot-r6-companion");
    s.setValue("wifi/ip", ip_edit_->text().trimmed());
    s.setValue("wifi/port", port_spin_->value());
    s.setValue("wifi/password", pass_edit_->text());
    s.setValue("ui/last_dir", last_dir_);
}

} // namespace halot
