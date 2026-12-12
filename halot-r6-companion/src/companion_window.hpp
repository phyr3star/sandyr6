#pragma once

#include "cxdlpv4_document.hpp"
#include "halot_wifi_client.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>

namespace halot {

// Lightweight pure-QPainter rolling sparkline graph for live LED Temp, Z-Height & WiFi RTT telemetry
class TelemetryGraphWidget : public QWidget {
    Q_OBJECT
public:
    explicit TelemetryGraphWidget(QWidget* parent = nullptr);
    void set_samples(const QVector<TelemetrySample>& samples);
protected:
    void paintEvent(QPaintEvent* event) override;
private:
    QVector<TelemetrySample> samples_;
};

class CompanionWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit CompanionWindow(QWidget* parent = nullptr);
    ~CompanionWindow() override = default;

    void open_cxdlpv4_path(const QString& path);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private slots:
    // File & .cxdlpv4 viewer actions
    void on_open_cxdlpv4();
    void on_save_patched_cxdlpv4();
    void on_layer_changed(int layer_zero_based);
    void on_toggle_play_layers();
    void on_play_tick();
    void on_scan_peak_peel();

    // Offline WiFi connection & discovery
    void on_scan_wifi();
    void on_discovered_combo_changed(int idx);
    void on_connect_toggle();
    void on_simulator_toggle(bool checked);
    void on_send_to_printer(bool start_immediately);

    // Printer control actions
    void on_start_selected_remote_file();
    void on_delete_selected_remote_file();
    void on_stop_print_clicked();
    void on_send_raw_json();
    void on_sync_live_params_from_printer();
    void on_push_live_params_to_printer();

    // Client signals
    void on_connection_changed(bool connected, const QString& msg);
    void on_token_error(const QString& detail);
    void on_status_updated(const HalotPrinterStatus& st);
    void on_file_list_updated(const QVector<PrinterFileEntry>& files);
    void on_printer_discovered(const DiscoveredPrinter& p);
    void on_discovery_finished(int count);
    void on_upload_progress(quint64 sent, quint64 total, const QString& text);
    void on_upload_finished(bool ok, const QString& msg);
    void on_protocol_log(const QString& dir, const QString& payload);

private:
    void setup_dark_theme();
    void setup_menus();
    void setup_ui();
    void refresh_document_ui();
    void render_layer(uint32_t idx);
    void update_layer_pixmap();
    void update_elapsed_timer_from_status(const HalotPrinterStatus& st);
    void refresh_elapsed_hud();
    void refresh_live_print_preview(const HalotPrinterStatus& st, bool force = false);
    uint64_t current_elapsed_seconds() const;
    void update_control_enabled_states(bool connected);
    void load_settings();
    void save_settings() const;

    Cxdlpv4Document doc_;
    HalotWifiClient* wifi_ = nullptr;
    HalotR6SimulatorServer* simulator_ = nullptr;

    // Top offline connection bar
    QLabel* offline_badge_ = nullptr;
    QCheckBox* strict_lan_cb_ = nullptr;
    QPushButton* scan_btn_ = nullptr;
    QComboBox* discovered_combo_ = nullptr;
    QLineEdit* ip_edit_ = nullptr;
    QSpinBox* port_spin_ = nullptr;
    QLineEdit* pass_edit_ = nullptr;
    QPushButton* connect_btn_ = nullptr;
    QPushButton* sim_btn_ = nullptr;

    // Left panel: .cxdlpv4 inspector & layer viewer
    QLabel* file_title_label_ = nullptr;
    QLabel* crc_badge_ = nullptr;
    QLabel* file_meta_label_ = nullptr;
    QLabel* thumb_label_ = nullptr;
    QLabel* layer_canvas_ = nullptr;
    QLabel* layer_info_label_ = nullptr;
    QSlider* layer_slider_ = nullptr;
    QSpinBox* layer_spin_ = nullptr;
    QPushButton* play_btn_ = nullptr;
    QPushButton* peak_btn_ = nullptr;
    QTimer* play_timer_ = nullptr;
    QImage current_layer_img_;

