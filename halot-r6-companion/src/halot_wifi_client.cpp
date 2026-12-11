#include "halot_wifi_client.hpp"
#include "core/slicer_cxdlpv4.hpp"
#include "cxdlpv4_document.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>

#include <algorithm>
#include <cmath>

namespace halot {

namespace {
constexpr const char* kWsMagicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
constexpr int kWsChunkBytes = 32 * 1024;
} // namespace

bool is_local_lan_address(const QString& host_or_ip) {
    const QString trimmed = host_or_ip.trimmed().toLower();
    if (trimmed.isEmpty()) return false;
    if (trimmed == "localhost" || trimmed == "::1") return true;
    if (trimmed.endsWith(".local") || trimmed.endsWith(".lan")) return true;

    QHostAddress addr;
    if (!addr.setAddress(trimmed)) {
        return false; // Reject arbitrary public internet hostnames
    }
    if (addr.isLoopback() || addr.isLinkLocal()) return true;

    bool ok_v4 = false;
    const quint32 ipv4 = addr.toIPv4Address(&ok_v4);
    if (!ok_v4) return false;

    const quint8 a = static_cast<quint8>((ipv4 >> 24) & 0xFFu);
    const quint8 b = static_cast<quint8>((ipv4 >> 16) & 0xFFu);
    if (a == 10) return true;                             // 10.0.0.0/8
    if (a == 127) return true;                            // 127.0.0.0/8
    if (a == 192 && b == 168) return true;                // 192.168.0.0/16
    if (a == 172 && b >= 16 && b <= 31) return true;      // 172.16.0.0/12
    if (a == 169 && b == 254) return true;                // 169.254.0.0/16
    return false;
}

// --- HalotWifiClient ---

HalotWifiClient::HalotWifiClient(QObject* parent)
    : QObject(parent)
{
    ws_ = new HalotWebSocket(this);
    poll_timer_ = new QTimer(this);
    poll_timer_->setInterval(telemetry_interval_ms_);

    reconnect_timer_ = new QTimer(this);
    reconnect_timer_->setSingleShot(true);
    reconnect_timer_->setInterval(3000);

    ws_upload_timer_ = new QTimer(this);
    ws_upload_timer_->setInterval(5);

    scan_batch_timer_ = new QTimer(this);
    scan_batch_timer_->setInterval(40);

    connect(ws_, &HalotWebSocket::connected, this, &HalotWifiClient::on_ws_connected);
    connect(ws_, &HalotWebSocket::disconnected, this, &HalotWifiClient::on_ws_disconnected);
    connect(ws_, &HalotWebSocket::text_message_received, this, &HalotWifiClient::on_ws_text);
    connect(ws_, &HalotWebSocket::pong_received, this, &HalotWifiClient::on_ws_pong);
    connect(ws_, &HalotWebSocket::error_occurred, this, &HalotWifiClient::on_ws_error);
    connect(poll_timer_, &QTimer::timeout, this, &HalotWifiClient::on_poll_tick);
    connect(reconnect_timer_, &QTimer::timeout, this, &HalotWifiClient::on_reconnect_tick);
    connect(ws_upload_timer_, &QTimer::timeout, this, &HalotWifiClient::pump_ws_upload_chunk);
    connect(scan_batch_timer_, &QTimer::timeout, this, &HalotWifiClient::pump_lan_scan_batch);
}

void HalotWifiClient::set_telemetry_enabled(bool enabled) {
    telemetry_enabled_ = enabled;
    if (is_connected()) {
        if (telemetry_enabled_) {
            poll_timer_->start(telemetry_interval_ms_);
            send_telemetry_heartbeat();
        } else {
            poll_timer_->stop();
        }
    }
}

void HalotWifiClient::set_telemetry_interval_ms(int interval_ms) {
    telemetry_interval_ms_ = std::clamp(interval_ms, 250, 15000);
    poll_timer_->setInterval(telemetry_interval_ms_);
}

HalotWifiClient::~HalotWifiClient() {
    cancel_upload();
    stop_discovery();
    disconnect_printer();
}

void HalotWifiClient::discover_printers(quint16 port) {
    stop_discovery();
    discovering_ = true;
    discover_port_ = port;
    discovered_ips_.clear();
    scan_queue_.clear();
    active_probes_ = 0;

    // 1. Offline UDP local-subnet discovery broadcast
    udp_ = new QUdpSocket(this);
    connect(udp_, &QUdpSocket::readyRead, this, &HalotWifiClient::on_udp_ready_read);
    if (udp_->bind(QHostAddress::AnyIPv4, 0, QUdpSocket::ShareAddress)) {
        const QByteArray probe = R"({"cmd":"CMD_DISCOVER","client":"STL-CLO-HalotR6"})";
        for (quint16 bport : {quint16(18189), quint16(2020), quint16(55555)}) {
            udp_->writeDatagram(probe, QHostAddress::Broadcast, bport);
        }
    }

    // 2. Build local /24 RFC-1918 WiFi scan list (+ 127.0.0.1 for local simulator)
    scan_queue_.append("127.0.0.1");
    QStringList prefixes;
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) ||
            !(iface.flags() & QNetworkInterface::IsRunning) ||
            (iface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol) continue;
            const QString s = ip.toString();
            if (!is_local_lan_address(s)) continue;
            const int last_dot = s.lastIndexOf('.');
            if (last_dot > 0) {
                const QString pref = s.left(last_dot + 1);
                if (!prefixes.contains(pref)) prefixes.append(pref);
            }
        }
    }

    for (const QString& pref : prefixes) {
        for (int host = 1; host <= 254; ++host) {
            scan_queue_.append(pref + QString::number(host));
        }
    }

    emit protocol_log("INFO", QString("Scanning local LAN (%1 addresses on port %2 + UDP broadcast)...")
                                  .arg(scan_queue_.size()).arg(port));
    scan_batch_timer_->start();
}

void HalotWifiClient::stop_discovery() {
    discovering_ = false;
    scan_batch_timer_->stop();
    scan_queue_.clear();
    if (udp_) {
        udp_->close();
        udp_->deleteLater();
        udp_ = nullptr;
    }
}

void HalotWifiClient::on_udp_ready_read() {
    while (udp_ && udp_->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<int>(udp_->pendingDatagramSize()));
        QHostAddress sender;
        quint16 sender_port = 0;
        udp_->readDatagram(datagram.data(), datagram.size(), &sender, &sender_port);

        const QString ip = sender.toString();
        if (!is_local_lan_address(ip) || discovered_ips_.contains(ip)) continue;

        QString name = "Creality Halot R6";
        quint16 port = discover_port_;
        QJsonDocument doc = QJsonDocument::fromJson(datagram);
        if (doc.isObject()) {
            const QJsonObject o = doc.object();
            if (o.contains("model")) name = o.value("model").toString(name);
            else if (o.contains("machineName")) name = o.value("machineName").toString(name);
            if (o.contains("port")) port = static_cast<quint16>(o.value("port").toInt(discover_port_));
        }

        discovered_ips_.append(ip);
        emit printer_discovered({ip, port, name, "UDP Broadcast"});
    }
}

