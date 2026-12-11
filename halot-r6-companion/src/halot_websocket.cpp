#include "halot_websocket.hpp"

#include <QCryptographicHash>
#include <QRandomGenerator>

namespace halot {

namespace {
constexpr const char* kWsMagicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
}

HalotWebSocket::HalotWebSocket(QObject* parent)
    : QObject(parent)
{
    socket_ = new QTcpSocket(this);
    handshake_timer_ = new QTimer(this);
    handshake_timer_->setSingleShot(true);

    connect(socket_, &QTcpSocket::connected, this, &HalotWebSocket::on_tcp_connected);
    connect(socket_, &QTcpSocket::disconnected, this, &HalotWebSocket::on_tcp_disconnected);
    connect(socket_, &QTcpSocket::readyRead, this, &HalotWebSocket::on_tcp_ready_read);
    connect(socket_, &QTcpSocket::errorOccurred, this, &HalotWebSocket::on_tcp_error);
    connect(handshake_timer_, &QTimer::timeout, this, &HalotWebSocket::on_handshake_timeout);
}

HalotWebSocket::~HalotWebSocket() {
    if (socket_->state() != QAbstractSocket::UnconnectedState) {
        socket_->abort();
    }
}

void HalotWebSocket::open(const QString& host, quint16 port, const QString& path) {
    if (socket_->state() != QAbstractSocket::UnconnectedState) {
        socket_->abort();
    }
    host_ = host;
    port_ = port;
    path_ = path.startsWith('/') ? path : ("/" + path);
    rx_buf_.clear();
    frag_buf_.clear();
    frag_opcode_ = 0;
    state_ = State::Connecting;

    handshake_timer_->start(6000);
    socket_->connectToHost(host_, port_);
}

void HalotWebSocket::close() {
    handshake_timer_->stop();
    if (state_ == State::Connected && socket_->state() == QAbstractSocket::ConnectedState) {
        write_client_frame(0x08, QByteArray());
        socket_->flush();
        socket_->disconnectFromHost();
    } else if (socket_->state() != QAbstractSocket::UnconnectedState) {
        socket_->abort();
    }
    state_ = State::Disconnected;
}

qint64 HalotWebSocket::send_text(const QString& text) {
    if (state_ != State::Connected) return -1;
    return write_client_frame(0x01, text.toUtf8());
}

qint64 HalotWebSocket::send_binary(const QByteArray& data) {
    if (state_ != State::Connected) return -1;
    return write_client_frame(0x02, data);
}

void HalotWebSocket::send_ping(const QByteArray& payload) {
    if (state_ != State::Connected) return;
    write_client_frame(0x09, payload.left(125));
}

qint64 HalotWebSocket::bytes_to_write() const {
    return socket_ ? socket_->bytesToWrite() : 0;
}

bool HalotWebSocket::begin_binary_stream(quint64 total_size, quint8 out_mask[4]) {
    if (state_ != State::Connected || !socket_) return false;

    QByteArray hdr;
    hdr.reserve(14);
    hdr.append(static_cast<char>(0x82u)); // FIN=1, opcode=0x02 (Binary)
    if (total_size < 126) {
        hdr.append(static_cast<char>(0x80u | static_cast<quint8>(total_size)));
    } else if (total_size <= 0xFFFFu) {
        hdr.append(static_cast<char>(0x80u | 126u));
        hdr.append(static_cast<char>((total_size >> 8) & 0xFFu));
        hdr.append(static_cast<char>(total_size & 0xFFu));
    } else {
        hdr.append(static_cast<char>(0x80u | 127u));
        for (int shift = 56; shift >= 0; shift -= 8) {
            hdr.append(static_cast<char>((total_size >> shift) & 0xFFu));
        }
    }

    const quint32 r = QRandomGenerator::global()->generate();
    out_mask[0] = static_cast<quint8>((r >> 24) & 0xFFu);
    out_mask[1] = static_cast<quint8>((r >> 16) & 0xFFu);
    out_mask[2] = static_cast<quint8>((r >> 8) & 0xFFu);
    out_mask[3] = static_cast<quint8>(r & 0xFFu);
    for (int k = 0; k < 4; ++k) hdr.append(static_cast<char>(out_mask[k]));

    const qint64 w = socket_->write(hdr);
    socket_->flush();
    return w == hdr.size();
}

qint64 HalotWebSocket::write_binary_stream_chunk(const char* data, qint64 len,
                                                 quint64 stream_offset, const quint8 mask[4]) {
    if (state_ != State::Connected || !socket_ || len <= 0) return -1;
    QByteArray masked(static_cast<int>(len), Qt::Uninitialized);
    for (qint64 i = 0; i < len; ++i) {
        masked[static_cast<int>(i)] = static_cast<char>(
            static_cast<quint8>(data[i]) ^ mask[(stream_offset + static_cast<quint64>(i)) & 3u]);
    }
    const qint64 written = socket_->write(masked);
    socket_->flush();
    return written;
}

void HalotWebSocket::on_tcp_connected() {
    state_ = State::Handshaking;

    QByteArray nonce(16, 0);
    for (int i = 0; i < 16; ++i) {
        nonce[i] = static_cast<char>(QRandomGenerator::global()->bounded(256));
    }
    const QByteArray ws_key = nonce.toBase64();
    expected_accept_ = QCryptographicHash::hash(ws_key + kWsMagicGuid, QCryptographicHash::Sha1).toBase64();

    QByteArray req;
    req += "GET " + path_.toUtf8() + " HTTP/1.1\r\n";
    req += "Host: " + host_.toUtf8() + ":" + QByteArray::number(port_) + "\r\n";
    req += "Upgrade: websocket\r\n";
    req += "Connection: Upgrade\r\n";
    req += "Sec-WebSocket-Key: " + ws_key + "\r\n";
    req += "Sec-WebSocket-Version: 13\r\n";
    req += "User-Agent: STL-CLO-HalotR6-Companion/0.4-r1\r\n\r\n";
    socket_->write(req);
    socket_->flush();
}

void HalotWebSocket::on_tcp_disconnected() {
    handshake_timer_->stop();
    const bool was_connected = (state_ == State::Connected);
    state_ = State::Disconnected;
    if (was_connected) {
        emit disconnected();
    }
}

void HalotWebSocket::on_tcp_error(QAbstractSocket::SocketError) {
    handshake_timer_->stop();
    state_ = State::Disconnected;
    emit error_occurred(socket_->errorString());
}

void HalotWebSocket::on_handshake_timeout() {
    if (state_ != State::Connected) {
        socket_->abort();
        state_ = State::Disconnected;
        emit error_occurred(QString("Connection timed out to %1:%2").arg(host_).arg(port_));
    }
}

void HalotWebSocket::on_tcp_ready_read() {
    rx_buf_.append(socket_->readAll());
    if (state_ == State::Handshaking) {
        process_handshake();
    }
    if (state_ == State::Connected) {
        process_frames();
    }
}

void HalotWebSocket::process_handshake() {
    const int hdr_end = rx_buf_.indexOf("\r\n\r\n");
    if (hdr_end < 0) {
        if (rx_buf_.size() > 8192) {
            socket_->abort();
            state_ = State::Disconnected;
            emit error_occurred("Invalid HTTP handshake response (header too large).");
        }
        return;
    }

    const QByteArray hdr = rx_buf_.left(hdr_end);
    rx_buf_.remove(0, hdr_end + 4);

    const QList<QByteArray> lines = hdr.split('\n');
    if (lines.isEmpty() || !lines[0].contains(" 101")) {
        socket_->abort();
        state_ = State::Disconnected;
        emit error_occurred("WebSocket upgrade rejected: " + QString::fromUtf8(lines.value(0).trimmed()));
        return;
    }

    bool accept_ok = false;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        const int colon = line.indexOf(':');
        if (colon > 0) {
            const QByteArray k = line.left(colon).trimmed().toLower();
            const QByteArray v = line.mid(colon + 1).trimmed();
            if (k == "sec-websocket-accept" && v == expected_accept_) {
                accept_ok = true;
            }
        }
    }

