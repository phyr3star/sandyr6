#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTcpSocket>
#include <QTimer>

namespace halot {

// Lightweight, zero-extra-dependency RFC 6455 WebSocket Client over Qt6::Network QTcpSocket.
// Strictly plain ws:// for local offline LAN printer communication (e.g. Creality Halot R6 :18188).
class HalotWebSocket : public QObject {
    Q_OBJECT

public:
    enum class State {
        Disconnected,
        Connecting,
        Handshaking,
        Connected
    };

    explicit HalotWebSocket(QObject* parent = nullptr);
    ~HalotWebSocket() override;

    void open(const QString& host, quint16 port, const QString& path = "/");
    void close();

    bool is_connected() const { return state_ == State::Connected; }
    State state() const { return state_; }
    QString host() const { return host_; }
    quint16 port() const { return port_; }

    qint64 send_text(const QString& text);
    qint64 send_binary(const QByteArray& data);
    void send_ping(const QByteArray& payload = {});

    // Single-message RFC 6455 binary frame streaming (matches .NET ClientWebSocket.Send(byte[]) on the wire
    // with zero extra file-size RAM copy and TCP backpressure via bytes_to_write()).
    qint64 bytes_to_write() const;
    bool begin_binary_stream(quint64 total_size, quint8 out_mask[4]);
    qint64 write_binary_stream_chunk(const char* data, qint64 len, quint64 stream_offset, const quint8 mask[4]);

signals:
    void connected();
    void disconnected();
    void text_message_received(const QString& message);
    void binary_message_received(const QByteArray& data);
    void pong_received(const QByteArray& payload);
    void error_occurred(const QString& message);

private slots:
    void on_tcp_connected();
    void on_tcp_disconnected();
    void on_tcp_ready_read();
    void on_tcp_error(QAbstractSocket::SocketError err);
    void on_handshake_timeout();

private:
    void process_handshake();
    void process_frames();
    qint64 write_client_frame(quint8 opcode, const QByteArray& payload);

    QTcpSocket* socket_ = nullptr;
    QTimer* handshake_timer_ = nullptr;
    State state_ = State::Disconnected;
    QString host_;
    quint16 port_ = 18188;
    QString path_ = "/";
    QByteArray expected_accept_;
    QByteArray rx_buf_;
    QByteArray frag_buf_;
    quint8 frag_opcode_ = 0;
};

} // namespace halot
