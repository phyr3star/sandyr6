#pragma once

#include "halot_websocket.hpp"

#include <QByteArray>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QVector>

namespace halot {

struct DiscoveredPrinter {
    QString ip;
    quint16 port = 18188;
    QString name = "HALOT-R6";
    QString source; // "UDP Broadcast", "LAN Scan :18188", or "Local Simulator"
};

struct PrinterFileEntry {
    QString name;
    QString full_path;
    quint64 size_bytes = 0;
    uint32_t layer_count = 0;
};

struct HalotPrinterStatus {
    bool connected = false;
    bool authenticated = true;
    QString machine_name = "HALOT-R6";
    QString firmware = "--";
    QString state = "Disconnected"; // Idle, Printing, Paused, Finished, VatClean, UvTest, Error
    QString active_file;
    uint32_t current_layer = 0;
    uint32_t total_layers = 0;
    double progress_percent = 0.0;
    uint32_t elapsed_s = 0;
    uint32_t remaining_s = 0;
    double z_pos_mm = 0.0;
    double led_temp_c = 0.0;
    double vat_temp_c = 0.0;
    bool uv_light_on = false;
    uint32_t uv_pwm = 255;
    int fan_rpm = 0;
    int wifi_rssi_dbm = 0;
    double storage_free_mb = 0.0;
    double storage_total_mb = 0.0;

    // Live active print settings reported by printer (tunable back-and-forth without uploading!)
    double current_exposure_s = 0.0;
    double bottom_exposure_s  = 0.0;
    double light_off_s        = 0.0;
    double lift_height_mm     = 0.0;
    double lift_speed_mm_m    = 0.0;
    uint32_t bottom_layers    = 0;
    double layer_thickness_mm = 0.0;
    QString resin_name;
    int camera_state          = -1; // From Halot GET_PRINT_STATUS "camera" ("0"/"1")
    int print_mode            = -1; // From Halot GET_PRINT_STATUS "mode" ("0"=Standard, "1"=Fast)
    bool token_error          = false;

    // Flags showing which optional hardware telemetry fields the printer firmware actually reports
    bool has_led_temp     = false;
    bool has_vat_temp     = false;
    bool has_z_pos        = false;
    bool has_fan_rpm      = false;
    bool has_uv_status    = false;
    bool has_storage      = false;
    bool has_print_params = false;

    // Bidirectional link telemetry (Host <-> Printer)
    uint64_t tx_packets = 0;
    uint64_t rx_packets = 0;
    uint64_t heartbeat_seq = 0;
    double rtt_ms = -1.0;          // Measured round-trip latency (ms)
    qint64 last_rx_epoch_ms = 0;   // Timestamp of last packet received from printer
    bool link_stale = false;       // True if no RX packet for > 3x heartbeat interval
    QString last_rx_preview;       // Compact preview of latest raw JSON telemetry from printer
};

struct LivePrintParams {
    double normal_exposure_s = 2.0;
    double bottom_exposure_s = 25.0;
    double light_off_s       = 1.5;
    double lift_height_mm    = 8.0;
    double lift_speed_mm_m   = 120.0; // Mapped to Halot eleSpeed (1..10 mm/s) in PRINT_PARA_SET
    uint32_t bottom_layers   = 4;
    uint32_t uv_pwm          = 255;
};

struct TelemetrySample {
    qint64 timestamp_ms     = 0;
    double led_temp_c       = 0.0;
    double vat_temp_c       = 0.0;
    double z_pos_mm         = 0.0;
    double progress_percent = 0.0;
    double rtt_ms           = 0.0;
    int wifi_rssi_dbm       = 0;
    bool has_led_temp       = false;
    bool has_z_pos          = false;
};

enum class UploadTransport {
    WebSocketChunked = 0, // Sends CMD_UPLOAD_START + binary chunks + CMD_UPLOAD_END over ws://:18188
    HttpMultipart    = 1  // Sends local HTTP POST /upload multipart/form-data to http://ip:port/upload
};

enum class HalotProtocolDialect {
    Auto           = 0, // Sends native Halot Box GET_PRINT_STATUS (+ DES token) & extended CMD_TELEMETRY_SYNC
    HalotBoxNative = 1, // Strict Creality Halot Box JSON dialect (GET_PRINT_STATUS / GET_PRINT_FILE_LIST / PRINT_CTRL)
    ExtendedSync   = 2  // Extended companion dialect (CMD_TELEMETRY_SYNC / CMD_GET_STATUS)
};

// Strictly checks if a host/IP belongs to RFC-1918 private LAN, link-local, or loopback (100% offline guard)
bool is_local_lan_address(const QString& host_or_ip);

// Creality Halot Box exact password token encoder:
// DES-CBC (key "a85e9d68", IV=0, PKCS7) -> first 8 bytes (+ LowerKey if len > 4) -> Base64
QString compute_halot_des_token(const QString& password);

// Exposed for NIST FIPS 46-3 DES Known-Answer Test verification
uint64_t halot_des_encrypt_block_u64(uint64_t block, uint64_t key64);

// Offline Creality Halot R6 Local WiFi Client (ws://<lan-ip>:18188 + UDP/LAN discovery + local uploader)
class HalotWifiClient : public QObject {
    Q_OBJECT

public:
    explicit HalotWifiClient(QObject* parent = nullptr);
    ~HalotWifiClient() override;

