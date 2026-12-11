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
constexpr int kWsChunkBytes = 64 * 1024;
constexpr int kNativeProbeChunkBytes = 64 * 1024;
constexpr int kNativeStreamChunkBytes = 128 * 1024;
constexpr qint64 kWsMaxBufferedBytes = 256 * 1024;

// Standard IEEE 802.3 CRC-32 (init=0xFFFFFFFF, xorout=0xFFFFFFFF) for RFC 1952 Gzip trailer
uint32_t crc32_ieee_std(const uint8_t* data, std::size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

// Build RFC 1952 Gzip frame using Qt6's built-in zlib compressor (zero extra dependencies!)
QByteArray gzip_compress_bytes(const QByteArray& raw) {
    const QByteArray qc = qCompress(raw, 1); // [4B BE len][2B zlib hdr][raw deflate][4B adler32]
    if (qc.size() < 10) return {};
    QByteArray out;
    out.reserve(qc.size() + 12);
    static constexpr char kGzipHdr[10] = {
        '\x1f', '\x8b', '\x08', '\x00', '\x00', '\x00', '\x00', '\x00', '\x00', '\x03'
    };
    out.append(kGzipHdr, 10);
    out.append(qc.constData() + 6, qc.size() - 10); // raw RFC 1951 deflate stream
    const uint32_t crc = crc32_ieee_std(reinterpret_cast<const uint8_t*>(raw.constData()),
                                        static_cast<std::size_t>(raw.size()));
    const uint32_t isize = static_cast<uint32_t>(raw.size());
    for (int i = 0; i < 4; ++i) out.append(static_cast<char>((crc >> (i * 8)) & 0xFFu));
    for (int i = 0; i < 4; ++i) out.append(static_cast<char>((isize >> (i * 8)) & 0xFFu));
    return out;
}

// Decompress RFC 1950 raw zlib stream using Qt's qUncompress (prepends 4-byte BE expected length)
QByteArray raw_zlib_uncompress(const QByteArray& zdata, uint32_t max_expected_len) {
    if (zdata.size() < 6 || static_cast<quint8>(zdata[0]) != 0x78u) return {};
    QByteArray wrapped;
    wrapped.reserve(4 + zdata.size());
    for (int s = 24; s >= 0; s -= 8) wrapped.append(static_cast<char>((max_expected_len >> s) & 0xFFu));
    wrapped.append(zdata);
    return qUncompress(wrapped);
}

// --- Standard FIPS 46-3 DES-ECB (for Creality Halot Box "61383830" password token) ---
constexpr uint8_t kDesIP[64] = {
    58,50,42,34,26,18,10,2, 60,52,44,36,28,20,12,4,
    62,54,46,38,30,22,14,6, 64,56,48,40,32,24,16,8,
    57,49,41,33,25,17,9,1,  59,51,43,35,27,19,11,3,
    61,53,45,37,29,21,13,5, 63,55,47,39,31,23,15,7
};
constexpr uint8_t kDesFP[64] = {
    40,8,48,16,56,24,64,32, 39,7,47,15,55,23,63,31,
    38,6,46,14,54,22,62,30, 37,5,45,13,53,21,61,29,
    36,4,44,12,52,20,60,28, 35,3,43,11,51,19,59,27,
    34,2,42,10,50,18,58,26, 33,1,41,9,49,17,57,25
};
constexpr uint8_t kDesE[48] = {
    32,1,2,3,4,5,    4,5,6,7,8,9,     8,9,10,11,12,13,  12,13,14,15,16,17,
    16,17,18,19,20,21, 20,21,22,23,24,25, 24,25,26,27,28,29, 28,29,30,31,32,1
};
constexpr uint8_t kDesP[32] = {
    16,7,20,21, 29,12,28,17, 1,15,23,26, 5,18,31,10,
    2,8,24,14,  32,27,3,9,   19,13,30,6, 22,11,4,25
};
constexpr uint8_t kDesPC1[56] = {
    57,49,41,33,25,17,9,  1,58,50,42,34,26,18, 10,2,59,51,43,35,27, 19,11,3,60,52,44,36,
    63,55,47,39,31,23,15, 7,62,54,46,38,30,22, 14,6,61,53,45,37,29, 21,13,5,28,20,12,4
};
constexpr uint8_t kDesPC2[48] = {
    14,17,11,24,1,5,  3,28,15,6,21,10, 23,19,12,4,26,8,  16,7,27,20,13,2,
    41,52,31,37,47,55,30,40,51,45,33,48,44,49,39,56,34,53,46,42,50,36,29,32
};
constexpr uint8_t kDesShifts[16] = {1,1,2,2,2,2,2,2,1,2,2,2,2,2,2,1};
constexpr uint8_t kDesS[8][64] = {
    {14,4,13,1,2,15,11,8,3,10,6,12,5,9,0,7, 0,15,7,4,14,2,13,1,10,6,12,11,9,5,3,8,
     4,1,14,8,13,6,2,11,15,12,9,7,3,10,5,0, 15,12,8,2,4,9,1,7,5,11,3,14,10,0,6,13},
    {15,1,8,14,6,11,3,4,9,7,2,13,12,0,5,10, 3,13,4,7,15,2,8,14,12,0,1,10,6,9,11,5,
     0,14,7,11,10,4,13,1,5,8,12,6,9,3,2,15, 13,8,10,1,3,15,4,2,11,6,7,12,0,5,14,9},
    {10,0,9,14,6,3,15,5,1,13,12,7,11,4,2,8, 13,7,0,9,3,4,6,10,2,8,5,14,12,11,15,1,
     13,6,4,9,8,15,3,0,11,1,2,12,5,10,14,7, 1,10,13,0,6,9,8,7,4,15,14,3,11,5,2,12},
    {7,13,14,3,0,6,9,10,1,2,8,5,11,12,4,15, 13,8,11,5,6,15,0,3,4,7,2,12,1,10,14,9,
     10,6,9,0,12,11,7,13,15,1,3,14,5,2,8,4, 3,15,0,6,10,1,13,8,9,4,5,11,12,7,2,14},
    {2,12,4,1,7,10,11,6,8,5,3,15,13,0,14,9, 14,11,2,12,4,7,13,1,5,0,15,10,3,9,8,6,
     4,2,1,11,10,13,7,8,15,9,12,5,6,3,0,14, 11,8,12,7,1,14,2,13,6,15,0,9,10,4,5,3},
    {12,1,10,15,9,2,6,8,0,13,3,4,14,7,5,11, 10,15,4,2,7,12,9,5,6,1,13,14,0,11,3,8,
     9,14,15,5,2,8,12,3,7,0,4,10,1,13,11,6, 4,3,2,12,9,5,15,10,11,14,1,7,6,0,8,13},
    {4,11,2,14,15,0,8,13,3,12,9,7,5,10,6,1, 13,0,11,7,4,9,1,10,14,3,5,12,2,15,8,6,
     1,4,11,13,12,3,7,14,10,15,6,8,0,5,9,2, 6,11,13,8,1,4,10,7,9,5,0,15,14,2,3,12},
    {13,2,8,4,6,15,11,1,10,9,3,14,5,0,12,7, 1,15,13,8,10,3,7,4,12,5,6,11,0,14,9,2,
     7,11,4,1,9,12,14,2,0,6,10,13,15,3,5,8, 2,1,14,7,4,10,8,13,15,12,9,0,3,5,6,11}
};

uint64_t des_permute(uint64_t in, const uint8_t* tbl, int in_bits, int out_bits) {
    uint64_t out = 0;
    for (int i = 0; i < out_bits; ++i) {
        const uint64_t bit = (in >> (in_bits - tbl[i])) & 1ULL;
        out = (out << 1) | bit;
    }
    return out;
}

uint64_t des_encrypt_block(uint64_t block, uint64_t key64) {
    uint64_t k56 = des_permute(key64, kDesPC1, 64, 56);
    uint32_t C = static_cast<uint32_t>((k56 >> 28) & 0x0FFFFFFFu);
    uint32_t D = static_cast<uint32_t>(k56 & 0x0FFFFFFFu);
    uint64_t subkeys[16];
    for (int r = 0; r < 16; ++r) {
        const uint8_t s = kDesShifts[r];
        C = ((C << s) | (C >> (28 - s))) & 0x0FFFFFFFu;
        D = ((D << s) | (D >> (28 - s))) & 0x0FFFFFFFu;
        const uint64_t cd = (static_cast<uint64_t>(C) << 28) | D;
        subkeys[r] = des_permute(cd, kDesPC2, 56, 48);
    }

    uint64_t ip = des_permute(block, kDesIP, 64, 64);
    uint32_t L = static_cast<uint32_t>(ip >> 32);
    uint32_t R = static_cast<uint32_t>(ip & 0xFFFFFFFFu);

    for (int r = 0; r < 16; ++r) {
        const uint64_t er = des_permute(R, kDesE, 32, 48) ^ subkeys[r];
        uint32_t s_out = 0;
        for (int i = 0; i < 8; ++i) {
            const uint8_t b6 = static_cast<uint8_t>((er >> (42 - i * 6)) & 0x3Fu);
            const uint8_t row = static_cast<uint8_t>(((b6 & 0x20u) >> 4) | (b6 & 0x01u));
            const uint8_t col = static_cast<uint8_t>((b6 >> 1) & 0x0Fu);
            s_out = (s_out << 4) | kDesS[i][row * 16 + col];
        }
        const uint32_t f = static_cast<uint32_t>(des_permute(s_out, kDesP, 32, 32));
        const uint32_t next_r = L ^ f;
        L = R;
        R = next_r;
    }

    const uint64_t pre = (static_cast<uint64_t>(R) << 32) | L;
    return des_permute(pre, kDesFP, 64, 64);
}

// Type-safe JSON value helpers (handles numbers, numeric strings like "42", and integer enums!)
bool json_as_double(const QJsonValue& v, double& out) {
    if (v.isDouble()) { out = v.toDouble(); return true; }
    if (v.isString()) {
        bool ok = false;
        const double d = v.toString().trimmed().toDouble(&ok);
        if (ok) { out = d; return true; }
    }
    if (v.isBool()) { out = v.toBool() ? 1.0 : 0.0; return true; }
    return false;
}

bool json_as_int(const QJsonValue& v, int& out) {
    double d = 0.0;
    if (!json_as_double(v, d)) return false;
    out = static_cast<int>(std::llround(d));
    return true;
}

bool json_as_bool(const QJsonValue& v, bool& out) {
    if (v.isBool()) { out = v.toBool(); return true; }
    int iv = 0;
    if (json_as_int(v, iv)) { out = (iv != 0); return true; }
    if (v.isString()) {
        const QString s = v.toString().trimmed().toLower();
        if (s == "true" || s == "on" || s == "yes") { out = true; return true; }
        if (s == "false" || s == "off" || s == "no") { out = false; return true; }
    }
    return false;
}

QString normalize_halot_state(const QJsonValue& v) {
    if (v.isDouble() || (v.isString() && !v.toString().isEmpty() && v.toString()[0].isDigit())) {
        int code = -1;
        if (json_as_int(v, code)) {
            switch (code) {
            case 0: return "Idle";
            case 1: return "Printing";
            case 2: return "Paused";
            case 3: return "Finished";
            case 4: return "Stopped";
            case 5: return "VatClean";
            default: return "State " + QString::number(code);
            }
        }
    }
    const QString s = v.toString().trimmed();
    const QString up = s.toUpper();
    if (up.isEmpty()) return {};
    if (up == "PRINT_IDLE" || up == "PRINT_GENERAL" || up == "IDLE" || up == "READY") return "Idle";
    if (up == "PRINT_PROCESSING" || up == "PRINTING" || up == "BUSY") return "Printing";
    if (up == "PRINT_PAUSE" || up == "PRINT_PAUSED" || up == "PAUSED" || up == "PAUSE") return "Paused";
    if (up == "PRINT_COMPLETING" || up == "PRINT_COMPLETE" || up == "COMPLETE" || up == "COMPLETED" || up == "FINISHED") return "Finished";
    if (up == "PRINT_STOPPING" || up == "PRINT_STOP" || up == "STOPPED") return "Idle";
    if (up == "TOKEN_ERROR") return "TOKEN_ERROR";
    return s;
}
} // namespace