void HalotWifiClient::pump_lan_scan_batch() {
    if (!discovering_) return;

    while (active_probes_ < 32 && !scan_queue_.isEmpty()) {
        const QString ip = scan_queue_.takeFirst();
        ++active_probes_;

        auto* sock = new QTcpSocket(this);
        auto* timer = new QTimer(sock);
        timer->setSingleShot(true);

        auto finish_probe = [this, sock, timer](bool open_ok, const QString& host_ip) {
            if (!sock->property("done").toBool()) {
                sock->setProperty("done", true);
                timer->stop();
                sock->abort();
                sock->deleteLater();
                --active_probes_;
                if (open_ok && !discovered_ips_.contains(host_ip)) {
                    discovered_ips_.append(host_ip);
                    const bool is_sim = (host_ip == "127.0.0.1");
                    emit printer_discovered({
                        host_ip,
                        discover_port_,
                        is_sim ? "HALOT-R6 (Local Simulator)" : "HALOT-R6",
                        is_sim ? "Local Loopback" : QString("LAN Scan :%1").arg(discover_port_)
                    });
                }
                if (discovering_ && scan_queue_.isEmpty() && active_probes_ <= 0) {
                    const int found = discovered_ips_.size();
                    stop_discovery();
                    emit discovery_finished(found);
                }
            }
        };

        connect(sock, &QTcpSocket::connected, this, [finish_probe, ip]() { finish_probe(true, ip); });
        connect(sock, &QTcpSocket::errorOccurred, this, [finish_probe, ip](QAbstractSocket::SocketError) {
            finish_probe(false, ip);
        });
        connect(timer, &QTimer::timeout, this, [finish_probe, ip]() { finish_probe(false, ip); });

        timer->start(280);
        sock->connectToHost(ip, discover_port_);
    }

    if (scan_queue_.isEmpty() && active_probes_ <= 0) {
        const int found = discovered_ips_.size();
        stop_discovery();
        emit discovery_finished(found);
    }
}

bool HalotWifiClient::connect_to_printer(const QString& host, quint16 port, const QString& password) {
    const QString clean = host.trimmed();
    if (strict_lan_only_ && !is_local_lan_address(clean)) {
        const QString msg = QString("Blocked non-LAN address '%1' (Offline Local-LAN Guard active). "
                                    "Use a local WiFi IP such as 192.168.x.x, 10.x.x.x, or 127.0.0.1.")
                                .arg(clean);
        emit protocol_log("BLOCK", msg);
        emit error_message(msg);
        return false;
    }

    target_host_ = clean;
    target_port_ = port;
    password_ = password;
    user_requested_disconnect_ = false;
    reconnect_timer_->stop();
    telemetry_history_.clear();
    status_ = HalotPrinterStatus{};
    status_.state = "Connecting...";
    emit status_updated(status_);
    emit protocol_log("INFO", QString("Connecting offline over local LAN to ws://%1:%2/ ...").arg(clean).arg(port));
    ws_->open(clean, port, "/");
    return true;
}

void HalotWifiClient::disconnect_printer() {
    user_requested_disconnect_ = true;
    reconnect_timer_->stop();
    cancel_upload();
    poll_timer_->stop();
    if (ws_) ws_->close();
    status_.connected = false;
    status_.state = "Disconnected";
    emit status_updated(status_);
}

void HalotWifiClient::on_ws_connected() {
    reconnect_timer_->stop();
    status_.connected = true;
    status_.state = "Connected";
    status_.last_rx_epoch_ms = QDateTime::currentMSecsSinceEpoch();
    status_.link_stale = false;
    emit connection_changed(true, QString("Connected to ws://%1:%2 (live bidirectional telemetry active)").arg(target_host_).arg(target_port_));
    emit status_updated(status_);

    // Send Creality Halot local password / token auth if password provided
    if (!password_.isEmpty()) {
        const QString md5_hex = QString::fromLatin1(
            QCryptographicHash::hash(password_.toUtf8(), QCryptographicHash::Md5).toHex());
        QJsonObject auth;
        auth["cmd"] = "CMD_AUTH";
        auth["password"] = password_;
        auth["token"] = md5_hex;
        send_cmd_json(auth);
    }

    // Start immediate back-and-forth telemetry & file-list sync — ZERO upload required!
    request_status();
    request_file_list();
    if (telemetry_enabled_) {
        send_telemetry_heartbeat();
        poll_timer_->start(telemetry_interval_ms_);
    }
}

void HalotWifiClient::on_ws_disconnected() {
    poll_timer_->stop();
    if (uploading_) {
        cancel_upload();
        emit upload_finished(false, "Disconnected during file upload.");
    }
    status_.connected = false;
    status_.state = "Disconnected";
    emit status_updated(status_);
    emit connection_changed(false, "Disconnected from Halot R6.");
    if (auto_reconnect_ && !user_requested_disconnect_ && !target_host_.isEmpty()) {
        emit protocol_log("INFO", "Auto-reconnect scheduled in 3 s...");
        reconnect_timer_->start();
    }
}

void HalotWifiClient::on_ws_error(const QString& err) {
    poll_timer_->stop();
    status_.connected = false;
    status_.state = "Error";
    emit status_updated(status_);
    emit protocol_log("ERR", err);
    emit error_message(err);
    emit connection_changed(false, err);
    if (auto_reconnect_ && !user_requested_disconnect_ && !target_host_.isEmpty()) {
        reconnect_timer_->start();
    }
}

void HalotWifiClient::on_reconnect_tick() {
    if (!is_connected() && auto_reconnect_ && !user_requested_disconnect_ && !target_host_.isEmpty()) {
        emit protocol_log("INFO", QString("Attempting offline LAN reconnect to ws://%1:%2 ...").arg(target_host_).arg(target_port_));
        ws_->open(target_host_, target_port_, "/");
    }
}

void HalotWifiClient::on_poll_tick() {
    if (!is_connected() || uploading_ || !telemetry_enabled_) return;

    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    if (status_.last_rx_epoch_ms > 0) {
        const bool stale = (now_ms - status_.last_rx_epoch_ms) > std::max<qint64>(4500, telemetry_interval_ms_ * 3);
        if (stale != status_.link_stale) {
            status_.link_stale = stale;
            emit status_updated(status_);
        }
    }
    send_telemetry_heartbeat();
}

void HalotWifiClient::send_telemetry_heartbeat() {
    if (!is_connected()) return;
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    ++status_.heartbeat_seq;
    last_ping_sent_ms_ = now_ms;

    // 1. Transport-level RFC 6455 Ping carrying timestamp for sub-ms RTT measurement
    ws_->send_ping(QByteArray::number(now_ms));

    // 2. Application-level bidirectional telemetry sync (Host -> Printer -> Host, zero upload required!)
    QJsonObject host_info;
    host_info["seq"] = static_cast<double>(status_.heartbeat_seq);
    host_info["clientTimeMs"] = static_cast<double>(now_ms);
    host_info["hostName"] = QHostInfo::localHostName();
    host_info["clientVersion"] = "STL-CLO-HalotCompanion-0.4-r1";
    host_info["lastRttMs"] = status_.rtt_ms;
    host_info["intervalMs"] = telemetry_interval_ms_;

    QJsonObject pkt;
    pkt["cmd"] = "CMD_TELEMETRY_SYNC";
    pkt["data"] = host_info;
    send_cmd_json(pkt);
}

