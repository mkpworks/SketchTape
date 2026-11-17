#include "VideoClock.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace sketch {
namespace {
std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
        s.pop_back();
    return s;
}

std::string escape(const std::string &value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        if (c == '"' || c == '\\')
            out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

bool parseDouble(const std::string &text, double &out) {
    try {
        size_t idx = 0;
        out = std::stod(text, &idx);
        return idx > 0;
    } catch (...) {
        return false;
    }
}

bool readQuoted(const std::string &json, size_t &pos, std::string &out) {
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\n' || json[pos] == '\t' || json[pos] == ':' ||
                                 json[pos] == ','))
        ++pos;
    if (pos >= json.size() || json[pos] != '"')
        return false;
    ++pos;
    out.clear();
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size())
            ++pos;
        out.push_back(json[pos++]);
    }
    if (pos >= json.size())
        return false;
    ++pos;
    return true;
}

bool readNumber(const std::string &json, size_t &pos, std::string &out) {
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\n' || json[pos] == '\t' || json[pos] == ':' ||
                                 json[pos] == ','))
        ++pos;
    auto start = pos;
    while (pos < json.size() && std::string("0123456789.+-eE").find(json[pos]) != std::string::npos)
        ++pos;
    if (start == pos)
        return false;
    out = json.substr(start, pos - start);
    return true;
}

bool readBool(const std::string &json, size_t &pos, bool &out) {
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\n' || json[pos] == '\t' || json[pos] == ':' ||
                                 json[pos] == ','))
        ++pos;
    if (json.compare(pos, 4, "true") == 0) {
        out = true;
        pos += 4;
        return true;
    }
    if (json.compare(pos, 5, "false") == 0) {
        out = false;
        pos += 5;
        return true;
    }
    return false;
}

bool nextKey(const std::string &json, size_t &pos, std::string &key) {
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '}')
            return false;
        ++pos;
    }
    return readQuoted(json, pos, key);
}
} // namespace

Frame ClockSpan::frameAt(double hostSeconds) const {
    if (!(rate > 0) || end <= start)
        return frame;
    const double t = std::clamp(hostSeconds, start, end);
    return frame + Frame(std::llround((t - start) * rate));
}

double ClockSpan::hostAt(Frame sample) const {
    if (!(rate > 0))
        return start;
    return start + double(sample - frame) / rate;
}

std::vector<ClockPoint> readClockMap(const Path &path) {
    std::vector<ClockPoint> points;
    std::ifstream in(path / "clock.map");
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty())
            continue;
        std::istringstream row(line);
        ClockPoint p;
        long long frame = 0;
        unsigned long long ns = 0, prior = 0;
        int host = 0, discontinuity = 0;
        if (!(row >> frame >> ns >> host >> discontinuity >> prior))
            continue;
        p.frame = Frame(frame);
        p.hostSeconds = double(ns) / 1e9;
        p.hostClock = host != 0;
        p.discontinuity = discontinuity != 0;
        p.priorEnd = double(prior) / 1e9;
        points.push_back(p);
    }
    return points;
}

std::vector<ClockSpan> clockSpans(const std::vector<ClockPoint> &points, double rate, Frame endFrame) {
    std::vector<ClockSpan> spans;
    if (!(rate > 0) || points.empty())
        return spans;
    for (size_t i = 0; i < points.size(); ++i) {
        const auto &p = points[i];
        ClockSpan span;
        span.frame = p.frame;
        span.start = p.hostSeconds;
        span.rate = rate;
        if (i + 1 < points.size()) {
            const auto &next = points[i + 1];
            if (next.discontinuity || !next.hostClock || !p.hostClock)
                span.end = p.priorEnd > p.hostSeconds
                               ? p.priorEnd
                               : p.hostSeconds + double(std::max<Frame>(0, next.frame - p.frame)) / rate;
            else
                span.end = next.hostSeconds;
        } else {
            const auto remaining = std::max<Frame>(0, endFrame - p.frame);
            span.end = p.priorEnd > p.hostSeconds ? p.priorEnd : p.hostSeconds + double(remaining) / rate;
        }
        if (span.end > span.start)
            spans.push_back(span);
    }
    return spans;
}

