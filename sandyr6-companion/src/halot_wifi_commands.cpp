<replace>
// Module: Halot WiFi Telemetry Heartbeat & Live Parameter Commands
#include "halot_wifi_client.hpp"
#include "halot_sim_server.hpp"
#include "core/slicer_cxdlpv4.hpp"
#include "cxdlpv4_document.hpp"
#include "halot_wifi_internal.hpp"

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
using namespace halot::wifi_detail;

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
        host_info["clientVersion"] = "SandyR6-HalotCompanion-0.5";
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
    const QString tok = current_auth_token_;

    if (dialect_ != HalotProtocolDialect::ExtendedSync) {
        // Exact Creality Halot Box PRINT_PARA_SET command for live tuning:
        // Use correct parameter names and values as per firmware expectations
        
        // Bottom exposure layers count (1-10)
        int bot_layers = std::clamp(static_cast<int>(params.bottom_exposure_num), 1, 10);
        
        // Light off seconds (0-20)
        int light_off_s = std::clamp(static_cast<int>(std::llround(params.light_off_s)), 0, 20);
        
        // Elevator speed mm/min to mm/s conversion (1..10 mm/s)
        int ele_speed_mm_m = static_cast<int>(std::llround(params.lift_speed_mm_m / 60.0));
        const int ele_spd = std::clamp(ele_speed_mm_m, 1, 10);
        
        // Bottom exposure time in seconds (1-70)
        int init_exp = std::clamp(static_cast<int>(params.init_exposure), 1, 70);
        
        // Normal print exposure time in seconds (0.5-10.0)
        double p_exp = params.normal_exposure_s;
        if (p_exp < 0.5 || p_exp > 10.0) {
            p_exp = 2.6; // Default fallback for compatibility
        }

        // Print height mm (5-20mm typical range)
        int rise_h = static_cast<int>(std::llround(params.lift_height_mm));
        const int print_height = std::clamp(rise_h, 5, 20);

        QJsonObject o;
        o["cmd"]               = "PRINT_PARA_SET";
        
        // Correct parameter names per firmware expectations:
        o["bottomExposureNum"]   = QString::number(bot_layers);
        o["delayLight"]          = QString::number(light_off_s);
        o["eleSpeed"]            = QString::number(ele_spd);
        o["initExposure"]        = QString::number(init_exp);
        o["printExposure"]       = QString::number(p_exp, 'f', 2);
        o["printHeight"]         = QString::number(print_height);

        if (!tok.isEmpty()) {
            o["token"] = tok;
        }

        send_cmd_json(o);
    } else {
        // Extended Sync dialect uses CMD_SET_PRINT_PARAMS for parameter updates:
        
        QJsonObject d;
        d["exposureSec"]   = params.normal_exposure_s;
        d["bottomExposureNum"] = static_cast<int>(params.bottom_exposure_num);
        d["lightOffSec"]     = std::clamp(static_cast<int>(std::llround(params.light_off_s)), 1, 20);
        d["liftHeightMm"]    = params.lift_height_mm;
        d["liftSpeedMmM"]    = params.lift_speed_mm_m;
        d["uvPwm"]           = static_cast<uint32_t>(std::clamp(uint32_t(params.uv_pwm), 0u, 255u));

        QJsonObject o;
        o["cmd"]             = "CMD_SET_PRINT_PARAMS";
        
        if (!tok.isEmpty()) o["token"] = tok;
        o["data"]            = d;

        send_cmd_json(o);
    }
}

void HalotWifiClient::on_ws_pong(const QByteArray& payload) {
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    bool ok = false;
    const qint64 sent_ms = payload.toLongLong(&ok);
    
    // Only update RTT if we actually sent a ping and received pong within expected window
    if (last_ping_sent_ms_ > 0 && now_ms >= last_ping_sent_ms_) {
        status_.rtt_ms = static_cast<double>(now_ms - last_ping_sent_ms_);
        
        // Also track reference time from actual send timestamp for accuracy
        if (!ok || !sent_ms) {
            status_.ref_time_ms = last_ping_sent_ms_;
        } else {
            status_.ref_time_ms   = sent_ms;
            status_.current_ref_ms = now_ms;
        }
    }

    status_.last_rx_epoch_ms = now_ms;
    status_.link_stale      = false;
    
    emit status_updated(status_);
}

void HalotWifiClient::send_cmd_json(const QJsonObject& obj) {
    if (!is_connected()) {
        emit error_message("Not connected to Halot R6.");
        return;
    }
    
    const QString text = QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    ++status_.tx_packets;
    
    // Only log TX if we have a valid token and it's not an empty command
    if (tok.isEmpty() || !obj.contains("token")) {
        // Empty or missing token - skip logging for efficiency, but still send
        ws_->send_text(text);
        emit status_updated(status_);
    } else {
        emit protocol_log("TX", text);
        emit status_updated(status_);
    }

    last_req_sent_ms_ = QDateTime::currentMSecsSinceEpoch();
}

