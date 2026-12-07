#include "gamepad_interface.hpp"
#include "heartbeat.hpp"
#include "mini_json.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <stdexcept>

using json = mini_json::Value;
using interface::UserCommandInterface;

struct GamepadInterface::Impl {
    std::unique_ptr<Heartbeat> mHeartbeat;
};

namespace {

std::string getCurrentDateTime() {
    auto now = std::chrono::system_clock::now();
    std::time_t currentTime = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_r(&currentTime, &tm_buf);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    if (ms < 0) ms += 1000;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%03lld",
                  tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                  tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec, static_cast<long long>(ms));
    return std::string(buf);
}

void JSONRootToBroker(const int& type, const int& command, json& root, bool isNew = false) {
    if (isNew) {
        root = json::object();
        json& patrol = root["PatrolDevice"];
        patrol = json::object();
        patrol["Items"] = json::object();
        patrol["Type"] = type;
        patrol["Command"] = command;
        patrol["Time"] = getCurrentDateTime();
    } else {
        root["PatrolDevice"]["Type"] = type;
        root["PatrolDevice"]["Command"] = command;
        root["PatrolDevice"]["Time"] = getCurrentDateTime();
    }
}

std::string buildResponse(const CmdInfo& cmd_info, const int& errorCode, const std::string& errorMsg = "") {
    json document;
    JSONRootToBroker(cmd_info.type, cmd_info.command, document, true);
    document["PatrolDevice"]["Items"]["ErrorCode"] = errorCode;
    if (!errorMsg.empty()) {
        document["PatrolDevice"]["Items"]["ErrorMessage"] = errorMsg;
    }
    return document.dump();
}

bool ParseJson(const char* buf, int len, json& document, int& type, int& command, json& items) {
    if (!buf || len == 0) return false;
    try {
        document = json::parse(buf, static_cast<size_t>(len));
        if (!document.is_object() || !document.contains("PatrolDevice"))
            throw std::runtime_error("No PatrolDevice");

        const json& root = document["PatrolDevice"];
        if (!root.is_object()) throw std::runtime_error("PatrolDevice not object");
        if (!root.contains("Items")) throw std::runtime_error("No Items");
        items = root["Items"];
        if (!root.contains("Type") || !root.contains("Command")) throw std::runtime_error("No Type/Command");
        if (!root["Type"].is_number_integer() || !root["Command"].is_number_integer())
            throw std::runtime_error("Type/Command not Int");

        type = root["Type"].get<int>();
        command = root["Command"].get<int>();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "JSON Parse Error: %s\n", e.what());
        return false;
    }
    return true;
}

}  // namespace

GamepadInterface::GamepadInterface(RobotName robot_name)
    : UserCommandInterface(robot_name), impl_(std::make_unique<Impl>()) {
    impl_->mHeartbeat = std::make_unique<Heartbeat>();
}

GamepadInterface::~GamepadInterface() = default;

void GamepadInterface::Start() {
    std::puts(
        "\n╔════════════════════════════════════════════════╗\n"
        "║                GAMEPAD TELEOP                  ║\n"
        "╚════════════════════════════════════════════════╝\n"
        "  Movement:  Left joystick\n"
        "  Rotation:  Right joystick\n"
        "  Mode:      R2 (damping)  L1 (stand)  L2 (control)\n");
    std::fflush(stdout);
}

void GamepadInterface::Stop() {}

int GamepadInterface::ParseHeader(const char* buffer, int len) {
    if (len < kHeaderSize) return -1;
    if ((uint8_t)buffer[IDX_MAGIC0] != kMagicByte0 ||
        (uint8_t)buffer[IDX_MAGIC1] != kMagicByte2 ||
        (uint8_t)buffer[IDX_MAGIC2] != kMagicByte3) {
        return -1;
    }
    if ((uint8_t)buffer[IDX_FROM_TYPE_BYTE] != kFromTypeInside &&
        (uint8_t)buffer[IDX_FROM_TYPE_BYTE] != kFromTypeUser) {
        return -1;
    }
    int bodyLen = ((uint16_t)buffer[IDX_BODYLEN_HI] << 8) | (uint8_t)buffer[IDX_BODYLEN_LO];
    return bodyLen + kHeaderSize;
}