void HalotWifiClient::push_live_print_params(const LivePrintParams& params) {
    QJsonObject d;
    d["exposureSec"] = params.normal_exposure_s;
    d["bottomExposureSec"] = params.bottom_exposure_s;
    d["lightOffSec"] = params.light_off_s;
    d["liftHeightMm"] = params.lift_height_mm;
    d["liftSpeedMmM"] = params.lift_speed_mm_m;
    d["uvPwm"] = static_cast<int>(std::clamp<uint32_t>(params.uv_pwm, 0u, 255u));
    QJsonObject o;
    o["cmd"] = "CMD_SET_PRINT_PARAMS";
    o["data"] = d;
    send_cmd_json(o);
}

void HalotWifiClient::on_ws_pong(const QByteArray& payload) {
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    bool ok = false;
    const qint64 sent_ms = payload.toLongLong(&ok);
    const qint64 ref_ms = ok ? sent_ms : last_ping_sent_ms_;
    if (ref_ms > 0 && now_ms >= ref_ms) {
        status_.rtt_ms = static_cast<double>(now_ms - ref_ms);
    }
    status_.last_rx_epoch_ms = now_ms;
    status_.link_stale = false;
    emit status_updated(status_);
}

void HalotWifiClient::send_cmd_json(const QJsonObject& obj) {
    if (!is_connected()) {
        emit error_message("Not connected to Halot R6.");
        return;
    }
    const QString text = QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    ++status_.tx_packets;
    emit protocol_log("TX", text);
    ws_->send_text(text);
}

void HalotWifiClient::request_status() {
    QJsonObject o;
    o["cmd"] = "CMD_GET_STATUS";
    send_cmd_json(o);
}

void HalotWifiClient::request_file_list() {
    QJsonObject o;
    o["cmd"] = "CMD_GET_FILE_LIST";
    send_cmd_json(o);
}

void HalotWifiClient::start_print(const QString& remote_file_path) {
    QJsonObject data;
    data["file"] = remote_file_path;
    data["fileName"] = QFileInfo(remote_file_path).fileName();
    QJsonObject o;
    o["cmd"] = "CMD_PRINT_START";
    o["data"] = data;
    send_cmd_json(o);
}

void HalotWifiClient::pause_print() {
    QJsonObject o;
    o["cmd"] = "CMD_PRINT_PAUSE";
    send_cmd_json(o);
}

void HalotWifiClient::resume_print() {
    QJsonObject o;
    o["cmd"] = "CMD_PRINT_RESUME";
    send_cmd_json(o);
}

void HalotWifiClient::stop_print() {
    QJsonObject o;
    o["cmd"] = "CMD_PRINT_STOP";
    send_cmd_json(o);
}

void HalotWifiClient::home_z() {
    QJsonObject o;
    o["cmd"] = "CMD_HOME_Z";
    send_cmd_json(o);
}

void HalotWifiClient::move_z(double delta_mm) {
    QJsonObject data;
    data["deltaMm"] = delta_mm;
    QJsonObject o;
    o["cmd"] = "CMD_MOVE_Z";
    o["data"] = data;
    send_cmd_json(o);
}

void HalotWifiClient::stop_motor() {
    QJsonObject o;
    o["cmd"] = "CMD_STOP_MOTOR";
    send_cmd_json(o);
}

void HalotWifiClient::start_vat_clean(int duration_s) {
    QJsonObject data;
    data["durationSec"] = std::clamp(duration_s, 3, 120);
    QJsonObject o;
    o["cmd"] = "CMD_VAT_CLEAN";
    o["data"] = data;
    send_cmd_json(o);
}

void HalotWifiClient::test_uv_screen(int duration_s) {
    QJsonObject data;
    data["durationSec"] = std::clamp(duration_s, 3, 60);
    QJsonObject o;
    o["cmd"] = "CMD_UV_TEST";
    o["data"] = data;
    send_cmd_json(o);
}

void HalotWifiClient::turn_off_uv() {
    QJsonObject o;
    o["cmd"] = "CMD_UV_OFF";
    send_cmd_json(o);
}

void HalotWifiClient::delete_file(const QString& remote_file_path) {
    QJsonObject data;
    data["file"] = remote_file_path;
    data["fileName"] = QFileInfo(remote_file_path).fileName();
    QJsonObject o;
    o["cmd"] = "CMD_DELETE_FILE";
    o["data"] = data;
    send_cmd_json(o);
}

void HalotWifiClient::send_raw_json(const QString& json_text) {
    if (!is_connected()) {
        emit error_message("Not connected to Halot R6.");
        return;
    }
    emit protocol_log("TX", json_text);
    ws_->send_text(json_text);
}