uint64_t halot_des_encrypt_block_u64(uint64_t block, uint64_t key64) {
    return des_encrypt_block(block, key64);
}

QString compute_halot_des_token(const QString& password) {
    // Exact Creality Halot Box token algorithm (verified against HalotMageProSharp CryptoUtil.cs):
    //   EncryptionKey = { 0x61, 0x38, 0x35, 0x65, 0x39, 0x64, 0x36, 0x38 } ("a85e9d68")
    //   IV            = { 0x00, ... } (8 zero bytes)
    //   LowerKey      = { 0xAC, 0x47, 0xB0, 0x02, 0x88, 0x15, 0x6E, 0x5C }
    //   Encrypt ASCII(password) with DES-CBC (PKCS7 padding), take first 8 bytes;
    //   if password.length > 4, append LowerKey (making 16 bytes); then Base64-encode.
    if (password.isEmpty()) return {};

    const QByteArray plain = password.toLatin1();
    uint8_t blk_bytes[8] = {};
    if (plain.size() < 8) {
        const uint8_t pad = static_cast<uint8_t>(8 - plain.size());
        for (int i = 0; i < plain.size(); ++i) blk_bytes[i] = static_cast<uint8_t>(plain[i]);
        for (int i = plain.size(); i < 8; ++i) blk_bytes[i] = pad;
    } else {
        for (int i = 0; i < 8; ++i) blk_bytes[i] = static_cast<uint8_t>(plain[i]);
    }

    // IV is all zeros, so block 0 of DES-CBC is directly DES(block0 ^ 0, EncryptionKey)
    const uint8_t key_bytes[8] = {0x61, 0x38, 0x35, 0x65, 0x39, 0x64, 0x36, 0x38}; // "a85e9d68"
    uint64_t key64 = 0;
    uint64_t blk64 = 0;
    for (int i = 0; i < 8; ++i) {
        key64 = (key64 << 8) | key_bytes[i];
        blk64 = (blk64 << 8) | blk_bytes[i];
    }

    const uint64_t enc = des_encrypt_block(blk64, key64);
    QByteArray token_bytes;
    token_bytes.reserve(plain.size() > 4 ? 16 : 8);
    for (int s = 56; s >= 0; s -= 8) {
        token_bytes.append(static_cast<char>((enc >> s) & 0xFFu));
    }

    if (plain.size() > 4) {
        static constexpr uint8_t kLowerKey[8] = {0xAC, 0x47, 0xB0, 0x02, 0x88, 0x15, 0x6E, 0x5C};
        for (int i = 0; i < 8; ++i) {
            token_bytes.append(static_cast<char>(kLowerKey[i]));
        }
    }
    return QString::fromLatin1(token_bytes.toBase64());
}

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
    ws_upload_timer_->setInterval(10);

    ws_upload_ack_timer_ = new QTimer(this);
    ws_upload_ack_timer_->setSingleShot(true);

    ws_upload_verify_timer_ = new QTimer(this);
    ws_upload_verify_timer_->setSingleShot(true);

    scan_batch_timer_ = new QTimer(this);
    scan_batch_timer_->setInterval(40);

    connect(ws_, &HalotWebSocket::connected, this, &HalotWifiClient::on_ws_connected);
    connect(ws_, &HalotWebSocket::disconnected, this, &HalotWifiClient::on_ws_disconnected);
    connect(ws_, &HalotWebSocket::text_message_received, this, &HalotWifiClient::on_ws_text);
    connect(ws_, &HalotWebSocket::binary_message_received, this, &HalotWifiClient::on_ws_binary);
    connect(ws_, &HalotWebSocket::pong_received, this, &HalotWifiClient::on_ws_pong);
    connect(ws_, &HalotWebSocket::error_occurred, this, &HalotWifiClient::on_ws_error);
    connect(poll_timer_, &QTimer::timeout, this, &HalotWifiClient::on_poll_tick);
    connect(reconnect_timer_, &QTimer::timeout, this, &HalotWifiClient::on_reconnect_tick);
    connect(ws_upload_timer_, &QTimer::timeout, this, &HalotWifiClient::pump_ws_upload_chunk);
    connect(ws_upload_ack_timer_, &QTimer::timeout, this, &HalotWifiClient::on_upload_ack_timeout);
    connect(ws_upload_verify_timer_, &QTimer::timeout, this, &HalotWifiClient::on_upload_verify_timeout);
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
    status_.token_error = false;
    status_.state = "Connected";
    status_.last_rx_epoch_ms = QDateTime::currentMSecsSinceEpoch();
    status_.link_stale = false;
    emit connection_changed(true, QString("Connected to ws://%1:%2 (live bidirectional telemetry active)").arg(target_host_).arg(target_port_));
    emit status_updated(status_);

    if (password_.size() > 8) {
        emit error_message("Warning: Creality Halot firmware rejects passwords longer than 8 characters with TOKEN_ERROR.");
    }

    // Native Creality Halot Box handshake: send VERSION_CHECK first, then stagger GET_PRINT_STATUS
    // by 180 ms so embedded Halot firmware never receives two pipelined JSON frames in one TCP segment.
    if (dialect_ != HalotProtocolDialect::ExtendedSync) {
        check_version();
        QTimer::singleShot(180, this, [this]() {
            if (is_connected() && !uploading_) {
                request_status();
            }
        });
    } else {
        if (!password_.isEmpty()) {
            QJsonObject auth;
            auth["cmd"] = "CMD_AUTH";
            auth["password"] = password_;
            auth["token"] = current_auth_token();
            send_cmd_json(auth);
        }
        request_status();
        request_file_list();
    }
    if (telemetry_enabled_) {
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

QString HalotWifiClient::current_auth_token() const {
    return password_.isEmpty() ? QString() : compute_halot_des_token(password_);
}

void HalotWifiClient::check_version() {
    if (!is_connected()) return;
    last_req_sent_ms_ = QDateTime::currentMSecsSinceEpoch();
    QJsonObject vc;
    vc["cmd"] = "VERSION_CHECK";
    send_cmd_json(vc);
}

void HalotWifiClient::send_telemetry_heartbeat() {
    if (!is_connected()) return;
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    ++status_.heartbeat_seq;
    last_ping_sent_ms_ = now_ms;
    last_req_sent_ms_  = now_ms;

    const QString tok = current_auth_token();
    if (dialect_ == HalotProtocolDialect::ExtendedSync) {
        ws_->send_ping(QByteArray::number(now_ms));
        QJsonObject host_info;
        host_info["seq"] = static_cast<double>(status_.heartbeat_seq);
        host_info["clientTimeMs"] = static_cast<double>(now_ms);
        host_info["hostName"] = QHostInfo::localHostName();
        host_info["clientVersion"] = "STL-CLO-HalotCompanion-0.4-r1";
        host_info["lastRttMs"] = status_.rtt_ms;
        host_info["intervalMs"] = telemetry_interval_ms_;

        QJsonObject pkt;
        pkt["cmd"] = "CMD_TELEMETRY_SYNC";
        if (!tok.isEmpty()) pkt["token"] = tok;
        pkt["data"] = host_info;
        send_cmd_json(pkt);
        return;
    }

    // Native Creality Halot Box protocol (Auto & HalotBoxNative):
    // Keep it strictly clean (no unsolicited Ping frames, exact GET_PRINT_STATUS + token)
    // matching official Halot Box / HalotMageProSharp behavior!
    QJsonObject native_req;
    native_req["cmd"] = "GET_PRINT_STATUS";
    native_req["token"] = tok;
    send_cmd_json(native_req);
}

void HalotWifiClient::push_live_print_params(const LivePrintParams& params) {
    const QString tok = current_auth_token();
    if (dialect_ != HalotProtocolDialect::ExtendedSync) {
        // Exact Creality Halot Box PRINT_PARA_SET command (live tuning without upload!)
        const int bot_layers = std::clamp(static_cast<int>(params.bottom_layers), 1, 10);
        const int light_off  = std::clamp(static_cast<int>(std::llround(params.light_off_s)), 0, 20);
        // Halot eleSpeed is 1..10 mm/s (convert from mm/min)
        const int ele_spd    = std::clamp(static_cast<int>(std::llround(params.lift_speed_mm_m / 60.0)), 1, 10);
        const int init_exp   = std::clamp(static_cast<int>(std::llround(params.bottom_exposure_s)), 1, 70);
        const double p_exp   = std::clamp(params.normal_exposure_s, 0.5, 10.0);
        const int rise_h     = std::clamp(static_cast<int>(std::llround(params.lift_height_mm)), 5, 20);

        QJsonObject o;
        o["cmd"]               = "PRINT_PARA_SET";
        o["bottomExposureNum"] = QString::number(bot_layers);
        o["delayLight"]        = QString::number(light_off);
        o["eleSpeed"]          = QString::number(ele_spd);
        o["initExposure"]      = QString::number(init_exp);
        o["printExposure"]     = QString::number(p_exp, 'f', 2);
        o["printHeight"]       = QString::number(rise_h);
        o["token"]             = tok;
        send_cmd_json(o);
        return;
    }

    QJsonObject d;
    d["exposureSec"] = params.normal_exposure_s;
    d["bottomExposureSec"] = params.bottom_exposure_s;
    d["lightOffSec"] = params.light_off_s;
    d["liftHeightMm"] = params.lift_height_mm;
    d["liftSpeedMmM"] = params.lift_speed_mm_m;
    d["bottomLayers"] = static_cast<int>(params.bottom_layers);
    d["uvPwm"] = static_cast<int>(std::clamp<uint32_t>(params.uv_pwm, 0u, 255u));
    QJsonObject o;
    o["cmd"] = "CMD_SET_PRINT_PARAMS";
    if (!tok.isEmpty()) o["token"] = tok;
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
    if (last_req_sent_ms_ == 0) last_req_sent_ms_ = QDateTime::currentMSecsSinceEpoch();
    emit protocol_log("TX", text);
    ws_->send_text(text);
    // Always refresh link TX counters in UI immediately!
    emit status_updated(status_);
}

void HalotWifiClient::request_status() {
    last_req_sent_ms_ = QDateTime::currentMSecsSinceEpoch();
    const QString tok = current_auth_token();
    QJsonObject o;
    o["cmd"] = (dialect_ == HalotProtocolDialect::ExtendedSync) ? "CMD_GET_STATUS" : "GET_PRINT_STATUS";
    o["token"] = tok;
    send_cmd_json(o);
}

void HalotWifiClient::request_file_list() {
    const QString tok = current_auth_token();
    QJsonObject o;
    o["cmd"] = (dialect_ == HalotProtocolDialect::ExtendedSync) ? "CMD_GET_FILE_LIST" : "GET_PRINT_FILE_LIST";
    o["token"] = tok;
    send_cmd_json(o);
}

void HalotWifiClient::start_print(const QString& remote_file_path) {
    const QString tok = current_auth_token();
    const QString fname = QFileInfo(remote_file_path).fileName();
    QJsonObject o;
    if (dialect_ != HalotProtocolDialect::ExtendedSync) {
        o["cmd"] = "START_PRINT";
        o["filename"] = fname;
        o["token"] = tok;
    } else {
        QJsonObject data;
        data["file"] = remote_file_path;
        data["fileName"] = fname;
        o["cmd"] = "CMD_PRINT_START";
        o["token"] = tok;
        o["data"] = data;
    }
    send_cmd_json(o);
}

void HalotWifiClient::pause_print() {
    const QString tok = current_auth_token();
    QJsonObject o;
    o["cmd"] = (dialect_ != HalotProtocolDialect::ExtendedSync) ? "PRINT_PAUSE" : "CMD_PRINT_PAUSE";
    o["token"] = tok;
    send_cmd_json(o);
}

void HalotWifiClient::resume_print() {
    const QString tok = current_auth_token();
    QJsonObject o;
    // On native Creality Halot Box firmware, PRINT_PAUSE toggles Pause <-> Resume
    o["cmd"] = (dialect_ != HalotProtocolDialect::ExtendedSync) ? "PRINT_PAUSE" : "CMD_PRINT_RESUME";
    o["token"] = tok;
    send_cmd_json(o);
}

void HalotWifiClient::stop_print() {
    const QString tok = current_auth_token();
    QJsonObject o;
    o["cmd"] = (dialect_ != HalotProtocolDialect::ExtendedSync) ? "PRINT_STOP" : "CMD_PRINT_STOP";
    o["token"] = tok;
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
    handle_incoming_json_payload(msg.toUtf8());
}

void HalotWifiClient::on_ws_binary(const QByteArray& data) {
    // Some embedded Creality Halot firmwares send JSON telemetry inside Binary WebSocket frames (opcode 0x02)!
    handle_incoming_json_payload(data);
}

void HalotWifiClient::handle_incoming_json_payload(const QByteArray& raw_bytes) {
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    ++status_.rx_packets;
    status_.last_rx_epoch_ms = now_ms;
    status_.link_stale = false;

    // Application-layer RTT fallback (works even if printer ignores RFC 6455 Ping/Pong!)
    if (last_req_sent_ms_ > 0 && now_ms >= last_req_sent_ms_) {
        const double app_rtt = static_cast<double>(now_ms - last_req_sent_ms_);
        if (app_rtt < 10000.0) status_.rtt_ms = app_rtt;
        last_req_sent_ms_ = 0;
    }

    // Strip embedded-firmware trailing NUL ('\0') bytes & whitespace that break QJsonDocument::fromJson()!
    QByteArray clean = raw_bytes;
    clean.replace('\0', "");
    clean = clean.trimmed();

    const QString text = QString::fromUtf8(clean);
    status_.last_rx_preview = text.left(260);
    emit protocol_log("RX", text);

    // Parse single JSON object or multiple concatenated JSON objects ({...}{...})
    bool parsed_any = false;
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(clean, &pe);
    if (pe.error == QJsonParseError::NoError && doc.isObject()) {
        parse_telemetry_json(doc.object());
        parsed_any = true;
    } else {
        int depth = 0;
        int start = -1;
        bool in_str = false;
        bool esc = false;
        for (int i = 0; i < clean.size(); ++i) {
            const char ch = clean[i];
            if (in_str) {
                if (esc) esc = false;
                else if (ch == '\\') esc = true;
                else if (ch == '"') in_str = false;
                continue;
            }
            if (ch == '"') { in_str = true; continue; }
            if (ch == '{') {
                if (depth == 0) start = i;
                ++depth;
            } else if (ch == '}' && depth > 0) {
                --depth;
                if (depth == 0 && start >= 0) {
                    const QJsonDocument sub = QJsonDocument::fromJson(clean.mid(start, i - start + 1));
                    if (sub.isObject()) {
                        parse_telemetry_json(sub.object());
                        parsed_any = true;
                    }
                    start = -1;
                }
            }
        }
    }

    // Always emit status_updated on every RX packet so TX/RX, RTT & raw telemetry preview update live!
    if (!parsed_any) {
        status_.connected = is_connected();
        emit status_updated(status_);
    }
}

void HalotWifiClient::parse_telemetry_json(const QJsonObject& root) {
    // Collect root + any nested payload container ("data", "result", "info", "params", "status")
    QVector<QJsonObject> objs;
    objs.append(root);
    for (const char* nested : {"data", "result", "info", "params", "status"}) {
        if (root.value(nested).isObject()) objs.append(root.value(nested).toObject());
    }

    auto find_val = [&](std::initializer_list<const char*> keys, QJsonValue& out) -> bool {
        for (const QJsonObject& o : objs) {
            for (const char* k : keys) {
                if (o.contains(k) && !o.value(k).isNull() && !o.value(k).isUndefined()) {
                    out = o.value(k);
                    return true;
                }
            }
        }
        return false;
    };

    const QString cmd = root.value("cmd").toString();
    QJsonValue v;

    if (root.contains("authOk")) {
        bool aok = true;
        if (json_as_bool(root.value("authOk"), aok)) {
            status_.authenticated = aok;
            if (!aok) emit error_message("Printer rejected authentication password/token.");
        }
    }

    // Parse upload handshake, progress & verification across native Halot Box (START_FILE / START_DATA / CHECK_DATA) and Extended modes
    if (cmd == "START_FILE") {
        int ec = 0;
        if (find_val({"errorcode", "errorCode"}, v) && json_as_int(v, ec) && ec != 0) {
            int ws_st = -1;
            if (find_val({"wifistate", "wifiState"}, v)) json_as_int(v, ws_st);
            uploading_ = false;
            upload_waiting_ack_ = false;
            upload_stream_started_ = false;
            ws_upload_ack_timer_->stop();
            ws_upload_timer_->stop();
            ws_upload_verify_timer_->stop();
            upload_bytes_.clear();
            QString msg = QString("Halot R6 rejected START_FILE (errorcode=%1").arg(ec);
            if (ws_st >= 0) msg += QString(", wifistate=%1").arg(ws_st);
            msg += "). Ensure a FAT32 USB drive is inserted (if R6 has no free storage) & printer is on Home/Idle screen.";
            emit upload_finished(false, msg);
        } else if (uploading_ && upload_native_mode_ && upload_waiting_ack_) {
            bool comp = false;
            if (find_val({"compress"}, v) && json_as_bool(v, comp)) {
                upload_printer_compress_ = comp;
            }
            double off_d = 0.0;
            if (find_val({"offset"}, v) && json_as_double(v, off_d) && off_d > 0.0 &&
                static_cast<quint64>(off_d) < static_cast<quint64>(upload_bytes_.size())) {
                upload_offset_ = static_cast<quint64>(off_d);
            }
            ws_upload_ack_timer_->stop();
            begin_native_binary_transfer();
        }
    }
    if (cmd == "START_DATA") {
        int ec = 0;
        if (find_val({"errorcode", "errorCode"}, v) && json_as_int(v, ec) && ec != 0) {
            uploading_ = false;
            upload_waiting_ack_ = false;
            upload_stream_started_ = false;
            upload_waiting_chunk_ack_ = false;
            ws_upload_ack_timer_->stop();
            ws_upload_timer_->stop();
            ws_upload_verify_timer_->stop();
            upload_bytes_.clear();
            emit upload_finished(false, QString("Halot R6 file transfer error (START_DATA errorcode=%1).").arg(ec));
        } else {
            double rec_d = 0.0, tot_d = 0.0;
            const bool has_rec = find_val({"received"}, v) && json_as_double(v, rec_d);
            const bool has_tot = find_val({"size"}, v) && json_as_double(v, tot_d) && tot_d > 0.0;
            const quint64 rec = has_rec ? static_cast<quint64>(std::max(0.0, rec_d)) : 0;
            const quint64 tot = has_tot ? static_cast<quint64>(tot_d) : static_cast<quint64>(upload_bytes_.size());

            if (uploading_ && upload_native_mode_ && upload_waiting_chunk_ack_) {
                upload_waiting_chunk_ack_ = false;
                auto codec_name = [](NativeUploadCodec c) -> const char* {
                    switch (c) {
                    case NativeUploadCodec::QtQCompress:     return "Qt qCompress";
                    case NativeUploadCodec::RawZlib:         return "Raw zlib (RFC 1950)";
                    case NativeUploadCodec::Gzip:            return "Gzip (RFC 1952)";
                    case NativeUploadCodec::RawUncompressed: return "Raw Uncompressed";
                    }
                    return "Unknown";
                };

                if (rec > upload_offset_) {
                    if (!upload_codec_locked_) {
                        upload_codec_locked_ = true;
                        emit protocol_log("INFO", QString("Halot R6 accepted chunk codec '%1' (received=%2 / %3)!")
                                                      .arg(codec_name(upload_codec_queue_[upload_codec_idx_]))
                                                      .arg(rec).arg(tot));
                    }
                    upload_offset_ = rec;
                    emit upload_progress(upload_offset_, tot,
                                         QString("Halot R6 receiving %1 (%2%)...")
                                             .arg(upload_filename_)
                                             .arg(static_cast<int>((upload_offset_ * 100) / std::max<quint64>(1, tot))));
                    if (upload_offset_ < static_cast<quint64>(upload_bytes_.size())) {
                        QTimer::singleShot(0, this, [this]() { send_next_native_chunk(); });
                    } else {
                        emit upload_progress(tot, tot, "Sent 100% — waiting for Halot R6 CHECK_DATA verification...");
                        ws_upload_verify_timer_->start(20000);
                    }
                } else if (!upload_codec_locked_) {
                    const QString failed_name = codec_name(upload_codec_queue_[upload_codec_idx_]);
                    ++upload_codec_idx_;
                    if (upload_codec_idx_ < upload_codec_queue_.size()) {
                        const QString next_name = codec_name(upload_codec_queue_[upload_codec_idx_]);
                        emit protocol_log("INFO", QString("Printer reported received=%1 with %2 — retrying chunk #0 with %3...")
                                                      .arg(rec).arg(failed_name, next_name));
                        QTimer::singleShot(0, this, [this]() { send_next_native_chunk(); });
                    } else {
                        uploading_ = false;
                        upload_stream_started_ = false;
                        ws_upload_verify_timer_->stop();
                        upload_bytes_.clear();
                        emit upload_finished(false,
                            "Halot R6 returned received=0 for all 4 codecs (qCompress, zlib, gzip, raw). "
                            "Copy the WiFi JSON Log so we can inspect the exact codec.");
                    }
                } else {
                    // Already locked codec but received did not advance — retry once or wait
                    if (ws_upload_verify_timer_->isActive()) ws_upload_verify_timer_->start(20000);
                }
            } else if (has_rec && has_tot) {
                if (ws_upload_verify_timer_->isActive()) ws_upload_verify_timer_->start(20000);
                emit upload_progress(rec, tot,
                                     QString("Halot R6 receiving %1 (%2%)...")
                                         .arg(upload_filename_)
                                         .arg(static_cast<int>((rec * 100) / std::max<quint64>(1, tot))));
            }
        }
    }
    if (cmd == "CHECK_DATA") {
        // Real Creality Halot R6 firmware returns "checkstate": 1 on MD5/file verification SUCCESS, 0 on failure!
        int cst = 1;
        const bool ok = (find_val({"checkstate", "checkState"}, v) && json_as_int(v, cst)) ? (cst == 1) : true;
        const bool auto_start = upload_start_after_;
        const QString uploaded_name = upload_filename_;
        const quint64 uploaded_size = static_cast<quint64>(upload_bytes_.size());
        uploading_ = false;
        upload_waiting_ack_ = false;
        upload_stream_started_ = false;
        upload_waiting_chunk_ack_ = false;
        ws_upload_ack_timer_->stop();
        ws_upload_timer_->stop();
        ws_upload_verify_timer_->stop();
        upload_bytes_.clear();
        emit upload_finished(ok, ok ? ("Uploaded & verified " + uploaded_name + " (checkstate=1)")
                                    : QString("Halot R6 file verification failed (checkstate=%1).").arg(cst));
        if (ok) {
            if (dialect_ == HalotProtocolDialect::ExtendedSync) {
                request_file_list();
            } else {
                // Track uploaded files locally so they appear in Printer Files tab for 1-click Start Print
                bool found = false;
                for (auto& fe : remote_files_) {
                    if (fe.name == uploaded_name) {
                        fe.size_bytes = uploaded_size;
                        found = true;
                        break;
                    }
                }
                if (!found && !uploaded_name.isEmpty()) {
                    remote_files_.append({uploaded_name, uploaded_name, uploaded_size, 0});
                }
                emit file_list_updated(remote_files_);
            }
            if (auto_start) {
                QTimer::singleShot(250, this, [this, fn = uploaded_name]() {
                    if (is_connected()) start_print(fn);
                });
            }
        }
    }
    if (cmd == "CMD_UPLOAD_DONE" || root.contains("uploadOk")) {
        bool ok = true;
        json_as_bool(root.value("uploadOk"), ok);
        const QString rmsg = root.value("message").toString(ok ? "Upload complete." : "Upload failed.");
        const QString rpath = root.value("file").toString("/mnt/UDISK/" + upload_filename_);
        const bool auto_start = upload_start_after_;
        uploading_ = false;
        upload_waiting_ack_ = false;
        upload_stream_started_ = false;
        ws_upload_ack_timer_->stop();
        ws_upload_timer_->stop();
        ws_upload_verify_timer_->stop();
        upload_bytes_.clear();
        emit upload_finished(ok, rmsg);
        if (ok) {
            request_file_list();
            if (auto_start) start_print(rpath);
        }
    }

    // Native Halot Box command ACKs (do NOT overwrite print state with "status": "OK" / "FAIL"!)
    const bool is_cmd_ack = (cmd == "START_PRINT" || cmd == "PRINT_PAUSE" || cmd == "PRINT_STOP" ||
                             cmd == "PRINT_PARA_SET" || cmd == "START_FILE" || cmd == "START_DATA" ||
                             cmd == "CHECK_DATA");
    if (cmd == "START_PRINT" || cmd == "PRINT_PAUSE" || cmd == "PRINT_STOP" || cmd == "PRINT_PARA_SET") {
        const QString ack_st = root.value("status").toString();
        if (ack_st.toUpper() == "TOKEN_ERROR") {
            status_.token_error = true;
            status_.authenticated = false;
            status_.state = "TOKEN_ERROR";
            emit token_error_received(
                "Halot R6 returned TOKEN_ERROR for " + cmd +
                "! Enter the exact 1-8 character Password from Settings -> Print Settings -> HALOT BOX -> Password.");
        } else if (!ack_st.isEmpty()) {
            // Refresh actual printer state shortly after a control command ACK
            QTimer::singleShot(250, this, [this]() {
                if (is_connected() && !uploading_) request_status();
            });
        }
    }

    // Parse file list payloads across Halot firmware variants
    QJsonValue fl_val;
    if (find_val({"fileList", "files", "list"}, fl_val) && fl_val.isArray()) {
        const QJsonArray arr = fl_val.toArray();
        remote_files_.clear();
        for (const QJsonValue& v : arr) {
            PrinterFileEntry fe;
            if (v.isString()) {
                fe.full_path = v.toString();
                fe.name = QFileInfo(fe.full_path).fileName();
            } else if (v.isObject()) {
                const QJsonObject fo = v.toObject();
                fe.name = fo.value("name").toString(fo.value("fileName").toString(fo.value("filename").toString()));
                fe.full_path = fo.value("path").toString("/mnt/UDISK/" + fe.name);
                double sz = 0.0;
                int ly = 0;
                if (json_as_double(fo.value("size"), sz)) fe.size_bytes = static_cast<quint64>(std::max(0.0, sz));
                if (json_as_int(fo.value("layers"), ly) || json_as_int(fo.value("sliceLayerCount"), ly)) {
                    fe.layer_count = static_cast<uint32_t>(std::max(0, ly));
                }
            }
            if (!fe.name.isEmpty()) remote_files_.append(fe);
        }
        emit file_list_updated(remote_files_);
    }

    // Type-safe telemetry extraction across Halot Box, Halot One, Halot Mage & Halot R6 firmwares
    double dv = 0.0;
    int iv = 0;
    bool bv = false;

    if (find_val({"machineName", "model", "printerName", "deviceName"}, v) && v.isString()) {
        status_.machine_name = v.toString();
    }
    if (find_val({"firmware", "version", "fwVersion", "sysVersion"}, v) && v.isString()) {
        status_.firmware = v.toString();
    }
    if (find_val({"printStatus", "printState", "state"}, v) && !v.isObject()) {
        const QString ns = normalize_halot_state(v);
        if (!ns.isEmpty()) {
            status_.state = ns;
            if (ns == "TOKEN_ERROR") {
                status_.token_error = true;
                status_.authenticated = false;
                emit token_error_received(
                    "Halot R6 returned TOKEN_ERROR! Enter the exact 1-8 character Password from your printer touchscreen: "
                    "Settings -> Print Settings -> HALOT BOX -> Password (and reconnect).");
            } else if (cmd == "GET_PRINT_STATUS" || cmd == "CMD_STATUS" || cmd == "CMD_TELEMETRY_ACK") {
                status_.token_error = false;
                status_.authenticated = true;
            }
        }
    } else if (!is_cmd_ack && find_val({"status"}, v) && !v.isObject()) {
        const QString ns = normalize_halot_state(v);
        if (!ns.isEmpty()) status_.state = ns;
    }
    if (find_val({"fileName", "filename", "printFile", "curFile"}, v) && v.isString()) {
        status_.active_file = v.toString();
    }
    if (find_val({"curSliceLayer", "curLayer", "currentLayer", "layer"}, v) && json_as_int(v, iv)) {
        status_.current_layer = static_cast<uint32_t>(std::max(0, iv));
    }
    if (find_val({"totalSliceLayer", "sliceLayerCount", "layerCount", "totalLayer", "totalLayers"}, v) && json_as_int(v, iv)) {
        status_.total_layers = static_cast<uint32_t>(std::max(0, iv));
    }
    if (find_val({"progress", "printProgress", "percent"}, v) && json_as_double(v, dv)) {
        status_.progress_percent = dv;
    } else if (status_.total_layers > 0) {
        status_.progress_percent = (100.0 * status_.current_layer) / status_.total_layers;
    }
    if (find_val({"printTime", "printJobTime", "elapsedSec", "elapsedTime"}, v) && json_as_int(v, iv)) {
        status_.elapsed_s = static_cast<uint32_t>(std::max(0, iv));
    }
    if (find_val({"printRemainTime", "remainTime", "printLeftTime", "leftTime", "remainingSec"}, v) && json_as_int(v, iv)) {
        status_.remaining_s = static_cast<uint32_t>(std::max(0, iv));
    }
    if (find_val({"zPos", "zPosition", "curZ", "zHeight", "posZ"}, v) && json_as_double(v, dv)) {
        status_.z_pos_mm = dv;
        status_.has_z_pos = true;
    }
    if (find_val({"layerThickness"}, v) && json_as_double(v, dv) && dv > 0.0) {
        status_.layer_thickness_mm = dv;
        if (!status_.has_z_pos && status_.current_layer > 0) {
            status_.z_pos_mm = status_.current_layer * dv;
            status_.has_z_pos = true;
        }
    }
    if (find_val({"resin"}, v) && v.isString()) {
        status_.resin_name = v.toString();
    }
    if (find_val({"camera"}, v) && json_as_int(v, iv)) {
        status_.camera_state = iv;
    }
    if (find_val({"mode"}, v) && json_as_int(v, iv)) {
        status_.print_mode = iv;
    }
    if (find_val({"bottomExposureNum", "bottomLayers"}, v) && json_as_int(v, iv) && iv > 0) {
        status_.bottom_layers = static_cast<uint32_t>(iv);
        status_.has_print_params = true;
    }
    if (find_val({"ledTemp", "lightTemp", "temp", "temperature", "cpuTemp"}, v) && json_as_double(v, dv)) {
        status_.led_temp_c = dv;
        status_.has_led_temp = true;
    }
    if (find_val({"vatTemp", "resinTemp", "boxTemp", "envTemp"}, v) && json_as_double(v, dv)) {
        status_.vat_temp_c = dv;
        status_.has_vat_temp = true;
    }
    if (find_val({"uvOn", "uvLight", "lightOn"}, v) && json_as_bool(v, bv)) {
        status_.uv_light_on = bv;
        status_.has_uv_status = true;
    }
    if (find_val({"uvPwm", "lightPwm", "pwm"}, v) && json_as_int(v, iv)) {
        status_.uv_pwm = static_cast<uint32_t>(std::clamp(iv, 0, 255));
        status_.has_uv_status = true;
    }
    if (find_val({"fanRpm", "fanSpeed"}, v) && json_as_int(v, iv)) {
        status_.fan_rpm = std::max(0, iv);
        status_.has_fan_rpm = true;
    }
    if (find_val({"wifiRssi", "rssi", "signal"}, v) && json_as_int(v, iv)) {
        status_.wifi_rssi_dbm = iv;
    }
    if (find_val({"storageFreeMb", "freeSpaceMb", "udiskFree"}, v) && json_as_double(v, dv)) {
        status_.storage_free_mb = dv;
        status_.has_storage = true;
    }
    if (find_val({"storageTotalMb", "totalSpaceMb", "udiskTotal"}, v) && json_as_double(v, dv)) {
        status_.storage_total_mb = dv;
        status_.has_storage = true;
    }
    if (find_val({"printExposure", "exposureSec", "exposureTime", "curExposure"}, v) && json_as_double(v, dv)) {
        status_.current_exposure_s = dv;
        status_.has_print_params = true;
    }
    if (find_val({"initExposure", "bottomExposureSec", "bottomExposureTime"}, v) && json_as_double(v, dv)) {
        status_.bottom_exposure_s = dv;
        status_.has_print_params = true;
    }
    if (find_val({"delayLight", "lightOffSec", "lightOffTime"}, v) && json_as_double(v, dv)) {
        status_.light_off_s = dv;
        status_.has_print_params = true;
    }
    if (find_val({"printHeight", "liftHeightMm", "liftHeight", "riseHeight"}, v) && json_as_double(v, dv)) {
        status_.lift_height_mm = dv;
        status_.has_print_params = true;
    }
    if (find_val({"liftSpeedMmM", "liftSpeed", "motorSpeed"}, v) && json_as_double(v, dv)) {
        status_.lift_speed_mm_m = dv;
        status_.has_print_params = true;
    } else if (find_val({"eleSpeed"}, v) && json_as_double(v, dv)) {
        // Halot Box eleSpeed is in mm/s -> convert to mm/min for UI consistency
        status_.lift_speed_mm_m = (dv <= 15.0) ? (dv * 60.0) : dv;
        status_.has_print_params = true;
    }
    if (find_val({"echoClientTimeMs"}, v) && json_as_double(v, dv)) {
        const qint64 echoed = static_cast<qint64>(dv);
        const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
        if (echoed > 0 && now_ms >= echoed) {
            status_.rtt_ms = static_cast<double>(now_ms - echoed);
        }
    }

    // Always record a live telemetry sample and emit status_updated so graph & UI ALWAYS update!
    status_.connected = is_connected();
    TelemetrySample smp;
    smp.timestamp_ms     = QDateTime::currentMSecsSinceEpoch();
    smp.led_temp_c       = status_.led_temp_c;
    smp.vat_temp_c       = status_.vat_temp_c;
    smp.z_pos_mm         = status_.z_pos_mm;
    smp.progress_percent = status_.progress_percent;
    smp.rtt_ms           = std::max(0.0, status_.rtt_ms);
    smp.wifi_rssi_dbm    = status_.wifi_rssi_dbm;
    smp.has_led_temp     = status_.has_led_temp;
    smp.has_z_pos        = status_.has_z_pos;
    telemetry_history_.append(smp);
    if (telemetry_history_.size() > 60) {
        telemetry_history_.removeFirst();
    }
    emit telemetry_sample_recorded(smp);
    emit status_updated(status_);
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

    // WebSocket binary upload
    uploading_ = true;
    upload_bytes_ = bytes;
    upload_offset_ = 0;
    upload_stream_start_offset_ = 0;
    upload_stream_started_ = false;
    upload_printer_compress_ = false;
    upload_codec_locked_ = false;
    upload_waiting_chunk_ack_ = false;
    upload_codec_idx_ = 0;
    upload_native_mode_ = (dialect_ != HalotProtocolDialect::ExtendedSync);

    if (upload_native_mode_) {
        // Native Creality Halot Box file transfer handshake:
        //   1. Send START_FILE with filename, 32-char lowercase MD5 key, offset "0", size, compress:false, and token
        //   2. Receive START_FILE ACK (including printer's "compress": true/false preference)
        //   3. Probe chunk #0 (64 KB) using auto-negotiated codec (Qt qCompress / Raw zlib / Gzip / Raw)
        //      guided by printer's START_DATA "received" reply, then stream 128 KB ACK-paced chunks!
        //   4. Receive CHECK_DATA (checkstate=0) verification!
        upload_transfer_key_ = upload_md5_;
        upload_waiting_ack_ = true;

        const QString tok = current_auth_token();
        QJsonObject start_cmd;
        start_cmd["cmd"]      = "START_FILE";
        start_cmd["filename"] = upload_filename_;
        start_cmd["key"]      = upload_transfer_key_;
        start_cmd["offset"]   = "0";
        start_cmd["size"]     = QString::number(upload_bytes_.size());
        start_cmd["compress"] = false;
        if (!tok.isEmpty()) start_cmd["token"] = tok;
        send_cmd_json(start_cmd);

        emit upload_progress(0, static_cast<quint64>(upload_bytes_.size()),
                             "Handshaking START_FILE with Halot R6 for " + upload_filename_ + "...");
        ws_upload_ack_timer_->start(400);
    } else {
        upload_waiting_ack_ = false;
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
    }
    return true;
}

void HalotWifiClient::on_upload_ack_timeout() {
    if (uploading_ && upload_native_mode_ && upload_waiting_ack_ && is_connected()) {
        emit protocol_log("INFO", "No START_FILE ACK within 400 ms — starting chunked binary transfer...");
        begin_native_binary_transfer();
    }
}

void HalotWifiClient::begin_native_binary_transfer() {
    if (!uploading_ || !is_connected() || upload_stream_started_) return;
    upload_waiting_ack_ = false;
    upload_stream_started_ = true;
    upload_codec_locked_ = false;
    upload_codec_idx_ = 0;

    upload_codec_queue_.clear();
    if (upload_printer_compress_) {
        upload_codec_queue_ = {
            NativeUploadCodec::QtQCompress,
            NativeUploadCodec::RawZlib,
            NativeUploadCodec::Gzip,
            NativeUploadCodec::RawUncompressed
        };
    } else {
        upload_codec_queue_ = {
            NativeUploadCodec::RawUncompressed,
            NativeUploadCodec::QtQCompress,
            NativeUploadCodec::RawZlib,
            NativeUploadCodec::Gzip
        };
    }
    emit protocol_log("INFO", QString("START_FILE accepted (compress=%1, offset=%2, size=%3) — starting chunked transfer...")
                                  .arg(upload_printer_compress_ ? "true" : "false")
                                  .arg(upload_offset_)
                                  .arg(upload_bytes_.size()));
    send_next_native_chunk();
}

void HalotWifiClient::send_next_native_chunk() {
    if (!uploading_ || !is_connected() || !upload_native_mode_) return;
    const quint64 total = static_cast<quint64>(upload_bytes_.size());
    if (upload_offset_ >= total) {
        emit upload_progress(total, total, "Sent 100% — waiting for Halot R6 CHECK_DATA verification...");
        ws_upload_verify_timer_->start(20000);
        return;
    }

    const int max_chunk = upload_codec_locked_ ? kNativeStreamChunkBytes : kNativeProbeChunkBytes;
    const quint64 remain = total - upload_offset_;
    const int raw_len = static_cast<int>(std::min<quint64>(remain, static_cast<quint64>(max_chunk)));
    const QByteArray raw_chunk = upload_bytes_.mid(static_cast<int>(upload_offset_), raw_len);

    const NativeUploadCodec codec = upload_codec_queue_[upload_codec_idx_];
    QByteArray payload;
    const char* cname = "Raw";
    switch (codec) {
    case NativeUploadCodec::RawUncompressed:
        payload = raw_chunk;
        cname = "Raw Uncompressed";
        break;
    case NativeUploadCodec::QtQCompress:
        payload = qCompress(raw_chunk, 1);
        cname = "Qt qCompress";
        break;
    case NativeUploadCodec::RawZlib: {
        const QByteArray qc = qCompress(raw_chunk, 1);
        payload = (qc.size() > 4) ? qc.mid(4) : qc;
        cname = "Raw zlib (RFC 1950)";
        break;
    }
    case NativeUploadCodec::Gzip:
        payload = gzip_compress_bytes(raw_chunk);
        cname = "Gzip (RFC 1952)";
        break;
    }

    upload_inflight_raw_len_ = static_cast<quint64>(raw_len);
    upload_waiting_chunk_ack_ = true;
    ws_->send_binary(payload);

    if (!upload_codec_locked_) {
        emit protocol_log("TX", QString("<Probe chunk @%1: %2 raw B -> %3 wire B via %4>")
                                    .arg(upload_offset_).arg(raw_len).arg(payload.size()).arg(cname));
    }
    ws_upload_verify_timer_->start(15000);
}

void HalotWifiClient::on_upload_verify_timeout() {
    if (!uploading_) return;
    uploading_ = false;
    upload_waiting_ack_ = false;
    upload_stream_started_ = false;
    ws_upload_timer_->stop();
    upload_bytes_.clear();
    emit upload_finished(false, "Timed out waiting for Halot R6 CHECK_DATA confirmation (check WiFi JSON Log).");
}

void HalotWifiClient::pump_ws_upload_chunk() {
    if (!uploading_ || !is_connected()) {
        ws_upload_timer_->stop();
        return;
    }
    // Backpressure for 2.4 GHz embedded WiFi so we never flood socket RAM or drop frames
    if (ws_->bytes_to_write() > kWsMaxBufferedBytes) {
        return;
    }

    const quint64 total = static_cast<quint64>(upload_bytes_.size());
    if (upload_offset_ < total) {
        const quint64 remain = total - upload_offset_;
        const int chunk_len = static_cast<int>(std::min<quint64>(remain, kWsChunkBytes));
        if (upload_native_mode_) {
            const quint64 frame_pos = upload_offset_ - upload_stream_start_offset_;
            ws_->write_binary_stream_chunk(upload_bytes_.constData() + static_cast<qint64>(upload_offset_),
                                           chunk_len, frame_pos, upload_frame_mask_);
        } else {
            ws_->send_binary(upload_bytes_.mid(static_cast<int>(upload_offset_), chunk_len));
        }
        upload_offset_ += static_cast<quint64>(chunk_len);
        emit upload_progress(upload_offset_, total,
                             QString("Uploading %1 (%2%)...")
                                 .arg(upload_filename_)
                                 .arg(static_cast<int>((upload_offset_ * 100) / std::max<quint64>(1, total))));
    } else {
        ws_upload_timer_->stop();
        if (upload_native_mode_) {
            emit upload_progress(total, total, "Sent 100% — waiting for Halot R6 CHECK_DATA verification...");
            ws_upload_verify_timer_->start(20000);
        } else {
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
    ws_upload_ack_timer_->stop();
    ws_upload_verify_timer_->stop();
    if (http_upload_sock_) {
        http_upload_sock_->abort();
        http_upload_sock_->deleteLater();
        http_upload_sock_ = nullptr;
    }
    if (uploading_) {
        uploading_ = false;
        upload_waiting_ack_ = false;
        upload_stream_started_ = false;
        upload_waiting_chunk_ack_ = false;
        upload_bytes_.clear();
        if (is_connected() && !upload_native_mode_) {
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
    sim_status_.lift_speed_mm_m = 120.0;
    sim_status_.bottom_layers = 4;
    sim_status_.layer_thickness_mm = 0.05;
    sim_status_.resin_name = "Standard Grey";
    sim_files_.append({"calibration_matrix.cxdlpv4", "/mnt/UDISK/calibration_matrix.cxdlpv4", 184320, 40});
}

HalotR6SimulatorServer::~HalotR6SimulatorServer() {
    stop();
}

bool HalotR6SimulatorServer::start(quint16 port, const QString& required_password,
                                   SimCompressMode compress_mode) {
    stop();
    required_password_ = required_password;
    sim_compress_mode_ = compress_mode;
    last_completed_upload_.clear();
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
    QString native_state = "PRINT_GENERAL";
    if (sim_status_.state == "Printing")      native_state = "PRINT_PROCESSING";
    else if (sim_status_.state == "Paused")   native_state = "PRINT_PAUSE";
    else if (sim_status_.state == "Finished") native_state = "PRINT_COMPLETE";
    else if (sim_status_.state == "VatClean" || sim_status_.state == "UvTest") native_state = sim_status_.state;

    QJsonObject d;
    d["machineName"] = sim_status_.machine_name;
    d["firmware"] = sim_status_.firmware;
    d["printStatus"] = native_state;
    d["fileName"] = sim_status_.active_file;
    d["filename"] = sim_status_.active_file;
    d["curSliceLayer"] = static_cast<int>(sim_status_.current_layer);
    d["totalSliceLayer"] = static_cast<int>(sim_status_.total_layers);
    d["sliceLayerCount"] = static_cast<int>(sim_status_.total_layers);
    d["progress"] = sim_status_.progress_percent;
    d["printTime"] = static_cast<int>(sim_status_.elapsed_s);
    d["remainTime"] = static_cast<int>(sim_status_.remaining_s);
    d["printRemainTime"] = static_cast<int>(sim_status_.remaining_s);
    d["zPos"] = sim_status_.z_pos_mm;
    d["layerThickness"] = sim_status_.layer_thickness_mm;
    d["resin"] = sim_status_.resin_name;
    d["ledTemp"] = sim_status_.led_temp_c;
    d["vatTemp"] = sim_status_.vat_temp_c;
    d["uvOn"] = sim_status_.uv_light_on;
    d["uvPwm"] = static_cast<int>(sim_status_.uv_pwm);
    d["fanRpm"] = sim_status_.fan_rpm;
    d["wifiRssi"] = sim_status_.wifi_rssi_dbm;
    d["storageFreeMb"] = sim_status_.storage_free_mb;
    d["storageTotalMb"] = sim_status_.storage_total_mb;
    d["exposureSec"] = sim_status_.current_exposure_s;
    d["printExposure"] = sim_status_.current_exposure_s;
    d["bottomExposureSec"] = sim_status_.bottom_exposure_s;
    d["initExposure"] = sim_status_.bottom_exposure_s;
    d["lightOffSec"] = sim_status_.light_off_s;
    d["delayLight"] = sim_status_.light_off_s;
    d["liftHeightMm"] = sim_status_.lift_height_mm;
    d["printHeight"] = sim_status_.lift_height_mm;
    d["liftSpeedMmM"] = sim_status_.lift_speed_mm_m;
    d["eleSpeed"] = std::max(1.0, std::round(sim_status_.lift_speed_mm_m / 60.0));
    d["bottomExposureNum"] = static_cast<int>(sim_status_.bottom_layers);
    if (echo_seq > 0) d["echoSeq"] = static_cast<double>(echo_seq);
    if (echo_client_ts > 0) d["echoClientTimeMs"] = static_cast<double>(echo_client_ts);
    QJsonObject root;
    root["cmd"] = (echo_seq > 0) ? "CMD_TELEMETRY_ACK" : "GET_PRINT_STATUS";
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
        if (c->is_ws && c->authed) send_ws_text(c->sock, txt);
    }
}

void HalotR6SimulatorServer::handle_ws_text(ClientConn* c, const QString& text) {
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isObject()) return;
    const QJsonObject root = doc.object();
    const QString cmd = root.value("cmd").toString();
    const QJsonObject data = root.value("data").toObject();

    // Validate Creality Halot Box DES token when simulator has a required password
    auto check_token = [&](const QString& provided_tok) -> bool {
        if (required_password_.isEmpty()) {
            c->authed = true;
            return true;
        }
        const QString exp_des = compute_halot_des_token(required_password_);
        if (!provided_tok.isEmpty() && provided_tok == exp_des) {
            c->authed = true;
            return true;
        }
        c->authed = false;
        QJsonObject err;
        err["cmd"] = cmd.isEmpty() ? "GET_PRINT_STATUS" : cmd;
        err["printStatus"] = "TOKEN_ERROR";
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(err).toJson(QJsonDocument::Compact)));
        return false;
    };

    if (cmd == "VERSION_CHECK") {
        QJsonObject r;
        r["cmd"] = "VERSION_CHECK";
        r["version"] = sim_status_.firmware;
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact)));
        return;
    }

    if (cmd == "CMD_AUTH") {
        const QString pw = root.value("password").toString();
        const QString tk = root.value("token").toString();
        const QString exp_des = compute_halot_des_token(required_password_);
        const QString exp_md5 = QString::fromLatin1(
            QCryptographicHash::hash(required_password_.toUtf8(), QCryptographicHash::Md5).toHex());
        c->authed = required_password_.isEmpty() || pw == required_password_ || tk == exp_des || tk == exp_md5;
        QJsonObject r;
        r["cmd"] = "CMD_AUTH_RESP";
        r["authOk"] = c->authed;
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact)));
        return;
    }

    if (cmd == "CMD_GET_STATUS" || cmd == "GET_PRINT_STATUS") {
        if (!check_token(root.value("token").toString())) return;
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(build_status_json()).toJson(QJsonDocument::Compact)));
    } else if (cmd == "CMD_TELEMETRY_SYNC") {
        if (!required_password_.isEmpty() && !c->authed && !check_token(root.value("token").toString())) return;
        const uint64_t seq = static_cast<uint64_t>(data.value("seq").toDouble(1.0));
        const qint64 cts   = static_cast<qint64>(data.value("clientTimeMs").toDouble(0.0));
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(build_status_json(seq, cts)).toJson(QJsonDocument::Compact)));
    } else if (cmd == "PRINT_PARA_SET") {
        if (!check_token(root.value("token").toString())) return;
        double dv = 0.0;
        int iv = 0;
        if (json_as_double(root.value("printExposure"), dv)) sim_status_.current_exposure_s = std::clamp(dv, 0.3, 30.0);
        if (json_as_double(root.value("initExposure"), dv))  sim_status_.bottom_exposure_s  = std::clamp(dv, 1.0, 120.0);
        if (json_as_double(root.value("delayLight"), dv))    sim_status_.light_off_s        = std::clamp(dv, 0.0, 20.0);
        if (json_as_double(root.value("printHeight"), dv))   sim_status_.lift_height_mm     = std::clamp(dv, 2.0, 20.0);
        if (json_as_double(root.value("eleSpeed"), dv))      sim_status_.lift_speed_mm_m    = std::clamp(dv * 60.0, 20.0, 600.0);
        if (json_as_int(root.value("bottomExposureNum"), iv)) sim_status_.bottom_layers     = static_cast<uint32_t>(std::clamp(iv, 1, 20));
        broadcast_status();
    } else if (cmd == "CMD_SET_PRINT_PARAMS") {
        if (!required_password_.isEmpty() && !c->authed && !check_token(root.value("token").toString())) return;
        if (data.contains("exposureSec"))       sim_status_.current_exposure_s = std::clamp(data.value("exposureSec").toDouble(), 0.3, 30.0);
        if (data.contains("bottomExposureSec")) sim_status_.bottom_exposure_s  = std::clamp(data.value("bottomExposureSec").toDouble(), 5.0, 120.0);
        if (data.contains("lightOffSec"))       sim_status_.light_off_s        = std::clamp(data.value("lightOffSec").toDouble(), 0.5, 20.0);
        if (data.contains("liftHeightMm"))      sim_status_.lift_height_mm     = std::clamp(data.value("liftHeightMm").toDouble(), 2.0, 20.0);
        if (data.contains("liftSpeedMmM"))      sim_status_.lift_speed_mm_m    = std::clamp(data.value("liftSpeedMmM").toDouble(), 20.0, 600.0);
        if (data.contains("bottomLayers"))      sim_status_.bottom_layers      = static_cast<uint32_t>(std::clamp(data.value("bottomLayers").toInt(4), 1, 20));
        if (data.contains("uvPwm"))             sim_status_.uv_pwm             = static_cast<uint32_t>(std::clamp(data.value("uvPwm").toInt(255), 0, 255));
        broadcast_status();
    } else if (cmd == "CMD_GET_FILE_LIST" || cmd == "GET_PRINT_FILE_LIST") {
        if (!required_password_.isEmpty() && !c->authed && !check_token(root.value("token").toString())) return;
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(build_file_list_json()).toJson(QJsonDocument::Compact)));
    } else if (cmd == "START_PRINT" || cmd == "CMD_PRINT_START") {
        if (cmd == "START_PRINT" && !check_token(root.value("token").toString())) return;
        const QString fn = (cmd == "START_PRINT")
            ? QFileInfo(root.value("filename").toString()).fileName()
            : data.value("fileName").toString(QFileInfo(data.value("file").toString()).fileName());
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
        if (cmd == "START_PRINT") {
            QJsonObject ack;
            ack["cmd"] = "START_PRINT";
            ack["status"] = "OK";
            ack["filename"] = fn;
            send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(ack).toJson(QJsonDocument::Compact)));
        }
        broadcast_status();
    } else if (cmd == "PRINT_PAUSE") {
        if (!check_token(root.value("token").toString())) return;
        if (sim_status_.state == "Printing") {
            sim_status_.state = "Paused";
            sim_status_.uv_light_on = false;
            broadcast_status();
        } else if (sim_status_.state == "Paused") {
            sim_status_.state = "Printing";
            broadcast_status();
        }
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
    } else if (cmd == "PRINT_STOP" || cmd == "CMD_PRINT_STOP") {
        if (cmd == "PRINT_STOP" && !check_token(root.value("token").toString())) return;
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
    } else if (cmd == "START_FILE") {
        // In native Halot Box protocol, "key" is a lowercase hex transfer ID / MD5
        const QString xfer_key = root.value("key").toString();
        if (root.contains("token") && !check_token(root.value("token").toString())) return;
        rx_uploading_ = true;
        rx_upload_native_ = true;
        rx_upload_name_ = root.value("filename").toString("upload.cxdlpv4");
        rx_upload_key_  = xfer_key;
        double sz = 0.0;
        json_as_double(root.value("size"), sz);
        rx_upload_expected_ = static_cast<quint64>(std::max(0.0, sz));
        rx_upload_buf_.clear();
        rx_upload_buf_.reserve(static_cast<int>(rx_upload_expected_));

        QJsonObject ack;
        ack["cmd"]       = "START_FILE";
        ack["filename"]  = rx_upload_name_;
        ack["key"]       = rx_upload_key_;
        ack["offset"]    = "0";
        ack["size"]      = QString::number(rx_upload_expected_);
        ack["compress"]  = (sim_compress_mode_ != SimCompressMode::None);
        ack["errorcode"] = 0;
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(ack).toJson(QJsonDocument::Compact)));
    } else if (cmd == "CMD_UPLOAD_START") {
        rx_uploading_ = true;
        rx_upload_native_ = false;
        rx_upload_name_ = data.value("filename").toString("upload.cxdlpv4");
        rx_upload_expected_ = static_cast<quint64>(data.value("size").toDouble(0));
        rx_upload_buf_.clear();
        rx_upload_buf_.reserve(static_cast<int>(rx_upload_expected_));
    } else if (cmd == "CMD_UPLOAD_END") {
        rx_uploading_ = false;
        rx_upload_native_ = false;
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
        rx_upload_native_ = false;
        rx_upload_buf_.clear();
    }
}

