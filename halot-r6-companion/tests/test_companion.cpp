#include "cxdlpv4_document.hpp"
#include "halot_wifi_client.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>

using namespace halot;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__       \
                      << ": " << #cond << "\n";                                  \
            std::exit(1);                                                        \
        }                                                                        \
    } while (0)

namespace {
bool wait_until(const std::function<bool()>& pred, int timeout_ms = 5000) {
    QElapsedTimer t;
    t.start();
    while (!pred() && t.elapsed() < timeout_ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return pred();
}
} // namespace

void test_offline_lan_guard() {
    // Must allow RFC-1918 private LAN, link-local, loopback & .local
    CHECK(is_local_lan_address("192.168.1.100"));
    CHECK(is_local_lan_address("192.168.0.42"));
    CHECK(is_local_lan_address("10.0.0.15"));
    CHECK(is_local_lan_address("172.16.5.20"));
    CHECK(is_local_lan_address("172.31.255.1"));
    CHECK(is_local_lan_address("169.254.10.2"));
    CHECK(is_local_lan_address("127.0.0.1"));
    CHECK(is_local_lan_address("localhost"));
    CHECK(is_local_lan_address("halot-r6.local"));

    // Must BLOCK public internet IPs and cloud domains
    CHECK(!is_local_lan_address("8.8.8.8"));
    CHECK(!is_local_lan_address("1.1.1.1"));
    CHECK(!is_local_lan_address("172.32.0.1"));
    CHECK(!is_local_lan_address("192.169.1.1"));
    CHECK(!is_local_lan_address("crealitycloud.com"));
    CHECK(!is_local_lan_address("api.creality.com"));
    CHECK(!is_local_lan_address(""));

    HalotWifiClient cli;
    CHECK(cli.strict_offline_lan_only());
    CHECK(!cli.connect_to_printer("8.8.8.8", 18188));
    CHECK(!cli.connect_to_printer("crealitycloud.com", 18188));
    std::cout << "[PASS] 100% Offline Local-LAN IP Guard blocks public/cloud hosts\n";
}

void test_cxdlpv4_open_decode_peak_and_patch() {
    const std::string ref_path = "/home/alia/Documents/Repos/stl-clo/dev-branch/test-stls/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4";
    Cxdlpv4Document doc;
    std::string err;
    CHECK(doc.load_from_file(ref_path, &err));
    CHECK(doc.is_loaded());
    CHECK(doc.info().checksum_valid);
    CHECK(doc.info().machine_name == "HALOT-R6");
    CHECK(doc.info().res_x == 1620 && doc.info().res_y == 2560);
    CHECK(doc.layers().size() == 16);
    CHECK(doc.preview_large_rgb565().size() == 300u * 300u);

    // On-demand decode layer 0 & peak peel scan
    std::vector<uint8_t> gray7;
    uint64_t px = 0;
    double area = 0.0;
    CHECK(doc.decode_layer(0, gray7, &px, &area));
    CHECK(gray7.size() == 1620u * 2560u);
    CHECK(px > 0 && area > 0.0);

    auto peak = doc.scan_peak_peel_area();
    CHECK(peak.ok && peak.peak_area_mm2 >= area * 0.99 && peak.total_voxel_volume_ml > 0.0);

    // Offline exposure / lift parameter patch & CRC-32/IEEE0 recomputation
    CxdlpPatchParams np = doc.current_params();
    np.normal_exposure_s = 2.75f;
    np.bottom_exposure_s = 32.0f;
    np.light_off_s = 2.5f;
    np.lift_height_mm = 7.0f;
    np.lift_speed_mm_m = 65.0f;
    np.retract_speed_mm_m = 95.0f;

    const std::string patched_path = (std::filesystem::temp_directory_path() / "halot_companion_patched.cxdlpv4").string();
    CHECK(doc.save_patched(patched_path, np, &err));

    Cxdlpv4Document reloaded;
    CHECK(reloaded.load_from_file(patched_path, &err));
    CHECK(reloaded.info().checksum_valid);
    CHECK(std::fabs(reloaded.info().exposure_s - 2.75f) < 1e-3f);
    CHECK(std::fabs(reloaded.info().bottom_exposure_s - 32.0f) < 1e-3f);
    CHECK(std::fabs(reloaded.layers().back().exposure_s - 2.75f) < 1e-3f);
    CHECK(std::fabs(reloaded.layers().back().lift_height_mm - 7.0f) < 1e-3f);
    CHECK(std::fabs(reloaded.layers().back().lift_speed_mm_m - 65.0f) < 1e-3f);

    // Also verify with STL-CLO's independent full-layer verifier
    auto vinfo = stlclo::inspect_cxdlpv4_file(patched_path, true);
    CHECK(vinfo.ok && vinfo.checksum_valid && vinfo.layer_count == 16);
    std::filesystem::remove(patched_path);

    std::cout << "[PASS] .cxdlpv4 open, RGB565/RLE decode, peak-peel scan ("
              << peak.peak_area_mm2 << " mm^2 @ L" << (peak.peak_layer_index + 1)
              << ") & CRC-valid offline patch\n";
}

void test_local_wifi_websocket_and_upload_loopback() {
    HalotR6SimulatorServer sim;
    CHECK(sim.start(0 /*ephemeral loopback port*/, "halot1234"));
    const quint16 port = sim.listening_port();
    CHECK(port > 0);

    HalotWifiClient cli;
    bool upload_done = false, upload_ok = false;
    QObject::connect(&cli, &HalotWifiClient::upload_finished, [&](bool ok, const QString&) {
        upload_done = true;
        upload_ok = ok;
    });

    // 1. Connect over local loopback RFC 6455 WebSocket with password auth
    CHECK(cli.connect_to_printer("127.0.0.1", port, "halot1234"));
    CHECK(wait_until([&]() { return cli.is_connected() && cli.status().state == "Idle"; }));
    CHECK(cli.status().authenticated);
    CHECK(wait_until([&]() { return !cli.remote_files().isEmpty(); }));

    // 2. Upload real .cxdlpv4 file via WebSocket chunked binary frames
    const QString ref_file = "/home/alia/Documents/Repos/stl-clo/dev-branch/test-stls/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4";
    CHECK(cli.upload_cxdlpv4_file(ref_file, UploadTransport::WebSocketChunked, false));
    CHECK(wait_until([&]() { return upload_done; }, 6000));
    CHECK(upload_ok);
    CHECK(wait_until([&]() { return cli.remote_files().size() >= 2; }));

    // 3. Upload via local HTTP POST /upload multipart
    upload_done = false; upload_ok = false;
    CHECK(cli.upload_cxdlpv4_file(ref_file, UploadTransport::HttpMultipart, false));
    CHECK(wait_until([&]() { return upload_done; }, 6000));
    CHECK(upload_ok);

    // 4. Start Print -> Pause -> Resume -> Stop
    cli.start_print("/mnt/UDISK/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4");
    CHECK(wait_until([&]() { return cli.status().state == "Printing"; }));
    cli.pause_print();
    CHECK(wait_until([&]() { return cli.status().state == "Paused"; }));
    cli.resume_print();
    CHECK(wait_until([&]() { return cli.status().state == "Printing"; }));
    cli.stop_print();
    CHECK(wait_until([&]() { return cli.status().state == "Idle"; }));

    // 5. Z-axis Jog + Home Z
    cli.move_z(15.0);
    CHECK(wait_until([&]() { return std::fabs(cli.status().z_pos_mm - 15.0) < 0.1; }));
    cli.home_z();
    CHECK(wait_until([&]() { return std::fabs(cli.status().z_pos_mm) < 0.1; }));

    // 6. Vat Clean -> UV OFF
    cli.start_vat_clean(15);
    CHECK(wait_until([&]() { return cli.status().state == "VatClean" && cli.status().uv_light_on; }));
    cli.turn_off_uv();
    CHECK(wait_until([&]() { return cli.status().state == "Idle" && !cli.status().uv_light_on; }));

    // 7. Delete remote file
    const int before_cnt = cli.remote_files().size();
    cli.delete_file("/mnt/UDISK/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4");
    CHECK(wait_until([&]() { return cli.remote_files().size() == before_cnt - 1; }));

    cli.disconnect_printer();
    CHECK(wait_until([&]() { return !cli.is_connected(); }));
    sim.stop();

    std::cout << "[PASS] Offline Local WiFi RFC 6455 WebSocket + HTTP Upload + Print/Jog/VatClean control loopback\n";
}

void test_bidirectional_telemetry_without_upload() {
    HalotR6SimulatorServer sim;
    CHECK(sim.start(0 /*ephemeral loopback port*/));
    const quint16 port = sim.listening_port();
    CHECK(port > 0);

    HalotWifiClient cli;
    cli.set_telemetry_interval_ms(250);
    cli.set_telemetry_enabled(true);

    int sample_count = 0;
    QObject::connect(&cli, &HalotWifiClient::telemetry_sample_recorded, [&](const TelemetrySample&) {
        ++sample_count;
    });

    // Connect with NO file loaded and NO upload started — verify back-and-forth telemetry starts immediately!
    CHECK(cli.connect_to_printer("127.0.0.1", port));
    CHECK(wait_until([&]() {
        const auto& st = cli.status();
        return cli.is_connected() && st.tx_packets >= 3 && st.rx_packets >= 3 &&
               st.heartbeat_seq >= 2 && st.rtt_ms >= 0.0 && sample_count >= 2;
    }, 4000));

    // Verify rich printer hardware telemetry arrived while Idle (zero upload!)
    CHECK(cli.status().state == "Idle");
    CHECK(cli.status().wifi_rssi_dbm < 0);
    CHECK(cli.status().led_temp_c > 20.0);
    CHECK(cli.status().vat_temp_c > 15.0);
    CHECK(cli.status().fan_rpm > 0);
    CHECK(cli.status().storage_total_mb > 1000.0);
    CHECK(!cli.status().link_stale);

    // Push live print parameter changes Host -> Printer -> Host WITHOUT uploading any file!
    LivePrintParams live;
    live.normal_exposure_s = 3.15;
    live.bottom_exposure_s = 34.0;
    live.light_off_s       = 2.5;
    live.lift_height_mm    = 7.5;
    live.lift_speed_mm_m   = 65.0;
    live.uv_pwm            = 230;
    cli.push_live_print_params(live);

    CHECK(wait_until([&]() {
        const auto& st = cli.status();
        return std::fabs(st.current_exposure_s - 3.15) < 1e-2 &&
               std::fabs(st.bottom_exposure_s - 34.0) < 1e-2 &&
               std::fabs(st.lift_height_mm - 7.5) < 1e-2 &&
               std::fabs(st.lift_speed_mm_m - 65.0) < 1e-1 &&
               st.uv_pwm == 230;
    }, 3000));

    // Trigger manual immediate Ping/Sync heartbeat and verify seq increments
    const uint64_t seq_before = cli.status().heartbeat_seq;
    cli.send_telemetry_heartbeat();
    CHECK(wait_until([&]() { return cli.status().heartbeat_seq > seq_before && cli.status().rtt_ms >= 0.0; }, 2000));

    cli.disconnect_printer();
    CHECK(wait_until([&]() { return !cli.is_connected(); }));
    sim.stop();

    std::cout << "[PASS] Back-and-forth live telemetry & live param sync (ZERO upload: TX="
              << cli.status().tx_packets << ", RX=" << cli.status().rx_packets
              << ", RTT=" << cli.status().rtt_ms << " ms, samples=" << sample_count << ")\n";
}

void test_real_halot_firmware_quirks() {
    // 1. Verify Creality Halot Box DES-ECB ("61383830") + PKCS7 + Base64 token generation
    const QString tok = compute_halot_des_token("000000");
    CHECK(!tok.isEmpty() && tok.size() == 12); // 8-byte encrypted DES block -> 12-char Base64
    CHECK(tok == compute_halot_des_token("000000"));
    CHECK(tok != compute_halot_des_token("123456"));

    // 2. Stand up a strict mock real Halot R6 server that ONLY replies to GET_PRINT_STATUS,
    //    ignores RFC 6455 Ping frames, and replies using BINARY WebSocket frames (opcode 0x02)
    //    with trailing NUL bytes, integer printStatus=1, stringified numbers & lowercase filename!
    QTcpServer raw_srv;
    CHECK(raw_srv.listen(QHostAddress::LocalHost, 0));
    const quint16 port = raw_srv.serverPort();

    QObject::connect(&raw_srv, &QTcpServer::newConnection, [&]() {
        QTcpSocket* s = raw_srv.nextPendingConnection();
        auto* rx = new QByteArray();
        auto* ws_up = new bool(false);
        QObject::connect(s, &QTcpSocket::readyRead, [s, rx, ws_up]() {
            rx->append(s->readAll());
            if (!*ws_up) {
                const int end = rx->indexOf("\r\n\r\n");
                if (end < 0) return;
                QByteArray key;
                for (const QByteArray& line : rx->left(end).split('\n')) {
                    const int c = line.indexOf(':');
                    if (c > 0 && line.left(c).trimmed().toLower() == "sec-websocket-key")
                        key = line.mid(c + 1).trimmed();
                }
                const QByteArray acc = QCryptographicHash::hash(
                    key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", QCryptographicHash::Sha1).toBase64();
                s->write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + acc + "\r\n\r\n");
                s->flush();
                rx->remove(0, end + 4);
                *ws_up = true;
            }
            while (*ws_up && rx->size() >= 2) {
                const quint8 b0 = static_cast<quint8>((*rx)[0]);
                const quint8 b1 = static_cast<quint8>((*rx)[1]);
                const quint8 op = b0 & 0x0Fu;
                const bool m = (b1 & 0x80u) != 0;
                quint64 len = b1 & 0x7Fu;
                int off = 2;
                if (len == 126) {
                    if (rx->size() < 4) return;
                    len = (static_cast<quint64>(static_cast<quint8>((*rx)[2])) << 8) | static_cast<quint8>((*rx)[3]);
                    off = 4;
                }
                const int mlen = m ? 4 : 0;
                if (rx->size() < off + mlen + static_cast<int>(len)) return;
                QByteArray p = rx->mid(off + mlen, static_cast<int>(len));
                if (m) {
                    for (int i = 0; i < p.size(); ++i)
                        p[i] = static_cast<char>(static_cast<quint8>(p[i]) ^ static_cast<quint8>((*rx)[off + (i & 3)]));
                }
                rx->remove(0, off + mlen + static_cast<int>(len));
                // Deliberately ignore op == 0x09 (Ping) to test application-layer RTT fallback!
                if (op == 0x01 && p.contains("GET_PRINT_STATUS")) {
                    // Real Halot firmware quirk: binary frame (0x82) + trailing NUL byte + int enum + stringified ints!
                    QByteArray json = R"({"printStatus":1,"filename":"keycap.cxdlpv4","curSliceLayer":"42","sliceLayerCount":"200","printJobTime":"310","printLeftTime":"990","temperature":"34.5","zPosition":"2.10"})";
                    json.append('\0');
                    QByteArray frame;
                    frame.append(static_cast<char>(0x82)); // Binary frame!
                    if (json.size() < 126) {
                        frame.append(static_cast<char>(json.size()));
                    } else {
                        frame.append(static_cast<char>(126));
                        frame.append(static_cast<char>((json.size() >> 8) & 0xFF));
                        frame.append(static_cast<char>(json.size() & 0xFF));
                    }
                    frame.append(json);
                    s->write(frame);
                    s->flush();
                }
            }
        });
    });

    HalotWifiClient cli;
    cli.set_protocol_dialect(HalotProtocolDialect::Auto);
    cli.set_telemetry_interval_ms(250);
    int samples = 0;
    QObject::connect(&cli, &HalotWifiClient::telemetry_sample_recorded, [&](const TelemetrySample&) { ++samples; });

    CHECK(cli.connect_to_printer("127.0.0.1", port, "000000"));
    CHECK(wait_until([&]() {
        const auto& st = cli.status();
        return st.state == "Printing" && st.active_file == "keycap.cxdlpv4" &&
               st.current_layer == 42 && st.total_layers == 200 &&
               st.elapsed_s == 310 && st.remaining_s == 990 &&
               std::fabs(st.led_temp_c - 34.5) < 0.05 &&
               std::fabs(st.z_pos_mm - 2.10) < 0.05 &&
               st.rtt_ms >= 0.0 && samples >= 2;
    }, 3500));

    cli.disconnect_printer();
    raw_srv.close();
    std::cout << "[PASS] Real Halot R6 firmware quirks (DES token, GET_PRINT_STATUS, binary+NUL JSON, int enum, stringified ints, app RTT)\n";
}

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    test_offline_lan_guard();
    test_cxdlpv4_open_decode_peak_and_patch();
    test_local_wifi_websocket_and_upload_loopback();
    test_bidirectional_telemetry_without_upload();
    test_real_halot_firmware_quirks();
    std::cout << "ALL HALOT R6 COMPANION TESTS PASSED!\n";
    return 0;
}
