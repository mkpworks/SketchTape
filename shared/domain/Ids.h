#pragma once
#include <cstdint>
#include <string>

namespace sketch::domain {

// Opaque string IDs (UUID text). Paths are never identities.
struct AssetId {
    std::string value;
    bool empty() const { return value.empty(); }
    bool operator==(const AssetId &o) const { return value == o.value; }
};
struct ProjectId {
    std::string value;
    bool empty() const { return value.empty(); }
    bool operator==(const ProjectId &o) const { return value == o.value; }
};
struct TagId {
    std::string value;
    bool empty() const { return value.empty(); }
    bool operator==(const TagId &o) const { return value == o.value; }
};
struct SegmentId {
    std::string value;
    bool empty() const { return value.empty(); }
};
struct SourceId {
    std::string value;
    bool empty() const { return value.empty(); }
};
struct JobId {
    std::string value;
    bool empty() const { return value.empty(); }
};

using ChangeSequence = uint64_t;
using Revision = int64_t;
using Frame = int64_t;

} // namespace sketch::domain