    void set_strict_offline_lan_only(bool enabled) { strict_lan_only_ = enabled; }
    bool strict_offline_lan_only() const { return strict_lan_only_; }

    // Continuous back-and-forth telemetry configuration (active immediately on connect, no upload needed)
    void set_telemetry_enabled(bool enabled);
    bool telemetry_enabled() const { return telemetry_enabled_; }
    void set_telemetry_interval_ms(int interval_ms);
    int telemetry_interval_ms() const { return telemetry_interval_ms_; }
    void set_auto_reconnect(bool enabled) { auto_reconnect_ = enabled; }
    bool auto_reconnect() const { return auto_reconnect_; }
    void set_protocol_dialect(HalotProtocolDialect dialect) { dialect_ = dialect; }
    HalotProtocolDialect protocol_dialect() const { return dialect_; }

    bool is_connected() const { return ws_ && ws_->is_connected(); }
    const HalotPrinterStatus& status() const { return status_; }
    const QVector<PrinterFileEntry>& remote_files() const { return remote_files_; }
    const QVector<TelemetrySample>& telemetry_history() const { return telemetry_history_; }

    // Offline LAN Discovery (UDP broadcast + active /24 subnet port 18188 probe)
    void discover_printers(quint16 port = 18188);
    void stop_discovery();

    // Connection management
    bool connect_to_printer(const QString& host, quint16 port = 18188, const QString& password = {});
    void disconnect_printer();

    // Creality Halot R6 Bidirectional Telemetry & Control Commands (zero upload required!)
    void check_version();
    void send_telemetry_heartbeat();
    void push_live_print_params(const LivePrintParams& params);
    void request_status();
    void request_file_list();
    void start_print(const QString& remote_file_path);
    void pause_print();
    void resume_print();
    void stop_print();
    void home_z();
    void move_z(double delta_mm);
    void stop_motor();
    void start_vat_clean(int duration_s);
    void test_uv_screen(int duration_s);
    void turn_off_uv();
    void delete_file(const QString& remote_file_path);
    void send_raw_json(const QString& json_text);

    // Local WiFi .cxdlpv4 file upload (100% offline LAN)
    bool upload_cxdlpv4_file(const QString& local_path,
                             UploadTransport transport = UploadTransport::WebSocketChunked,
                             bool start_after_upload = false);
    void cancel_upload();

signals:
    void connection_changed(bool connected, const QString& message);
    void token_error_received(const QString& detail);
    void status_updated(const HalotPrinterStatus& status);
    void telemetry_sample_recorded(const TelemetrySample& sample);
    void file_list_updated(const QVector<PrinterFileEntry>& files);
    void printer_discovered(const DiscoveredPrinter& printer);
    void discovery_finished(int count);
    void upload_progress(quint64 sent_bytes, quint64 total_bytes, const QString& status_text);
    void upload_finished(bool ok, const QString& message);
    void protocol_log(const QString& direction, const QString& payload);
    void error_message(const QString& msg);

private slots:
    void on_ws_connected();
    void on_ws_disconnected();
    void on_ws_text(const QString& msg);
    void on_ws_binary(const QByteArray& data);
    void on_ws_pong(const QByteArray& payload);
    void on_ws_error(const QString& err);
    void on_poll_tick();
    void on_reconnect_tick();
    void on_udp_ready_read();
    void pump_ws_upload_chunk();
    void on_upload_ack_timeout();
    void on_upload_verify_timeout();
    void pump_lan_scan_batch();

private:
    enum class NativeUploadCodec {
        RawUncompressed = 0,
        QtQCompress     = 1,
        RawZlib         = 2,
        Gzip            = 3
    };

    void begin_native_binary_transfer();
    void send_next_native_chunk();
    void send_cmd_json(const QJsonObject& obj);
    void handle_incoming_json_payload(const QByteArray& raw_bytes);
    void parse_telemetry_json(const QJsonObject& obj);
    QString current_auth_token() const;
    void start_http_multipart_upload(const QString& filename, const QByteArray& file_bytes, bool start_after);

