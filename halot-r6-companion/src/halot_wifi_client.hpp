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
    bool uv_light_on = false;
    double current_exposure_s = 0.0;
};

enum class UploadTransport {
    WebSocketChunked = 0, // Sends CMD_UPLOAD_START + binary chunks + CMD_UPLOAD_END over ws://:18188
    HttpMultipart    = 1  // Sends local HTTP POST /upload multipart/form-data to http://ip:port/upload
};

// Strictly checks if a host/IP belongs to RFC-1918 private LAN, link-local, or loopback (100% offline guard)
bool is_local_lan_address(const QString& host_or_ip);

// Offline Creality Halot R6 Local WiFi Client (ws://<lan-ip>:18188 + UDP/LAN discovery + local uploader)
class HalotWifiClient : public QObject {
    Q_OBJECT

public:
    explicit HalotWifiClient(QObject* parent = nullptr);
    ~HalotWifiClient() override;

    void set_strict_offline_lan_only(bool enabled) { strict_lan_only_ = enabled; }
    bool strict_offline_lan_only() const { return strict_lan_only_; }

    bool is_connected() const { return ws_ && ws_->is_connected(); }
    const HalotPrinterStatus& status() const { return status_; }
    const QVector<PrinterFileEntry>& remote_files() const { return remote_files_; }

    // Offline LAN Discovery (UDP broadcast + active /24 subnet port 18188 probe)
    void discover_printers(quint16 port = 18188);
    void stop_discovery();

    // Connection management
    bool connect_to_printer(const QString& host, quint16 port = 18188, const QString& password = {});
    void disconnect_printer();

    // Creality Halot R6 Control Commands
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
    void status_updated(const HalotPrinterStatus& status);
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
    void on_ws_error(const QString& err);
    void on_poll_tick();
    void on_udp_ready_read();
    void pump_ws_upload_chunk();
    void pump_lan_scan_batch();

private:
    void send_cmd_json(const QJsonObject& obj);
    void parse_telemetry_json(const QJsonObject& obj);
    void start_http_multipart_upload(const QString& filename, const QByteArray& file_bytes, bool start_after);

    bool strict_lan_only_ = true;
    HalotWebSocket* ws_ = nullptr;
    QTimer* poll_timer_ = nullptr;
    QTimer* ws_upload_timer_ = nullptr;
    QUdpSocket* udp_ = nullptr;

    QString target_host_;
    quint16 target_port_ = 18188;
    QString password_;
    HalotPrinterStatus status_{};
    QVector<PrinterFileEntry> remote_files_;

    // Chunked WebSocket upload state
    bool uploading_ = false;
    bool upload_start_after_ = false;
    QString upload_filename_;
    QByteArray upload_bytes_;
    quint64 upload_offset_ = 0;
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

    bool start(quint16 port = 18188, const QString& required_password = {});
    void stop();
    bool is_running() const { return server_ && server_->isListening(); }
    quint16 listening_port() const { return server_ ? server_->serverPort() : 0; }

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
    void broadcast_status();
    QJsonObject build_status_json() const;
    QJsonObject build_file_list_json() const;

    QTcpServer* server_ = nullptr;
    QTimer* sim_timer_ = nullptr;
    QVector<ClientConn*> clients_;
    QString required_password_;

    // Simulated Halot R6 state
    HalotPrinterStatus sim_status_{};
    QVector<PrinterFileEntry> sim_files_;
    int vat_clean_remaining_s_ = 0;
    int uv_test_remaining_s_ = 0;

    // Active upload receiver state
    bool rx_uploading_ = false;
    QString rx_upload_name_;
    quint64 rx_upload_expected_ = 0;
    QByteArray rx_upload_buf_;
};

} // namespace halot