    // Offline .cxdlpv4 parameter patcher + transfer
    QDoubleSpinBox* patch_exp_spin_ = nullptr;
    QDoubleSpinBox* patch_bot_exp_spin_ = nullptr;
    QDoubleSpinBox* patch_loff_spin_ = nullptr;
    QDoubleSpinBox* patch_lift_h_spin_ = nullptr;
    QDoubleSpinBox* patch_lift_spd_spin_ = nullptr;
    QDoubleSpinBox* patch_ret_spd_spin_ = nullptr;
    QComboBox* upload_transport_combo_ = nullptr;
    QPushButton* save_patch_btn_ = nullptr;
    QPushButton* send_btn_ = nullptr;
    QPushButton* send_print_btn_ = nullptr;
    QPushButton* cancel_upload_btn_ = nullptr;
    QProgressBar* upload_bar_ = nullptr;

    // Right panel: Printer telemetry & control
    QLabel* printer_state_badge_ = nullptr;
    QLabel* token_error_banner_ = nullptr;
    QLabel* link_telemetry_badge_ = nullptr;
    QLabel* hud_remaining_val_ = nullptr;
    QLabel* hud_remaining_sub_ = nullptr;
    QLabel* hud_layer_val_ = nullptr;
    QLabel* hud_layer_sub_ = nullptr;
    QLabel* hud_elapsed_val_ = nullptr;
    QLabel* hud_elapsed_sub_ = nullptr;
    QLabel* live_thumb_label_ = nullptr;
    QLabel* live_slice_label_ = nullptr;
    QLabel* live_preview_caption_ = nullptr;
    QPushButton* btn_load_matching_ = nullptr;
    QTimer* elapsed_tick_timer_ = nullptr;
    QElapsedTimer elapsed_seg_clock_;
    qint64 elapsed_accum_ms_ = 0;
    uint32_t elapsed_total_ref_s_ = 0;
    uint32_t last_printing_remain_s_ = 0;
    bool has_printing_remain_ref_ = false;
    bool elapsed_running_ = false;
    QString elapsed_state_tag_ = "IDLE";
    QString elapsed_job_key_;
    QString last_live_preview_file_;
    int last_live_preview_layer_ = -1;
    QImage doc_thumb_img_;
    HalotPrinterStatus last_status_{};
    QCheckBox* live_telemetry_cb_ = nullptr;
    QCheckBox* auto_reconnect_cb_ = nullptr;
    QComboBox* telemetry_rate_combo_ = nullptr;
    QComboBox* dialect_combo_ = nullptr;
    QPushButton* btn_ping_now_ = nullptr;
    TelemetryGraphWidget* telemetry_graph_ = nullptr;
    QLabel* telemetry_label_ = nullptr;
    QProgressBar* print_prog_bar_ = nullptr;
    QDoubleSpinBox* live_exp_spin_ = nullptr;
    QDoubleSpinBox* live_bot_exp_spin_ = nullptr;
    QDoubleSpinBox* live_loff_spin_ = nullptr;
    QDoubleSpinBox* live_lift_h_spin_ = nullptr;
    QDoubleSpinBox* live_lift_spd_spin_ = nullptr;
    QSpinBox* live_bot_layers_spin_ = nullptr;
    QSpinBox* live_pwm_spin_ = nullptr;
    QPushButton* btn_live_read_ = nullptr;
    QPushButton* btn_live_push_ = nullptr;
    bool live_params_synced_once_ = false;
    QPushButton* btn_pause_ = nullptr;
    QPushButton* btn_resume_ = nullptr;
    QPushButton* btn_stop_ = nullptr;
    QPushButton* btn_refresh_ = nullptr;
    QVector<QPushButton*> jog_buttons_;
    QSpinBox* vat_clean_spin_ = nullptr;
    QSpinBox* uv_test_spin_ = nullptr;
    QPushButton* btn_vat_clean_ = nullptr;
    QPushButton* btn_uv_test_ = nullptr;
    QPushButton* btn_uv_off_ = nullptr;

    // On-printer files tab
    QTableWidget* files_table_ = nullptr;
    QPushButton* btn_files_refresh_ = nullptr;
    QPushButton* btn_files_print_ = nullptr;
    QPushButton* btn_files_delete_ = nullptr;

    // Raw JSON console tab
    QPlainTextEdit* console_log_ = nullptr;
    QLineEdit* raw_json_edit_ = nullptr;
    QPushButton* raw_send_btn_ = nullptr;

    QString last_dir_;
};

} // namespace halot