    if (!accept_ok) {
        socket_->abort();
        state_ = State::Disconnected;
        emit error_occurred("WebSocket Sec-WebSocket-Accept verification failed.");
        return;
    }

    handshake_timer_->stop();
    state_ = State::Connected;
    emit connected();
}

void HalotWebSocket::process_frames() {
    while (rx_buf_.size() >= 2) {
        const quint8 b0 = static_cast<quint8>(rx_buf_[0]);
        const quint8 b1 = static_cast<quint8>(rx_buf_[1]);
        const bool fin = (b0 & 0x80u) != 0;
        const quint8 opcode = b0 & 0x0Fu;
        const bool masked = (b1 & 0x80u) != 0;
        quint64 len = b1 & 0x7Fu;
        int off = 2;

        if (len == 126) {
            if (rx_buf_.size() < off + 2) return;
            len = (static_cast<quint64>(static_cast<quint8>(rx_buf_[off])) << 8) |
                  static_cast<quint64>(static_cast<quint8>(rx_buf_[off + 1]));
            off += 2;
        } else if (len == 127) {
            if (rx_buf_.size() < off + 8) return;
            len = 0;
            for (int k = 0; k < 8; ++k) {
                len = (len << 8) | static_cast<quint64>(static_cast<quint8>(rx_buf_[off + k]));
            }
            off += 8;
        }

        if (len > 32ull * 1024ull * 1024ull) {
            socket_->abort();
            state_ = State::Disconnected;
            emit error_occurred("Received oversized WebSocket frame (>32 MiB).");
            return;
        }

        const int mask_len = masked ? 4 : 0;
        const qint64 total_len = static_cast<qint64>(off + mask_len) + static_cast<qint64>(len);
        if (rx_buf_.size() < total_len) return;

        quint8 mask[4] = {0, 0, 0, 0};
        if (masked) {
            for (int k = 0; k < 4; ++k) mask[k] = static_cast<quint8>(rx_buf_[off + k]);
            off += 4;
        }

        QByteArray payload = rx_buf_.mid(off, static_cast<int>(len));
        rx_buf_.remove(0, static_cast<int>(total_len));
        if (masked) {
            for (int i = 0; i < payload.size(); ++i) {
                payload[i] = static_cast<char>(static_cast<quint8>(payload[i]) ^ mask[i & 3]);
            }
        }

        // Control frames (Close, Ping, Pong)
        if (opcode == 0x08) {
            write_client_frame(0x08, QByteArray());
            socket_->disconnectFromHost();
            return;
        }
        if (opcode == 0x09) {
            write_client_frame(0x0A, payload.left(125)); // RFC 6455 Pong reply
            continue;
        }
        if (opcode == 0x0A) {
            emit pong_received(payload);
            continue;
        }

        // Data frames (Text = 0x01, Binary = 0x02, Continuation = 0x00)
        if (opcode == 0x01 || opcode == 0x02) {
            if (fin) {
                if (opcode == 0x01) emit text_message_received(QString::fromUtf8(payload));
                else                emit binary_message_received(payload);
            } else {
                frag_opcode_ = opcode;
                frag_buf_ = payload;
            }
        } else if (opcode == 0x00 && frag_opcode_ != 0) {
            frag_buf_.append(payload);
            if (fin) {
                if (frag_opcode_ == 0x01) emit text_message_received(QString::fromUtf8(frag_buf_));
                else                      emit binary_message_received(frag_buf_);
                frag_buf_.clear();
                frag_opcode_ = 0;
            }
        }
    }
}

