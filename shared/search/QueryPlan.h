#pragma once
#include "../domain/Types.h"
#include <string>
#include <vector>

namespace sketch::search {

struct QueryPlan {
    std::string rawText;
    std::string lexicalQuery; // FTS5-safe
    domain::ProjectId projectId;
    std::vector<std::string> tagTexts; // emoji/text until tag IDs hydrated
    std::string fromUTC;
    std::string toUTC;
    std::string instrumentHint;
    std::string keyHint; // e.g. F#
    std::string acousticHint;
    bool usedModel = false;
    bool usedGrammarFallback = true;
};

// Grammar/rule fallback — never executes model SQL. Safe without Apple Intelligence.
QueryPlan parseQuery(const std::string &text);

// Very small ranking: user tags > exact title > notes > weak hints.
double rankHit(const QueryPlan &plan, const domain::AssetSummary &asset,
               const std::vector<std::string> &evidence);

} // namespace sketch::search
