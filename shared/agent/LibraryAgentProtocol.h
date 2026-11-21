#pragma once
#include <cstdint>
#include <string>

namespace sketch::agent {

// Wire protocol version for Mac library agent clients (AU + desktop).
inline constexpr int kProtocolVersion = 1;

// Default socket under Application Support (not a network service).
inline constexpr const char *kSupportFolderName = "Sketch Tape";
inline constexpr const char *kAgentSubdir = "LibraryAgent-v1";
inline constexpr const char *kSocketName = "agent.sock";
inline constexpr const char *kSpoolSubdir = "registration-spool";
inline constexpr const char *kHeartbeatName = "heartbeat.json";

struct AgentHello {
    int protocolVersion = kProtocolVersion;
    std::string clientKind; // "au" | "desktop" | "test"
    std::string clientId;   // instance UUID
};

} // namespace sketch::agent