void HalotWifiClient::on_ws_text(const QString& msg) {
    ++status_.rx_packets;
    status_.last_rx_epoch_ms = QDateTime::currentMSecsSinceEpoch();
    status_.link_stale = false;
    emit protocol_log("RX", msg);
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(msg.toUtf8(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) return;
    parse_telemetry_json(doc.object());
}

void HalotWifiClient::parse_telemetry_json(const QJsonObject& root) {
    const QJsonObject obj = root.value("data").isObject() ? root.value("data").toObject() : root;
    const QString cmd = root.value("cmd").toString();

    if (root.contains("authOk")) {
        status_.authenticated = root.value("authOk").toBool(true);
        if (!status_.authenticated) {
            emit error_message("Printer rejected authentication password/token.");
        }
    }

    // Parse upload completion acknowledgement
    if (cmd == "CMD_UPLOAD_DONE" || root.contains("uploadOk")) {
        const bool ok = root.value("uploadOk").toBool(true);
        const QString rmsg = root.value("message").toString(ok ? "Upload complete." : "Upload failed.");
        const QString rpath = root.value("file").toString("/mnt/UDISK/" + upload_filename_);
        const bool auto_start = upload_start_after_;
        uploading_ = false;
        ws_upload_timer_->stop();
        upload_bytes_.clear();
        emit upload_finished(ok, rmsg);
        if (ok) {
            request_file_list();
            if (auto_start) start_print(rpath);
        }
    }

    // Parse file list payloads (handles array of objects or array of filename strings)
    if (obj.contains("fileList") || obj.contains("files") || root.contains("fileList")) {
        const QJsonArray arr = obj.contains("fileList") ? obj.value("fileList").toArray()
                             : obj.contains("files")    ? obj.value("files").toArray()
                                                        : root.value("fileList").toArray();
        remote_files_.clear();
        for (const QJsonValue& v : arr) {
            PrinterFileEntry fe;
            if (v.isString()) {
                fe.full_path = v.toString();
                fe.name = QFileInfo(fe.full_path).fileName();
            } else if (v.isObject()) {
                const QJsonObject fo = v.toObject();
                fe.name = fo.value("name").toString(fo.value("fileName").toString());
                fe.full_path = fo.value("path").toString("/mnt/UDISK/" + fe.name);
                fe.size_bytes = static_cast<quint64>(fo.value("size").toDouble(0));
                fe.layer_count = static_cast<uint32_t>(fo.value("layers").toInt(0));
            }
            if (!fe.name.isEmpty()) remote_files_.append(fe);
        }
        emit file_list_updated(remote_files_);
    }

    // Parse telemetry keys across Halot firmware variants
    bool touched_status = false;
    if (obj.contains("machineName")) { status_.machine_name = obj.value("machineName").toString(); touched_status = true; }
    if (obj.contains("model"))       { status_.machine_name = obj.value("model").toString(); touched_status = true; }
    if (obj.contains("firmware"))    { status_.firmware = obj.value("firmware").toString(); touched_status = true; }
    if (obj.contains("printStatus")) { status_.state = obj.value("printStatus").toString(); touched_status = true; }
    else if (obj.contains("status")) { status_.state = obj.value("status").toString(); touched_status = true; }

    if (obj.contains("fileName"))    { status_.active_file = obj.value("fileName").toString(); touched_status = true; }
    if (obj.contains("curSliceLayer"))   { status_.current_layer = static_cast<uint32_t>(obj.value("curSliceLayer").toInt()); touched_status = true; }
    if (obj.contains("totalSliceLayer")) { status_.total_layers  = static_cast<uint32_t>(obj.value("totalSliceLayer").toInt()); touched_status = true; }
    if (obj.contains("progress"))        { status_.progress_percent = obj.value("progress").toDouble(); touched_status = true; }
    else if (status_.total_layers > 0)   { status_.progress_percent = (100.0 * status_.current_layer) / status_.total_layers; }
    if (obj.contains("printTime"))       { status_.elapsed_s = static_cast<uint32_t>(obj.value("printTime").toInt()); touched_status = true; }
    if (obj.contains("remainTime"))      { status_.remaining_s = static_cast<uint32_t>(obj.value("remainTime").toInt()); touched_status = true; }
    if (obj.contains("zPos"))            { status_.z_pos_mm = obj.value("zPos").toDouble(); touched_status = true; }
    if (obj.contains("ledTemp"))         { status_.led_temp_c = obj.value("ledTemp").toDouble(); touched_status = true; }
    if (obj.contains("vatTemp"))         { status_.vat_temp_c = obj.value("vatTemp").toDouble(); touched_status = true; }
    if (obj.contains("uvOn"))            { status_.uv_light_on = obj.value("uvOn").toBool(); touched_status = true; }
    if (obj.contains("uvPwm"))           { status_.uv_pwm = static_cast<uint32_t>(obj.value("uvPwm").toInt(255)); touched_status = true; }
    if (obj.contains("fanRpm"))          { status_.fan_rpm = obj.value("fanRpm").toInt(); touched_status = true; }
    if (obj.contains("wifiRssi"))        { status_.wifi_rssi_dbm = obj.value("wifiRssi").toInt(); touched_status = true; }
    if (obj.contains("storageFreeMb"))   { status_.storage_free_mb = obj.value("storageFreeMb").toDouble(); touched_status = true; }
    if (obj.contains("storageTotalMb"))  { status_.storage_total_mb = obj.value("storageTotalMb").toDouble(); touched_status = true; }
    if (obj.contains("exposureSec"))     { status_.current_exposure_s = obj.value("exposureSec").toDouble(); touched_status = true; }
    if (obj.contains("bottomExposureSec")) { status_.bottom_exposure_s = obj.value("bottomExposureSec").toDouble(); touched_status = true; }
    if (obj.contains("lightOffSec"))     { status_.light_off_s = obj.value("lightOffSec").toDouble(); touched_status = true; }
    if (obj.contains("liftHeightMm"))    { status_.lift_height_mm = obj.value("liftHeightMm").toDouble(); touched_status = true; }
    if (obj.contains("liftSpeedMmM"))    { status_.lift_speed_mm_m = obj.value("liftSpeedMmM").toDouble(); touched_status = true; }

    // If printer echoed our CMD_TELEMETRY_SYNC clientTimeMs, compute application-layer RTT too!
    if (obj.contains("echoClientTimeMs")) {
        const qint64 echoed = static_cast<qint64>(obj.value("echoClientTimeMs").toDouble(0.0));
        const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
        if (echoed > 0 && now_ms >= echoed) {
            status_.rtt_ms = static_cast<double>(now_ms - echoed);
        }
    }

    if (touched_status) {
        status_.connected = is_connected();
        TelemetrySample smp;
        smp.timestamp_ms = QDateTime::currentMSecsSinceEpoch();
        smp.led_temp_c   = status_.led_temp_c;
        smp.vat_temp_c   = status_.vat_temp_c;
        smp.z_pos_mm     = status_.z_pos_mm;
        smp.rtt_ms       = std::max(0.0, status_.rtt_ms);
        smp.wifi_rssi_dbm= status_.wifi_rssi_dbm;
        telemetry_history_.append(smp);
        if (telemetry_history_.size() > 60) {
            telemetry_history_.removeFirst();
        }
        emit telemetry_sample_recorded(smp);
        emit status_updated(status_);
    }
}

bool HalotWifiClient::upload_cxdlpv4_file(const QString& local_path,
                                          UploadTransport transport,
                                          bool start_after_upload)
{
    if (!is_connected()) {
        emit error_message("Connect to your Halot R6 first before uploading.");
        return false;
    }
    if (uploading_) {
        emit error_message("An upload is already in progress.");
        return false;
    }

    QFile f(local_path);
    if (!f.open(QIODevice::ReadOnly)) {
        emit error_message("Cannot open local file: " + local_path);
        return false;
    }
    const QByteArray bytes = f.readAll();
    if (bytes.isEmpty()) {
        emit error_message("File is empty: " + local_path);
        return false;
    }

    upload_filename_ = QFileInfo(local_path).fileName();
    upload_start_after_ = start_after_upload;
    upload_md5_ = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex());
    upload_crc32_ = stlclo::cxdlpv4_crc32_ieee0(reinterpret_cast<const uint8_t*>(bytes.constData()),
                                                static_cast<std::size_t>(bytes.size()));

    if (transport == UploadTransport::HttpMultipart) {
        start_http_multipart_upload(upload_filename_, bytes, start_after_upload);
        return true;
    }

    // WebSocket chunked binary upload
    uploading_ = true;
    upload_bytes_ = bytes;
    upload_offset_ = 0;

    QJsonObject data;
    data["filename"] = upload_filename_;
    data["size"] = static_cast<double>(upload_bytes_.size());
    data["md5"] = upload_md5_;
    data["crc32"] = QString::number(upload_crc32_, 16);
    data["path"] = "/mnt/UDISK/" + upload_filename_;
    QJsonObject start_cmd;
    start_cmd["cmd"] = "CMD_UPLOAD_START";
    start_cmd["data"] = data;
    send_cmd_json(start_cmd);

    emit upload_progress(0, static_cast<quint64>(upload_bytes_.size()),
                         "Uploading " + upload_filename_ + " over local WiFi...");
    ws_upload_timer_->start();
    return true;
}