frameInfo_t GamepadInterface::ParseHeaderInfo(const char* buffer, int len) {
    frameInfo_t info;
    if (len < kHeaderSize) {
        info.frameLen = -1;
        return info;
    }
    if ((uint8_t)buffer[IDX_MAGIC0] != kMagicByte0 ||
        (uint8_t)buffer[IDX_MAGIC1] != kMagicByte2 ||
        (uint8_t)buffer[IDX_MAGIC2] != kMagicByte3) {
        info.frameLen = -1;
        return info;
    }
    if ((uint8_t)buffer[IDX_FROM_TYPE_BYTE] != kFromTypeInside &&
        (uint8_t)buffer[IDX_FROM_TYPE_BYTE] != kFromTypeUser) {
        info.frameLen = -1;
        return info;
    }
    int bodyLen = ((uint16_t)buffer[IDX_BODYLEN_HI] << 8) | (uint8_t)buffer[IDX_BODYLEN_LO];
    int data_id = ((uint16_t)buffer[IDX_DATAID_HI] << 8) | (uint8_t)buffer[IDX_DATAID_LO];
    info.frameLen = bodyLen;
    info.frameId = static_cast<uint16_t>(data_id);
    info.packetLen = len;
    info.packetId = static_cast<uint8_t>(buffer[IDX_FRAME_PACKETID]);
    return info;
}

bool GamepadInterface::ParseHeader(const char* buffer, int len, int& data_id, char* body, FromType& fromType) {
    if (len < kHeaderSize) return false;
    if ((uint8_t)buffer[IDX_MAGIC0] != kMagicByte0 ||
        (uint8_t)buffer[IDX_MAGIC1] != kMagicByte2 ||
        (uint8_t)buffer[IDX_MAGIC2] != kMagicByte3) {
        return false;
    }
    if ((uint8_t)buffer[IDX_FROM_TYPE_BYTE] == kFromTypeInside) {
        fromType = FromType::inside;
    } else if ((uint8_t)buffer[IDX_FROM_TYPE_BYTE] == kFromTypeUser) {
        fromType = FromType::user;
    } else {
        return false;
    }
    int bodyLen = ((uint16_t)buffer[IDX_BODYLEN_HI] << 8) | (uint8_t)buffer[IDX_BODYLEN_LO];
    data_id = ((uint16_t)buffer[IDX_DATAID_HI] << 8) | (uint8_t)buffer[IDX_DATAID_LO];
    if (bodyLen != len - kHeaderSize) return false;
    memcpy(body, buffer + kHeaderSize, bodyLen);
    body[bodyLen] = '\0';
    return true;
}