std::optional<Frame> sampleAtHost(const std::vector<ClockSpan> &spans, double hostSeconds) {
    for (const auto &span : spans) {
        if (hostSeconds >= span.start && hostSeconds < span.end)
            return span.frameAt(hostSeconds);
        if (hostSeconds == span.end)
            return span.frameAt(span.end);
    }
    return std::nullopt;
}

std::optional<double> hostAtSample(const std::vector<ClockSpan> &spans, Frame sample) {
    for (size_t i = 0; i < spans.size(); ++i) {
        const auto &span = spans[i];
        const Frame next = i + 1 < spans.size() ? spans[i + 1].frame : Frame(INT64_MAX);
        if (sample >= span.frame && sample < next)
            return span.hostAt(sample);
    }
    if (!spans.empty() && sample >= spans.back().frame)
        return spans.back().hostAt(sample);
    return std::nullopt;
}

double VideoTimeMap::hostAtMedia(double mediaSeconds) const {
    if (!valid())
        return firstHost;
    const double t = std::clamp(mediaSeconds, 0.0, mediaLast);
    return firstHost + (t / mediaLast) * (lastHost - firstHost);
}

double VideoTimeMap::mediaAtHost(double hostSeconds) const {
    if (!valid())
        return 0;
    const double t = std::clamp(hostSeconds, firstHost, lastHost);
    return ((t - firstHost) / (lastHost - firstHost)) * mediaLast;
}

std::optional<Frame> sampleForVideoTime(const Path &tape, const VideoTimeMap &map, double mediaSeconds) {
    if (!map.valid())
        return std::nullopt;
    Info info;
    try {
        info = inspect(tape);
    } catch (...) {
        return std::nullopt;
    }
    if (info.rate <= 0)
        return std::nullopt;
    auto spans = clockSpans(readClockMap(tape), info.rate, info.frames);
    return sampleAtHost(spans, map.hostAtMedia(mediaSeconds));
}

std::optional<double> videoTimeForSample(const Path &tape, const VideoTimeMap &map, Frame sample) {
    if (!map.valid())
        return std::nullopt;
    Info info;
    try {
        info = inspect(tape);
    } catch (...) {
        return std::nullopt;
    }
    auto spans = clockSpans(readClockMap(tape), info.rate, info.frames);
    auto host = hostAtSample(spans, sample);
    if (!host)
        return std::nullopt;
    return map.mediaAtHost(*host);
}

Path videoPackage(const Path &tape) { return tape / "Media" / "Video"; }

bool writeVideoManifest(const Path &tape, const VideoManifest &manifest) {
    const auto folder = videoPackage(tape);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec)
        return false;
    std::ostringstream json;
    json << "{\n";
    json << "  \"version\": " << manifest.version << ",\n";
    json << "  \"recordingId\": \"" << escape(manifest.recordingId) << "\",\n";
    json << "  \"clockBoot\": \"" << escape(manifest.clockBoot) << "\",\n";
    json << "  \"status\": \"" << escape(manifest.status) << "\",\n";
    json << "  \"sampleRate\": " << manifest.sampleRate << ",\n";
    json << "  \"sampleCount\": " << manifest.sampleCount << ",\n";
    json << "  \"sources\": [\n";
    for (size_t i = 0; i < manifest.sources.size(); ++i) {
        const auto &s = manifest.sources[i];
        json << "    {\n";
        json << "      \"id\": \"" << escape(s.id) << "\",\n";
        json << "      \"type\": \"" << escape(s.type) << "\",\n";
        json << "      \"path\": \"" << escape(s.path) << "\",\n";
        json << "      \"codec\": \"" << escape(s.codec) << "\",\n";
        json << "      \"status\": \"" << escape(s.status) << "\",\n";
        json << "      \"width\": " << s.width << ",\n";
        json << "      \"height\": " << s.height << ",\n";
        json << "      \"requestedRate\": " << s.requestedRate << ",\n";
        json << "      \"observedRate\": " << s.observedRate << ",\n";
        json << "      \"firstHost\": " << s.map.firstHost << ",\n";
        json << "      \"lastHost\": " << s.map.lastHost << ",\n";
        json << "      \"mediaLast\": " << s.map.mediaLast << ",\n";
        json << "      \"incomplete\": " << (s.incomplete ? "true" : "false") << "\n";
        json << "    }" << (i + 1 < manifest.sources.size() ? "," : "") << "\n";
    }
    json << "  ]\n";
    json << "}\n";
    const auto path = folder / "manifest.json";
    const auto temp = folder / "manifest.json.tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out)
            return false;
        out << json.str();
    }
    std::filesystem::rename(temp, path, ec);
    return !ec;
}