void HalotWifiClient::pump_ws_upload_chunk() {
    if (!uploading_ || !is_connected()) {
        ws_upload_timer_->stop();
        return;
    }
    const quint64 total = static_cast<quint64>(upload_bytes_.size());
    if (upload_offset_ < total) {
        const quint64 remain = total - upload_offset_;
        const int chunk_len = static_cast<int>(std::min<quint64>(remain, kWsChunkBytes));
        ws_->send_binary(upload_bytes_.mid(static_cast<int>(upload_offset_), chunk_len));
        upload_offset_ += static_cast<quint64>(chunk_len);
        emit upload_progress(upload_offset_, total,
                             QString("Uploading %1 (%2%)...")
                                 .arg(upload_filename_)
                                 .arg(static_cast<int>((upload_offset_ * 100) / std::max<quint64>(1, total))));
    } else {
        ws_upload_timer_->stop();
        QJsonObject data;
        data["filename"] = upload_filename_;
        data["size"] = static_cast<double>(total);
        data["md5"] = upload_md5_;
        QJsonObject end_cmd;
        end_cmd["cmd"] = "CMD_UPLOAD_END";
        end_cmd["data"] = data;
        send_cmd_json(end_cmd);
    }
}

void HalotWifiClient::start_http_multipart_upload(const QString& filename,
                                                  const QByteArray& file_bytes,
                                                  bool start_after)
{
    uploading_ = true;
    http_resp_buf_.clear();
    http_upload_sock_ = new QTcpSocket(this);

    const QByteArray boundary = "----STLCLOHalotR6Boundary7MA4YWxk";
    QByteArray body_head;
    body_head += "--" + boundary + "\r\n";
    body_head += "Content-Disposition: form-data; name=\"file\"; filename=\"" + filename.toUtf8() + "\"\r\n";
    body_head += "Content-Type: application/octet-stream\r\n\r\n";
    const QByteArray body_tail = "\r\n--" + boundary + "--\r\n";
    const qint64 content_len = body_head.size() + file_bytes.size() + body_tail.size();

    QByteArray req_hdr;
    req_hdr += "POST /upload HTTP/1.1\r\n";
    req_hdr += "Host: " + target_host_.toUtf8() + ":" + QByteArray::number(target_port_) + "\r\n";
    req_hdr += "Content-Type: multipart/form-data; boundary=" + boundary + "\r\n";
    req_hdr += "Content-Length: " + QByteArray::number(content_len) + "\r\n";
    req_hdr += "Connection: close\r\n\r\n";

    const quint64 total_bytes = static_cast<quint64>(file_bytes.size());
    emit protocol_log("TX", QString("HTTP POST http://%1:%2/upload (%3, %4 bytes)")
                                .arg(target_host_).arg(target_port_).arg(filename).arg(total_bytes));

    connect(http_upload_sock_, &QTcpSocket::connected, this, [this, req_hdr, body_head, file_bytes, body_tail]() {
        http_upload_sock_->write(req_hdr);
        http_upload_sock_->write(body_head);
        http_upload_sock_->write(file_bytes);
        http_upload_sock_->write(body_tail);
        http_upload_sock_->flush();
    });
    connect(http_upload_sock_, &QTcpSocket::bytesWritten, this, [this, total_bytes, filename](qint64) {
        if (!http_upload_sock_) return;
        const quint64 unsent = static_cast<quint64>(http_upload_sock_->bytesToWrite());
        const quint64 sent = (unsent < total_bytes) ? (total_bytes - unsent) : 0;
        emit upload_progress(sent, total_bytes, "HTTP uploading " + filename + "...");
    });
    connect(http_upload_sock_, &QTcpSocket::readyRead, this, [this]() {
        if (http_upload_sock_) http_resp_buf_.append(http_upload_sock_->readAll());
    });
    connect(http_upload_sock_, &QTcpSocket::disconnected, this, [this, filename, start_after]() {
        uploading_ = false;
        const bool ok = http_resp_buf_.contains("200 OK") || http_resp_buf_.contains("201 Created");
        emit protocol_log("RX", "HTTP Upload Response: " + QString::fromUtf8(http_resp_buf_.left(160)).trimmed());
        if (http_upload_sock_) {
            http_upload_sock_->deleteLater();
            http_upload_sock_ = nullptr;
        }
        emit upload_finished(ok, ok ? ("HTTP uploaded " + filename) : "HTTP upload rejected by printer.");
        if (ok) {
            request_file_list();
            if (start_after) start_print("/mnt/UDISK/" + filename);
        }
    });
    connect(http_upload_sock_, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (!uploading_) return;
        uploading_ = false;
        const QString err = http_upload_sock_ ? http_upload_sock_->errorString() : "HTTP socket error";
        if (http_upload_sock_) {
            http_upload_sock_->deleteLater();
            http_upload_sock_ = nullptr;
        }
        emit upload_finished(false, "HTTP upload failed: " + err);
    });

    http_upload_sock_->connectToHost(target_host_, target_port_);
}

void HalotWifiClient::cancel_upload() {
    ws_upload_timer_->stop();
    if (http_upload_sock_) {
        http_upload_sock_->abort();
        http_upload_sock_->deleteLater();
        http_upload_sock_ = nullptr;
    }
    if (uploading_) {
        uploading_ = false;
        upload_bytes_.clear();
        if (is_connected()) {
            QJsonObject o;
            o["cmd"] = "CMD_UPLOAD_CANCEL";
            send_cmd_json(o);
        }
    }
}

// --- Built-in Offline Loopback Virtual Halot R6 Simulator Server (127.0.0.1) ---

HalotR6SimulatorServer::HalotR6SimulatorServer(QObject* parent)
    : QObject(parent)
{
    server_ = new QTcpServer(this);
    sim_timer_ = new QTimer(this);
    sim_timer_->setInterval(1000);
    connect(server_, &QTcpServer::newConnection, this, &HalotR6SimulatorServer::on_new_connection);
    connect(sim_timer_, &QTimer::timeout, this, &HalotR6SimulatorServer::on_sim_tick);

    sim_status_.machine_name = "HALOT-R6 (Offline Virtual Simulator)";
    sim_status_.firmware = "v2.2.15-SIM";
    sim_status_.state = "Idle";
    sim_status_.led_temp_c = 28.4;
    sim_status_.vat_temp_c = 23.2;
    sim_status_.z_pos_mm = 0.0;
    sim_status_.uv_pwm = 255;
    sim_status_.fan_rpm = 1850;
    sim_status_.wifi_rssi_dbm = -47;
    sim_status_.storage_free_mb = 3420.0;
    sim_status_.storage_total_mb = 4096.0;
    sim_status_.current_exposure_s = 2.2;
    sim_status_.bottom_exposure_s = 26.0;
    sim_status_.light_off_s = 1.5;
    sim_status_.lift_height_mm = 5.5;
    sim_status_.lift_speed_mm_m = 100.0;
    sim_files_.append({"calibration_matrix.cxdlpv4", "/mnt/UDISK/calibration_matrix.cxdlpv4", 184320, 40});
}