void HalotR6SimulatorServer::handle_ws_binary(ClientConn* c, const QByteArray& bin) {
    if (!rx_uploading_) return;
    if (rx_upload_native_ && rx_upload_expected_ > 0) {
        QByteArray decoded;
        switch (sim_compress_mode_) {
        case SimCompressMode::None:
            decoded = bin;
            break;
        case SimCompressMode::QtQCompress:
            decoded = qUncompress(bin);
            break;
        case SimCompressMode::RawZlib:
            decoded = raw_zlib_uncompress(bin, static_cast<uint32_t>(std::min<quint64>(rx_upload_expected_, 512u * 1024u)));
            break;
        case SimCompressMode::Gzip:
            // Validate RFC 1952 gzip header (0x1F 0x8B) & trailer size for simulator test
            if (bin.size() >= 18 && static_cast<quint8>(bin[0]) == 0x1Fu && static_cast<quint8>(bin[1]) == 0x8Bu) {
                const uint32_t isize =
                    static_cast<uint32_t>(static_cast<quint8>(bin[bin.size() - 4])) |
                    (static_cast<uint32_t>(static_cast<quint8>(bin[bin.size() - 3])) << 8) |
                    (static_cast<uint32_t>(static_cast<quint8>(bin[bin.size() - 2])) << 16) |
                    (static_cast<uint32_t>(static_cast<quint8>(bin[bin.size() - 1])) << 24);
                decoded = QByteArray(static_cast<int>(isize), '\0');
            }
            break;
        }

        if (!decoded.isEmpty()) {
            rx_upload_buf_.append(decoded);
        }

        QJsonObject prog;
        prog["cmd"] = "START_DATA";
        prog["key"] = rx_upload_key_;
        prog["received"] = QString::number(rx_upload_buf_.size());
        prog["size"] = QString::number(rx_upload_expected_);
        prog["errorcode"] = 0;
        send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(prog).toJson(QJsonDocument::Compact)));

        if (static_cast<quint64>(rx_upload_buf_.size()) >= rx_upload_expected_) {
            rx_uploading_ = false;
            rx_upload_native_ = false;
            last_completed_upload_ = rx_upload_buf_;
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
            QJsonObject done;
            done["cmd"] = "CHECK_DATA";
            done["key"] = rx_upload_key_;
            done["checkstate"] = 1; // Real Halot R6 firmware returns 1 for verified OK!
            send_ws_text(c->sock, QString::fromUtf8(QJsonDocument(done).toJson(QJsonDocument::Compact)));
            rx_upload_buf_.clear();
        }
    } else {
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