    bool strict_lan_only_ = true;
    bool telemetry_enabled_ = true;
    int telemetry_interval_ms_ = 2500;
    bool auto_reconnect_ = false;
    HalotProtocolDialect dialect_ = HalotProtocolDialect::Auto;
    bool user_requested_disconnect_ = false;
    HalotWebSocket* ws_ = nullptr;
    QTimer* poll_timer_ = nullptr;
    QTimer* reconnect_timer_ = nullptr;
    QTimer* ws_upload_timer_ = nullptr;
    QTimer* ws_upload_ack_timer_ = nullptr;
    QTimer* ws_upload_verify_timer_ = nullptr;
    QUdpSocket* udp_ = nullptr;

    QString target_host_;
    quint16 target_port_ = 18188;
    QString password_;
    HalotPrinterStatus status_{};
    QVector<PrinterFileEntry> remote_files_;
    QVector<TelemetrySample> telemetry_history_;
    qint64 last_ping_sent_ms_ = 0;
    qint64 last_req_sent_ms_ = 0;

    // Chunked / compressed native WebSocket upload state
    bool uploading_ = false;
    bool upload_start_after_ = false;
    bool upload_native_mode_ = false;
    bool upload_waiting_ack_ = false;
    bool upload_stream_started_ = false;
    bool upload_printer_compress_ = false;
    bool upload_codec_locked_ = false;
    bool upload_waiting_chunk_ack_ = false;
    QVector<NativeUploadCodec> upload_codec_queue_;
    int upload_codec_idx_ = 0;
    quint64 upload_inflight_raw_len_ = 0;
    QString upload_filename_;
    QString upload_transfer_key_;
    QByteArray upload_bytes_;
    quint64 upload_offset_ = 0;
    quint64 upload_stream_start_offset_ = 0;
    quint8 upload_frame_mask_[4] = {0, 0, 0, 0};
    QString upload_md5_;
    uint32_t upload_crc32_ = 0;
    QTcpSocket* http_upload_sock_ = nullptr;
    QByteArray http_resp_buf_;

    // LAN discovery state
    bool discovering_ = false;
    quint16 discover_port_ = 18188;
    QStringList scan_queue_;
    int active_probes_ = 0;
    QStringList discovered_ips_;
    QTimer* scan_batch_timer_ = nullptr;
};

// Built-in 100% Offline Loopback Virtual Halot R6 Simulator Server (127.0.0.1)
// Speaks real RFC 6455 WebSocket JSON + HTTP POST /upload for offline testing & automated CI.
class HalotR6SimulatorServer : public QObject {
    Q_OBJECT

public:
    explicit HalotR6SimulatorServer(QObject* parent = nullptr);
    ~HalotR6SimulatorServer() override;

    enum class SimCompressMode {
        None       = 0,
        QtQCompress = 1,
        RawZlib    = 2,
        Gzip       = 3
    };

    bool start(quint16 port = 18188, const QString& required_password = {},
               SimCompressMode compress_mode = SimCompressMode::None);
    void stop();
    bool is_running() const { return server_ && server_->isListening(); }
    quint16 listening_port() const { return server_ ? server_->serverPort() : 0; }
    const QByteArray& last_uploaded_bytes() const { return last_completed_upload_; }

signals:
    void log_message(const QString& msg);

private slots:
    void on_new_connection();
    void on_sim_tick();

private:
    struct ClientConn {
        QTcpSocket* sock = nullptr;
        bool is_ws = false;
        bool is_http_upload = false;
        bool authed = false;
        qint64 http_content_len = -1;
        int http_header_end = -1;
        QByteArray rx;
    };

    void handle_client_data(ClientConn* c);
    void handle_ws_text(ClientConn* c, const QString& text);
    void handle_ws_binary(ClientConn* c, const QByteArray& bin);
    void send_ws_text(QTcpSocket* sock, const QString& text);
    void send_ws_pong(QTcpSocket* sock, const QByteArray& payload);
    void broadcast_status();
    QJsonObject build_status_json(uint64_t echo_seq = 0, qint64 echo_client_ts = 0) const;
    QJsonObject build_file_list_json() const;

    QTcpServer* server_ = nullptr;
    QTimer* sim_timer_ = nullptr;
    QVector<ClientConn*> clients_;
    QString required_password_;
    uint64_t sim_tick_count_ = 0;

    // Simulated Halot R6 state
    HalotPrinterStatus sim_status_{};
    QVector<PrinterFileEntry> sim_files_;
    int vat_clean_remaining_s_ = 0;
    int uv_test_remaining_s_ = 0;

    // Active upload receiver state
    bool rx_uploading_ = false;
    bool rx_upload_native_ = false;
    SimCompressMode sim_compress_mode_ = SimCompressMode::None;
    QString rx_upload_name_;
    QString rx_upload_key_;
    quint64 rx_upload_expected_ = 0;
    QByteArray rx_upload_buf_;
    QByteArray last_completed_upload_;
};

} // namespace halot