HalotR6SimulatorServer::~HalotR6SimulatorServer() {
    stop();
}

bool HalotR6SimulatorServer::start(quint16 port, const QString& required_password) {
    stop();
    required_password_ = required_password;
    // Strictly bind ONLY to 127.0.0.1 loopback (never exposed externally)
    if (!server_->listen(QHostAddress::LocalHost, port)) {
        emit log_message("Simulator failed to bind 127.0.0.1:" + QString::number(port) +
                         " — " + server_->errorString());
        return false;
    }
    sim_timer_->start();
    emit log_message(QString("Offline Virtual Halot R6 Simulator listening on ws://127.0.0.1:%1")
                         .arg(server_->serverPort()));
    return true;
}

void HalotR6SimulatorServer::stop() {
    sim_timer_->stop();
    for (ClientConn* c : clients_) {
        if (c->sock) {
            c->sock->disconnect();
            c->sock->abort();
            c->sock->deleteLater();
        }
        delete c;
    }
    clients_.clear();
    if (server_->isListening()) server_->close();
}

void HalotR6SimulatorServer::on_new_connection() {
    while (server_->hasPendingConnections()) {
        QTcpSocket* s = server_->nextPendingConnection();
        auto* c = new ClientConn();
        c->sock = s;
        c->authed = required_password_.isEmpty();
        clients_.append(c);

        connect(s, &QTcpSocket::readyRead, this, [this, c]() { handle_client_data(c); });
        connect(s, &QTcpSocket::disconnected, this, [this, c]() {
            clients_.removeOne(c);
            if (c->sock) c->sock->deleteLater();
            delete c;
        });
    }
}