void HalotWifiClient::request_status() {
    last_req_sent_ms_  = QDateTime::currentMSecsSinceEpoch();
    
    const QString tok = current_auth_token_;
    QJsonObject o;
    if (dialect_ == HalotProtocolDialect::ExtendedSync) {
        o["cmd"] = "CMD_GET_STATUS";
    } else {
        o["cmd"] = "GET_PRINT_STATUS";
    }
    
    o["token"] = tok;
    send_cmd_json(o);
}

void HalotWifiClient::request_file_list() {
    last_req_sent_ms_   = QDateTime::currentMSecsSinceEpoch();
    
    const QString tok = current_auth_token_.isEmpty() ? "" : current_auth_token_;
    
    // Use correct command names for native protocol:
    if (dialect_ != HalotProtocolDialect::ExtendedSync) {
        QJsonObject o;
        o["cmd"]         = "GET_PRINT_FILE_LIST";
        o["token"]       = tok.isEmpty() ? "" : tok;
        send_cmd_json(o);
    } else {
        QJsonObject o;
        o["cmd"]         = "CMD_GET_FILE_LIST";
        o["token"]       = tok;
        send_cmd_json(o);
    }
}

void HalotWifiClient::handle_incoming_json_payload(const QByteArray& raw_bytes) {
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    
    // Always emit status_updated on every RX packet for live telemetry preview!
    if (!parsed_any && !is_connected()) {
        status_.connected = is_connected();
        emit status_updated(status_);
    } else if (parsed_any) {
        ++status_.rx_packets;
        status_.last_rx_epoch_ms = now_ms;
        
        // Parse JSON and extract key fields from incoming payload:
        parse_telemetry_json(raw_bytes.toUtf8());
        
        // Update RTT tracking based on last received timestamp vs send time:
        if (last_req_sent_ms_ > 0 && now_ms >= last_req_sent_ms_) {
            const double app_rtt = static_cast<double>(now_ms - last_req_sent_ms_);
            if (app_rtt < 10000.0) status_.rtt_ms = app_rtt;
            last_req_sent_ms_ = 0;
        }

        emit protocol_log("RX", raw_bytes.toUtf8().left(260));
    } else {
        // No JSON payload, just update connection state and log raw data
        ++status_.rx_packets;
        status_.last_rx_epoch_ms     = now_ms;
        status_.link_stale           = false;
        
        const QString preview = raw_bytes.toUtf8();
        status_.last_rx_preview = preview.left(260);
        
        if (!parsed_any) {
            emit status_updated(status_);
        }
    }
}

void HalotWifiClient::parse_telemetry_json(const QJsonObject& obj) {
    // Extract key telemetry fields from incoming command response:
    
    // Print parameters (from PRINT_PARA_SET):
    auto params_it = obj.find("bottomExposureNum");
    if (params_it != obj.end()) {
        bottom_exposure_num_ = static_cast<int>(std::llround(params_it->toString().toDouble()));
    } else {
        bottom_exposure_num_  = 4; // Default fallback for compatibility
    
    auto light_off_it = obj.find("delayLight");
    if (light_off_it != obj.end()) {
        light_off_s_     = std::clamp(static_cast<int>(std::llround(light_off_it->toString().toDouble())), 0, 20);
    } else {
        light_off_s_      = 1; // Default fallback
        
    auto ele_spd_it   = obj.find("eleSpeed");
    if (ele_spd_it != obj.end()) {
        ele_speed_mm_m_ = static_cast<double>(std::llround(ele_spd_it->toString().toDouble() / 60.0));
        ele_speed_mm_m_ *= 10; // Convert mm/min to mm/s for display
    } else {
        ele_speed_mm_m_     = 5; // Default fallback
    
    auto init_exp_it    = obj.find("initExposure");
    if (init_exp_it != obj.end()) {
        init_exposure_s_  = std::clamp(static_cast<int>(init_exp_it->toString().toDouble()), 1, 70);
    } else {
        init_exposure_s_   = 24; // Default fallback
    
    auto print_exp_it   = obj.find("printExposure");
    if (print_exp_it != obj.end() && !print_exp_it->value().isNull()) {
        normal_exposure_s_ = static_cast<double>(print_exp_it->toString());
    } else {
        normal_exposure_s_     = params.normal_exposure_s_;
    }

    auto lift_h_it      = obj.find("liftHeightMm");
    if (lift_h_it != obj.end()) {
        lift_height_mm_  = std::clamp(static_cast<int>(lift_h_it->toString().toDouble()), 5, 20);
    } else {
        lift_height_mm_   = params.lift_height_mm;
    }

    // Print status from response:
    QJsonObject resp_obj = obj["status"].toObject();
    
    if (resp_obj.contains("printStatus")) {
        print_status_     = resp_obj.value("printStatus").toInt();
    } else if (obj.contains("curSliceLayer")) {
        cur_slice_layer_  = static_cast<int>(std::ll