bool GamepadInterface::ParseData(const DataInfo& dataInfo, std::string& response) {
    int type = 0, command = 0;
    impl_->mHeartbeat->isConntected_ = true;
    impl_->mHeartbeat->lastHeartbeatTime_ = std::chrono::steady_clock::now();

    json document;
    json items;
    if (!ParseJson(dataInfo.buffer, dataInfo.len, document, type, command, items)) {
        response = "JSON format parsing failed";
        return false;
    }

    CmdInfo cmd_info;
    cmd_info.ip = dataInfo.ip;
    cmd_info.port = dataInfo.port;
    cmd_info.fromType = dataInfo.fromType;
    cmd_info.type = type;
    cmd_info.command = command;

    constexpr int kCA9BasicType = static_cast<int>((CA9TypeHigh << 16) | BasicTypeLow);
    constexpr int kCA9MotionType = static_cast<int>((CA9TypeHigh << 16) | MotionTypeLow);
    constexpr int kCA9SDKType = static_cast<int>((CA9TypeHigh << 16) | SDKTypeLow);

    if (type == kCA9BasicType && command == kCmdHeartbeat) {
        NetInfo netInfo;
        netInfo.ip = cmd_info.ip;
        netInfo.port = cmd_info.port;
        netInfo.fromType = cmd_info.fromType;
        impl_->mHeartbeat->wakeUp(netInfo);
        response = buildResponse(cmd_info, 0);
    } else if (type == kCA9MotionType && command == kCmdSteer) {
        if (!items.contains("X") || !items.contains("Y")) {
            response = buildResponse(cmd_info, 2, "Missing fields");
            return true;
        }
        try {
            if (items["X"].is_number()) usr_cmd_->forward_vel_scale = items["X"].get<float>();
            if (items["Y"].is_number()) usr_cmd_->side_vel_scale = items["Y"].get<float>();
            if (items.contains("Yaw") && items["Yaw"].is_number())
                usr_cmd_->turnning_vel_scale = items["Yaw"].get<float>();
        } catch (const std::exception&) {
            response = buildResponse(cmd_info, 3, "Data type error");
            return true;
        }

        std::printf("[CMD] Steer from %s X=%g Y=%g Yaw=%g\n",
                    cmd_info.ip.c_str(),
                    static_cast<double>(usr_cmd_->forward_vel_scale),
                    static_cast<double>(usr_cmd_->side_vel_scale),
                    static_cast<double>(usr_cmd_->turnning_vel_scale));
        std::fflush(stdout);

        static std::string LastPerIp = "";
        static int64_t LastPerTime = 0;
        auto now = std::chrono::steady_clock::now();
        auto timestamp = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();

        if (LastPerIp == "" || LastPerIp == cmd_info.ip) {
            LastPerIp = cmd_info.ip;
            LastPerTime = timestamp;
        } else if (timestamp - LastPerTime > 2) {
            LastPerIp = cmd_info.ip;
            LastPerTime = timestamp;
        } else {
            std::puts("IP Conflict");
            std::fflush(stdout);
            response = buildResponse(cmd_info, 4, "IP Conflict");
            return true;
        }
    } else if (type == kCA9SDKType && command == kCmdSteer) {
        struct GamepadKeyEntry {
            const char* name;
            KeyCode code;
        };
        static constexpr GamepadKeyEntry kGamepadKeyMap[] = {
            {"G12_KEY_C", KeyCode::L1},
            {"G12_KEY_A", KeyCode::L2},
            {"G12_KEY_B", KeyCode::R1},
            {"G12_KEY_D", KeyCode::R2},
        };

        if (items.contains("KeyList") && items["KeyList"].is_array()) {
            const auto& arr = items["KeyList"].as_array();
            std::printf("[CMD] Key from %s keys=[", cmd_info.ip.c_str());
            for (size_t i = 0; i < arr.size(); i++) {
                if (i > 0) std::printf(",");
                std::printf("%s", arr[i].get<std::string>().c_str());
            }
            std::printf("]\n");
            std::fflush(stdout);

            for (const auto& key : arr) {
                if (!key.is_string()) continue;
                const std::string keyStr = key.get<std::string>();
                for (const auto& entry : kGamepadKeyMap) {
                    if (keyStr != entry.name) continue;
                    switch (entry.code) {
                        case KeyCode::L1:
                            if (msfb_->GetCurrentState() == RobotMotionState::WaitingForStand
                                || msfb_->GetCurrentState() == RobotMotionState::LieDown) {
                                usr_cmd_->target_mode = uint8_t(RobotMotionState::StandingUp);
                                std::printf("[MODE] Standing Up\n");
                            }
                            break;
                        case KeyCode::L2:
                            if (msfb_->GetCurrentState() == RobotMotionState::StandingUp) {
                                usr_cmd_->target_mode = uint8_t(RobotMotionState::RLControlMode);
                                std::printf("[MODE] RL Control\n");
                            }
                            break;
                        case KeyCode::R1:
                            if (msfb_->GetCurrentState() == RobotMotionState::StandingUp
                                || msfb_->GetCurrentState() == RobotMotionState::RLControlMode) {
                                usr_cmd_->target_mode = uint8_t(RobotMotionState::LieDown);
                                std::printf("[MODE] Lie Down\n");
                            }
                            break;
                        case KeyCode::R2:
                            usr_cmd_->target_mode = uint8_t(RobotMotionState::JointDamping);
                            std::printf("[MODE] Joint Damping\n");
                            break;
                        default:
                            break;
                    }
                    break;
                }
            }
            std::fflush(stdout);
        }
        response = buildResponse(cmd_info, 0);
    } else {
        response = buildResponse(cmd_info, 1, "Unknown command");
    }
    return true;
}

void GamepadInterface::PackingHeaderWithData(
    const std::string& in, std::string& out, int data_id, NetInfo perNetInfo, size_t totalSize, uint8_t packetId) {
    (void)packetId;
    out.resize(kHeaderSize);
    out[IDX_MAGIC0] = kMagicByte0;
    out[IDX_MAGIC1] = kMagicByte2;
    out[IDX_MAGIC2] = kMagicByte3;
    out[IDX_FROM_TYPE_BYTE] = (perNetInfo.fromType == FromType::inside) ? kFromTypeInside : kFromTypeUser;
    size_t size = (totalSize > 0) ? totalSize : in.size();
    out[IDX_BODYLEN_LO] = (uint8_t)(size & 0xFF);
    out[IDX_BODYLEN_HI] = (uint8_t)((size >> 8) & 0xFF);
    out[IDX_DATAID_LO] = (uint8_t)(data_id & 0xFF);
    out[IDX_DATAID_HI] = (uint8_t)((data_id >> 8) & 0xFF);
    out[IDX_DATATYPE] = 0x01;
    for (int i = IDX_FRAME_PACKETID; i < kHeaderSize; i++) {
        out[i] = 0x00;
    }
    out += in;
}

void GamepadInterface::SplitRes(const std::string& in, std::vector<std::string>& out, size_t max_packet_size) {
    out.clear();
    if (in.size() <= max_packet_size) {
        out.push_back(in);
        return;
    }
    size_t offset = 0;
    while (offset < in.size()) {
        const size_t remaining = in.size() - offset;
        const size_t chunkLen = (max_packet_size < remaining) ? max_packet_size : remaining;
        out.push_back(in.substr(offset, chunkLen));
        offset += chunkLen;
    }
}