void HalotR6SimulatorServer::handle_client_data(ClientConn* c) {
    c->rx.append(c->sock->readAll());

    if (!c->is_ws && !c->is_http_upload) {
        const int hdr_end = c->rx.indexOf("\r\n\r\n");
        if (hdr_end < 0) return;

        const QByteArray hdr = c->rx.left(hdr_end);
        if (hdr.startsWith("POST /upload")) {
            c->is_http_upload = true;
            c->http_header_end = hdr_end + 4;
            for (const QByteArray& line : hdr.split('\n')) {
                if (line.toLower().startsWith("content-length:")) {
                    c->http_content_len = line.mid(15).trimmed().toLongLong();
                }
            }
        } else {
            // RFC 6455 WebSocket server handshake
            QByteArray ws_key;
            for (const QByteArray& line : hdr.split('\n')) {
                const int col = line.indexOf(':');
                if (col > 0 && line.left(col).trimmed().toLower() == "sec-websocket-key") {
                    ws_key = line.mid(col + 1).trimmed();
                }
            }
            const QByteArray accept = QCryptographicHash::hash(ws_key + kWsMagicGuid, QCryptographicHash::Sha1).toBase64();
            QByteArray resp;
            resp += "HTTP/1.1 101 Switching Protocols\r\n";
            resp += "Upgrade: websocket\r\n";
            resp += "Connection: Upgrade\r\n";
            resp += "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
            c->sock->write(resp);
            c->sock->flush();
            c->rx.remove(0, hdr_end + 4);
            c->is_ws = true;
        }
    }

    if (c->is_http_upload) {
        if (c->http_content_len >= 0 && c->rx.size() >= c->http_header_end + c->http_content_len) {
            const QByteArray body = c->rx.mid(c->http_header_end, static_cast<int>(c->http_content_len));
            QString fname = "uploaded_http.cxdlpv4";
            const int fn_pos = body.indexOf("filename=\"");
            if (fn_pos >= 0) {
                const int fn_end = body.indexOf('"', fn_pos + 10);
                if (fn_end > fn_pos + 10) {
                    fname = QString::fromUtf8(body.mid(fn_pos + 10, fn_end - (fn_pos + 10)));
                }
            }
            bool exists = false;
            for (auto& fe : sim_files_) {
                if (fe.name == fname) { fe.size_bytes = static_cast<quint64>(body.size()); exists = true; break; }
            }
            if (!exists) {
                sim_files_.append({fname, "/mnt/UDISK/" + fname, static_cast<quint64>(body.size()), 120});
            }
            const QByteArray resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 23\r\nConnection: close\r\n\r\n{\"uploadOk\":true,\"ok\":1}";
            c->sock->write(resp);
            c->sock->flush();
            c->sock->disconnectFromHost();
        }
        return;
    }

    // Parse masked client WebSocket frames
    while (c->is_ws && c->rx.size() >= 2) {
        const quint8 b0 = static_cast<quint8>(c->rx[0]);
        const quint8 b1 = static_cast<quint8>(c->rx[1]);
        const quint8 opcode = b0 & 0x0Fu;
        const bool masked = (b1 & 0x80u) != 0;
        quint64 len = b1 & 0x7Fu;
        int off = 2;
        if (len == 126) {
            if (c->rx.size() < off + 2) return;
            len = (static_cast<quint64>(static_cast<quint8>(c->rx[off])) << 8) |
                  static_cast<quint64>(static_cast<quint8>(c->rx[off + 1]));
            off += 2;
        } else if (len == 127) {
            if (c->rx.size() < off + 8) return;
            len = 0;
            for (int k = 0; k < 8; ++k) len = (len << 8) | static_cast<quint64>(static_cast<quint8>(c->rx[off + k]));
            off += 8;
        }
        const int mlen = masked ? 4 : 0;
        const qint64 total = static_cast<qint64>(off + mlen) + static_cast<qint64>(len);
        if (c->rx.size() < total) return;

        quint8 mask[4] = {0, 0, 0, 0};
        if (masked) {
            for (int k = 0; k < 4; ++k) mask[k] = static_cast<quint8>(c->rx[off + k]);
            off += 4;
        }
        QByteArray payload = c->rx.mid(off, static_cast<int>(len));
        c->rx.remove(0, static_cast<int>(total));
        if (masked) {
            for (int i = 0; i < payload.size(); ++i) {
                payload[i] = static_cast<char>(static_cast<quint8>(payload[i]) ^ mask[i & 3]);
            }
        }

        if (opcode == 0x08) {
            c->sock->disconnectFromHost();
            return;
        } else if (opcode == 0x09) {
            send_ws_pong(c->sock, payload.left(125));
        } else if (opcode == 0x01) {
            handle_ws_text(c, QString::fromUtf8(payload));
        } else if (opcode == 0x02) {
            handle_ws_binary(c, payload);
        }
    }
}

void HalotR6SimulatorServer::send_ws_text(QTcpSocket* sock, const QString& text) {
    if (!sock || sock->state() != QAbstractSocket::ConnectedState) return;
    const QByteArray payload = text.toUtf8();
    const quint64 len = static_cast<quint64>(payload.size());
    QByteArray frame;
    frame.append(static_cast<char>(0x81));
    if (len < 126) {
        frame.append(static_cast<char>(len));
    } else if (len <= 0xFFFFu) {
        frame.append(static_cast<char>(126));
        frame.append(static_cast<char>((len >> 8) & 0xFFu));
        frame.append(static_cast<char>(len & 0xFFu));
    } else {
        frame.append(static_cast<char>(127));
        for (int s = 56; s >= 0; s -= 8) frame.append(static_cast<char>((len >> s) & 0xFFu));
    }
    frame.append(payload);
    sock->write(frame);
    sock->flush();
}

void HalotR6SimulatorServer::send_ws_pong(QTcpSocket* sock, const QByteArray& payload) {
    if (!sock || sock->state() != QAbstractSocket::ConnectedState) return;
    const QByteArray p = payload.left(125);
    QByteArray frame;
    frame.append(static_cast<char>(0x8A)); // FIN + Pong
    frame.append(static_cast<char>(p.size()));
    frame.append(p);
    sock->write(frame);
    sock->flush();
}

QJsonObject HalotR6SimulatorServer::build_status_json(uint64_t echo_seq, qint64 echo_client_ts) const {
    QJsonObject d;
    d["machineName"] = sim_status_.machine_name;
    d["firmware"] = sim_status_.firmware;
    d["printStatus"] = sim_status_.state;
    d["fileName"] = sim_status_.active_file;
    d["curSliceLayer"] = static_cast<int>(sim_status_.current_layer);
    d["totalSliceLayer"] = static_cast<int>(sim_status_.total_layers);
    d["progress"] = sim_status_.progress_percent;
    d["printTime"] = static_cast<int>(sim_status_.elapsed_s);
    d["remainTime"] = static_cast<int>(sim_status_.remaining_s);
    d["zPos"] = sim_status_.z_pos_mm;
    d["ledTemp"] = sim_status_.led_temp_c;
    d["vatTemp"] = sim_status_.vat_temp_c;
    d["uvOn"] = sim_status_.uv_light_on;
    d["uvPwm"] = static_cast<int>(sim_status_.uv_pwm);
    d["fanRpm"] = sim_status_.fan_rpm;
    d["wifiRssi"] = sim_status_.wifi_rssi_dbm;
    d["storageFreeMb"] = sim_status_.storage_free_mb;
    d["storageTotalMb"] = sim_status_.storage_total_mb;
    d["exposureSec"] = sim_status_.current_exposure_s;
    d["bottomExposureSec"] = sim_status_.bottom_exposure_s;
    d["lightOffSec"] = sim_status_.light_off_s;
    d["liftHeightMm"] = sim_status_.lift_height_mm;
    d["liftSpeedMmM"] = sim_status_.lift_speed_mm_m;
    if (echo_seq > 0) d["echoSeq"] = static_cast<double>(echo_seq);
    if (echo_client_ts > 0) d["echoClientTimeMs"] = static_cast<double>(echo_client_ts);
    QJsonObject root;
    root["cmd"] = (echo_seq > 0) ? "CMD_TELEMETRY_ACK" : "CMD_STATUS";
    root["data"] = d;
    return root;
}

QJsonObject HalotR6SimulatorServer::build_file_list_json() const {
    QJsonArray arr;
    for (const auto& f : sim_files_) {
        QJsonObject fo;
        fo["name"] = f.name;
        fo["path"] = f.full_path;
        fo["size"] = static_cast<double>(f.size_bytes);
        fo["layers"] = static_cast<int>(f.layer_count);
        arr.append(fo);
    }
    QJsonObject d;
    d["fileList"] = arr;
    QJsonObject root;
    root["cmd"] = "CMD_FILE_LIST";
    root["data"] = d;
    return root;
}

void HalotR6SimulatorServer::broadcast_status() {
    const QString txt = QString::fromUtf8(QJsonDocument(build_status_json()).toJson(QJsonDocument::Compact));
    for (ClientConn* c : clients_) {
        if (c->is_ws) send_ws_text(c->sock, txt);
    }
}

void HalotR6SimulatorServer::handle_ws_text(ClientConn* c, const QString& text) {
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isObject()) return;
    const QJsonObject root = doc.object();
    const QString cmd = root.value("cmd").toString();
    const QJsonObject data = root.value("data").toObject();

    if (cmd == "CMD_AUTH") {
        const QString pw = root.value("password").toString();
        const QString tk = root.value("token").toString();
        const QString exp_tk = QString::fromLatin1(
            QCryptographicHash::hash(required_password_.toUtf8(), QCryptographicHash::Md5).toHex());
        c->authed = required_password_.isEmpty() || pw == required_password_ || tk == exp_tk;
        QJsonObject r;
        r["cmd"] = "CMD_AUTH_RESP";
        r["authOk"] = c->authed;
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact)));
        return;
    }

    if (cmd == "CMD_GET_STATUS") {
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(build_status_json()).toJson(QJsonDocument::Compact)));
    } else if (cmd == "CMD_TELEMETRY_SYNC") {
        const uint64_t seq = static_cast<uint64_t>(data.value("seq").toDouble(1.0));
        const qint64 cts   = static_cast<qint64>(data.value("clientTimeMs").toDouble(0.0));
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(build_status_json(seq, cts)).toJson(QJsonDocument::Compact)));
    } else if (cmd == "CMD_SET_PRINT_PARAMS") {
        if (data.contains("exposureSec"))       sim_status_.current_exposure_s = std::clamp(data.value("exposureSec").toDouble(), 0.3, 30.0);
        if (data.contains("bottomExposureSec")) sim_status_.bottom_exposure_s  = std::clamp(data.value("bottomExposureSec").toDouble(), 5.0, 120.0);
        if (data.contains("lightOffSec"))       sim_status_.light_off_s        = std::clamp(data.value("lightOffSec").toDouble(), 0.5, 20.0);
        if (data.contains("liftHeightMm"))      sim_status_.lift_height_mm     = std::clamp(data.value("liftHeightMm").toDouble(), 2.0, 20.0);
        if (data.contains("liftSpeedMmM"))      sim_status_.lift_speed_mm_m    = std::clamp(data.value("liftSpeedMmM").toDouble(), 20.0, 300.0);
        if (data.contains("uvPwm"))             sim_status_.uv_pwm             = static_cast<uint32_t>(std::clamp(data.value("uvPwm").toInt(255), 0, 255));
        broadcast_status();
    } else if (cmd == "CMD_GET_FILE_LIST") {
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(build_file_list_json()).toJson(QJsonDocument::Compact)));
    } else if (cmd == "CMD_PRINT_START") {
        const QString fn = data.value("fileName").toString(QFileInfo(data.value("file").toString()).fileName());
        uint32_t layers = 80;
        for (const auto& f : sim_files_) {
            if (f.name == fn && f.layer_count > 0) { layers = f.layer_count; break; }
        }
        sim_status_.active_file = fn;
        sim_status_.state = "Printing";
        sim_status_.current_layer = 1;
        sim_status_.total_layers = layers;
        sim_status_.progress_percent = 100.0 / std::max<uint32_t>(1, layers);
        sim_status_.elapsed_s = 0;
        sim_status_.remaining_s = layers * 8;
        sim_status_.z_pos_mm = 0.05;
        sim_status_.uv_light_on = true;
        sim_status_.current_exposure_s = 2.2;
        broadcast_status();
    } else if (cmd == "CMD_PRINT_PAUSE") {
        if (sim_status_.state == "Printing") {
            sim_status_.state = "Paused";
            sim_status_.uv_light_on = false;
            broadcast_status();
        }
    } else if (cmd == "CMD_PRINT_RESUME") {
        if (sim_status_.state == "Paused") {
            sim_status_.state = "Printing";
            broadcast_status();
        }
    } else if (cmd == "CMD_PRINT_STOP") {
        sim_status_.state = "Idle";
        sim_status_.uv_light_on = false;
        sim_status_.remaining_s = 0;
        broadcast_status();
    } else if (cmd == "CMD_HOME_Z") {
        sim_status_.z_pos_mm = 0.0;
        broadcast_status();
    } else if (cmd == "CMD_MOVE_Z") {
        const double d = data.value("deltaMm").toDouble(0.0);
        sim_status_.z_pos_mm = std::clamp(sim_status_.z_pos_mm + d, 0.0, 160.0);
        broadcast_status();
    } else if (cmd == "CMD_STOP_MOTOR") {
        broadcast_status();
    } else if (cmd == "CMD_VAT_CLEAN") {
        vat_clean_remaining_s_ = std::clamp(data.value("durationSec").toInt(15), 3, 120);
        sim_status_.state = "VatClean";
        sim_status_.uv_light_on = true;
        broadcast_status();
    } else if (cmd == "CMD_UV_TEST") {
        uv_test_remaining_s_ = std::clamp(data.value("durationSec").toInt(10), 3, 60);
        sim_status_.state = "UvTest";
        sim_status_.uv_light_on = true;
        broadcast_status();
    } else if (cmd == "CMD_UV_OFF") {
        vat_clean_remaining_s_ = 0;
        uv_test_remaining_s_ = 0;
        sim_status_.uv_light_on = false;
        if (sim_status_.state == "VatClean" || sim_status_.state == "UvTest") sim_status_.state = "Idle";
        broadcast_status();
    } else if (cmd == "CMD_DELETE_FILE") {
        const QString fn = data.value("fileName").toString(QFileInfo(data.value("file").toString()).fileName());
        for (int i = 0; i < sim_files_.size(); ++i) {
            if (sim_files_[i].name == fn) { sim_files_.removeAt(i); break; }
        }
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(build_file_list_json()).toJson(QJsonDocument::Compact)));
    } else if (cmd == "CMD_UPLOAD_START") {
        rx_uploading_ = true;
        rx_upload_name_ = data.value("filename").toString("upload.cxdlpv4");
        rx_upload_expected_ = static_cast<quint64>(data.value("size").toDouble(0));
        rx_upload_buf_.clear();
        rx_upload_buf_.reserve(static_cast<int>(rx_upload_expected_));
    } else if (cmd == "CMD_UPLOAD_END") {
        rx_uploading_ = false;
        const bool ok = (rx_upload_expected_ == 0 || static_cast<quint64>(rx_upload_buf_.size()) == rx_upload_expected_);
        if (ok) {
            bool updated = false;
            for (auto& f : sim_files_) {
                if (f.name == rx_upload_name_) {
                    f.size_bytes = static_cast<quint64>(rx_upload_buf_.size());
                    updated = true;
                    break;
                }
            }
            if (!updated) {
                sim_files_.append({rx_upload_name_, "/mnt/UDISK/" + rx_upload_name_,
                                   static_cast<quint64>(rx_upload_buf_.size()), 100});
            }
        }
        QJsonObject resp;
        resp["cmd"] = "CMD_UPLOAD_DONE";
        resp["uploadOk"] = ok;
        resp["file"] = "/mnt/UDISK/" + rx_upload_name_;
        resp["message"] = ok ? ("Uploaded " + rx_upload_name_ + " (" + QString::number(rx_upload_buf_.size()) + " B)")
                             : "Upload size mismatch";
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(resp).toJson(QJsonDocument::Compact)));
        rx_upload_buf_.clear();
    } else if (cmd == "CMD_UPLOAD_CANCEL") {
        rx_uploading_ = false;
        rx_upload_buf_.clear();
    }
}

