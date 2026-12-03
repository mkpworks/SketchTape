#include "RecordingId.h"
#include <iostream>

#define check(condition, message) \
    do { \
        if (!(condition)) { \
            std::cerr << (message) << '\n'; \
            return 1; \
        } \
    } while (0)

int main() {
    using sketch::recordingIdFromQuery;
    const auto id = std::string("E621E1F8-C36C-495A-93FC-0C247A3E6E5F");
    check(recordingIdFromQuery("  " + id + "\n") == "e621e1f8-c36c-495a-93fc-0c247a3e6e5f",
          "trimmed UUID matches exactly, case-folded");
    check(recordingIdFromQuery(id + " take").empty(), "extra text is not an ID query");
    check(recordingIdFromQuery("piano take").empty(), "ordinary search stays a text query");
    check(recordingIdFromQuery("E621E1F8-C36C-495A-93FC-0C247A3E6E5").empty(), "short IDs do not match");
    check(recordingIdFromQuery("E621E1F8C36C495A93FC0C247A3E6E5F").empty(), "unhyphenated IDs do not match");
    std::cout << "recording id checks passed\n";
    return 0;
}
