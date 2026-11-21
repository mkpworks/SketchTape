#include "QueryPlan.h"
#include <algorithm>
#include <cctype>
#include <regex>

namespace sketch::search {
namespace {

std::string lower(std::string s) {
    for (char &c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

bool contains(const std::string &hay, const std::string &needle) {
    return hay.find(needle) != std::string::npos;
}

} // namespace

QueryPlan parseQuery(const std::string &text) {
    QueryPlan plan;
    plan.rawText = text;
    plan.lexicalQuery = text;
    auto l = lower(text);

    // Explicit pitch-class tokens. Do not treat the "ab" inside "about" as A-flat.
    for (char note = 'a'; note <= 'g'; ++note) {
        std::string sharp = std::string(1, note) + "#";
        std::string sharpU = std::string(1, note) + "♯";
        std::string flatU = std::string(1, note) + "♭";
        if (contains(l, sharp) || contains(l, sharpU)) {
            plan.keyHint = sharp;
            break;
        }
        if (contains(l, flatU)) {
            plan.keyHint = std::string(1, note) + "b";
            break;
        }
        // ASCII flat: note + 'b' only at a token boundary (not "about").
        for (size_t i = 0; i + 1 < l.size(); ++i) {
            if (l[i] != note || l[i + 1] != 'b')
                continue;
            bool leftOk = (i == 0) || !std::isalpha((unsigned char)l[i - 1]);
            bool rightOk = (i + 2 >= l.size()) || !std::isalpha((unsigned char)l[i + 2]);
            if (leftOk && rightOk) {
                plan.keyHint = std::string(1, note) + "b";
                break;
            }
        }
        if (!plan.keyHint.empty())
            break;
    }
    if (contains(l, "guitar"))
        plan.instrumentHint = "guitar";
    else if (contains(l, "piano"))
        plan.instrumentHint = "piano";
    else if (contains(l, "drums") || contains(l, "drum"))
        plan.instrumentHint = "drums";

    if (contains(l, "grinding") || contains(l, "metallic") || contains(l, "rumble") ||
        contains(l, "heavy") || contains(l, "distorted"))
        plan.acousticHint = "heavy";

    // Relative date: "about a month ago" → soft window marker (structured filter filled by caller).
    if (contains(l, "month ago") || contains(l, "last month"))
        plan.fromUTC = "relative:month";
    if (contains(l, "week ago") || contains(l, "last week"))
        plan.fromUTC = "relative:week";

    // Emoji / tag-like tokens kept in lexical query as-is.
    plan.usedGrammarFallback = true;
    plan.usedModel = false;
    return plan;
}

double rankHit(const QueryPlan &plan, const domain::AssetSummary &asset,
               const std::vector<std::string> &evidence) {
    double score = 0;
    auto title = lower(asset.title);
    auto q = lower(plan.rawText);
    if (!q.empty() && title.find(q) != std::string::npos)
        score += 5;
    for (auto &t : asset.tagTexts) {
        for (auto &want : plan.tagTexts)
            if (t == want)
                score += 8;
        if (!plan.rawText.empty() && t.find(plan.rawText) != std::string::npos)
            score += 8;
    }
    if (!plan.keyHint.empty() && contains(title, lower(plan.keyHint)))
        score += 3;
    if (!plan.instrumentHint.empty() && contains(title, plan.instrumentHint))
        score += 2;
    if (!plan.acousticHint.empty())
        score += 1;
    score += std::min<double>(evidence.size(), 3) * 0.5;
    return score;
}

} // namespace sketch::search