bool loadVideoManifest(const Path &tape, VideoManifest &manifest) {
    const auto path = videoPackage(tape) / "manifest.json";
    std::ifstream in(path);
    if (!in)
        return false;
    std::ostringstream body;
    body << in.rdbuf();
    const auto json = body.str();
    size_t pos = 0;
    manifest = {};
    while (pos < json.size()) {
        std::string key;
        if (!nextKey(json, pos, key))
            break;
        if (key == "recordingId")
            readQuoted(json, pos, manifest.recordingId);
        else if (key == "clockBoot")
            readQuoted(json, pos, manifest.clockBoot);
        else if (key == "status")
            readQuoted(json, pos, manifest.status);
        else if (key == "sampleRate") {
            std::string value;
            if (readNumber(json, pos, value))
                parseDouble(value, manifest.sampleRate);
        } else if (key == "sampleCount") {
            std::string value;
            if (readNumber(json, pos, value)) {
                try {
                    manifest.sampleCount = Frame(std::stoll(value));
                } catch (...) {
                }
            }
        } else if (key == "sources") {
            while (pos < json.size() && json[pos] != '[')
                ++pos;
            if (pos < json.size())
                ++pos;
            while (pos < json.size() && json[pos] != ']') {
                while (pos < json.size() && json[pos] != '{' && json[pos] != ']')
                    ++pos;
                if (pos >= json.size() || json[pos] == ']')
                    break;
                ++pos;
                VideoManifestSource source;
                while (pos < json.size() && json[pos] != '}') {
                    std::string field;
                    if (!nextKey(json, pos, field))
                        break;
                    if (field == "id" || field == "type" || field == "path" || field == "codec" || field == "status") {
                        std::string value;
                        if (readQuoted(json, pos, value)) {
                            if (field == "id")
                                source.id = value;
                            else if (field == "type")
                                source.type = value;
                            else if (field == "path")
                                source.path = value;
                            else if (field == "codec")
                                source.codec = value;
                            else
                                source.status = value;
                        }
                    } else if (field == "width" || field == "height") {
                        std::string value;
                        if (readNumber(json, pos, value)) {
                            try {
                                int n = std::stoi(value);
                                if (field == "width")
                                    source.width = n;
                                else
                                    source.height = n;
                            } catch (...) {
                            }
                        }
                    } else if (field == "requestedRate" || field == "observedRate" || field == "firstHost" ||
                               field == "lastHost" || field == "mediaLast") {
                        std::string value;
                        double number = 0;
                        if (readNumber(json, pos, value) && parseDouble(value, number)) {
                            if (field == "requestedRate")
                                source.requestedRate = number;
                            else if (field == "observedRate")
                                source.observedRate = number;
                            else if (field == "firstHost")
                                source.map.firstHost = number;
                            else if (field == "lastHost")
                                source.map.lastHost = number;
                            else
                                source.map.mediaLast = number;
                        }
                    } else if (field == "incomplete") {
                        readBool(json, pos, source.incomplete);
                    } else {
                        while (pos < json.size() && json[pos] != ',' && json[pos] != '}')
                            ++pos;
                    }
                }
                if (pos < json.size() && json[pos] == '}')
                    ++pos;
                if (!source.path.empty() || !source.id.empty())
                    manifest.sources.push_back(source);
            }
        } else {
            while (pos < json.size() && json[pos] != ',' && json[pos] != '}')
                ++pos;
        }
    }
    return !manifest.recordingId.empty() || !manifest.sources.empty();
}

bool reconcileVideoManifest(const Path &tape) {
    VideoManifest manifest;
    if (!loadVideoManifest(tape, manifest))
        return false;
    bool changed = false;
    for (auto &source : manifest.sources) {
        const auto file = videoPackage(tape) / source.path;
        if (!std::filesystem::is_regular_file(file)) {
            if (!source.incomplete) {
                source.incomplete = true;
                source.status = "incomplete";
                changed = true;
            }
        }
    }
    if (!changed)
        return true;
    manifest.status = "incomplete";
    return writeVideoManifest(tape, manifest);
}

} // namespace sketch