void HalotR6SimulatorServer::handle_ws_binary(ClientConn*, const QByteArray& bin) {
    if (rx_uploading_) {
        rx_upload_buf_.append(bin);
    }
}

void HalotR6SimulatorServer::on_sim_tick() {
    ++sim_tick_count_;
    // Subtle realistic idle WiFi RSSI & vat thermal micro-drift for live telemetry push even when Idle!
    sim_status_.wifi_rssi_dbm = -47 + static_cast<int>((sim_tick_count_ % 3) - 1);
    if (sim_status_.state == "Printing") {
        if (sim_status_.current_layer < sim_status_.total_layers) {
            ++sim_status_.current_layer;
            sim_status_.elapsed_s += 8;
            sim_status_.remaining_s = (sim_status_.total_layers - sim_status_.current_layer) * 8;
            sim_status_.progress_percent = (100.0 * sim_status_.current_layer) / std::max<uint32_t>(1, sim_status_.total_layers);
            sim_status_.z_pos_mm = sim_status_.current_layer * 0.05;
            sim_status_.led_temp_c = std::min(43.5, sim_status_.led_temp_c + 0.25);
            sim_status_.vat_temp_c = std::min(29.0, sim_status_.vat_temp_c + 0.05);
            sim_status_.fan_rpm = 3100 + static_cast<int>((sim_tick_count_ % 5) * 20);
            sim_status_.uv_light_on = (sim_status_.current_layer % 2 == 1);
        } else {
            sim_status_.state = "Finished";
            sim_status_.uv_light_on = false;
            sim_status_.remaining_s = 0;
            sim_status_.progress_percent = 100.0;
            sim_status_.fan_rpm = 1850;
        }
    } else if (vat_clean_remaining_s_ > 0) {
        --vat_clean_remaining_s_;
        sim_status_.led_temp_c = std::min(40.0, sim_status_.led_temp_c + 0.2);
        sim_status_.fan_rpm = 2900;
        if (vat_clean_remaining_s_ == 0) {
            sim_status_.state = "Idle";
            sim_status_.uv_light_on = false;
            sim_status_.fan_rpm = 1850;
        }
    } else if (uv_test_remaining_s_ > 0) {
        --uv_test_remaining_s_;
        if (uv_test_remaining_s_ == 0) {
            sim_status_.state = "Idle";
            sim_status_.uv_light_on = false;
        }
    } else {
        if (sim_status_.led_temp_c > 28.4) sim_status_.led_temp_c = std::max(28.4, sim_status_.led_temp_c - 0.15);
        sim_status_.fan_rpm = 1820 + static_cast<int>((sim_tick_count_ % 4) * 15);
    }

    // Unsolicited printer-to-host telemetry push every tick whenever any client is connected (zero upload needed!)
    if (!clients_.isEmpty()) {
        broadcast_status();
    }
}

} // namespace halot