qint64 HalotWebSocket::write_client_frame(quint8 opcode, const QByteArray& payload) {
    QByteArray frame;
    const quint64 len = static_cast<quint64>(payload.size());
    frame.reserve(static_cast<int>(len) + 14);

    frame.append(static_cast<char>(0x80u | (opcode & 0x0Fu))); // FIN + opcode
    if (len < 126) {
        frame.append(static_cast<char>(0x80u | static_cast<quint8>(len))); // MASK=1
    } else if (len <= 0xFFFFu) {
        frame.append(static_cast<char>(0x80u | 126u));
        frame.append(static_cast<char>((len >> 8) & 0xFFu));
        frame.append(static_cast<char>(len & 0xFFu));
    } else {
        frame.append(static_cast<char>(0x80u | 127u));
        for (int shift = 56; shift >= 0; shift -= 8) {
            frame.append(static_cast<char>((len >> shift) & 0xFFu));
        }
    }

    const quint32 r = QRandomGenerator::global()->generate();
    const quint8 mask[4] = {
        static_cast<quint8>((r >> 24) & 0xFFu),
        static_cast<quint8>((r >> 16) & 0xFFu),
        static_cast<quint8>((r >> 8) & 0xFFu),
        static_cast<quint8>(r & 0xFFu)
    };
    for (int k = 0; k < 4; ++k) frame.append(static_cast<char>(mask[k]));

    const int base = frame.size();
    frame.resize(base + payload.size());
    for (int i = 0; i < payload.size(); ++i) {
        frame[base + i] = static_cast<char>(static_cast<quint8>(payload[i]) ^ mask[i & 3]);
    }

    const qint64 written = socket_->write(frame);
    socket_->flush();
    return written;
}

} // namespace halot
